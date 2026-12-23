// node --test services/report-relay/test/relay.test.mjs
import test from "node:test";
import assert from "node:assert/strict";
import worker, { validateMeta, looksLikeZip, issueBody, validateWorks, validateCompat, worksBody, worksTitle, worksKey, cell, COMPAT_KEY, UPDATE_KEY, UPDATE_FILES, validateUpdate } from "../src/index.js";

const zip = new Uint8Array([0x50, 0x4b, 0x03, 0x04, ...new Array(30).fill(0)]);
const meta = { appName: "Notes", appPackage: "com.example.notes", appVersion: "1.2", note: "crashed\n@someone <b>x</b>" };

function env(overrides = {}) {
  const store = new Map(); const issues = [];
  globalThis.fetch = async (url, init) => { issues.push({ url, body: JSON.parse(init.body), auth: init.headers.authorization }); return new Response("{}", { status: 201 }); };
  return { store, issues, value: {
    GITHUB_REPO: "owner/reports", GITHUB_TOKEN: "t", ADMIN_TOKEN: "admin-secret", MAX_REPORT_BYTES: "1000",
    REPORTS: { put: async (k, v) => store.set(k, v), get: async (k) => store.has(k) ? { body: store.get(k) } : null },
    LIMIT: { limit: async () => ({ success: true }) }, ...overrides } };
}

function post(form, length) {
  const request = new Request("https://relay.example/v1/report", { method: "POST", body: form });
  const headers = new Headers(request.headers);
  headers.set("content-length", String(length ?? 500));
  return new Request(request, { headers });
}

function form(m = meta, file = zip) {
  const f = new FormData();
  f.set("meta", JSON.stringify(m));
  f.set("report", new Blob([file]), "report.zip");
  return f;
}

test("meta is checked field by field", () => {
  assert.ok(validateMeta(JSON.stringify(meta)).meta);
  assert.match(validateMeta(JSON.stringify({ ...meta, extra: "x" })).error, /unknown field/);
  assert.match(validateMeta(JSON.stringify({ ...meta, appPackage: "not a package" })).error, /appPackage/);
  assert.match(validateMeta(JSON.stringify({ ...meta, note: "x".repeat(2001) })).error, /too long/);
  assert.match(validateMeta("[1]").error, /object/);
  assert.equal(looksLikeZip(zip), true);
  assert.equal(looksLikeZip(new Uint8Array(40)), false);
});

test("the issue body quotes user text and neutralises mentions", () => {
  const body = issueBody("20261221-" + "a".repeat(32), validateMeta(JSON.stringify(meta)).meta, 34);
  assert.ok(body.includes("> @\u200bsomeone <b>x</b>"));
  assert.ok(!/\n@someone/.test(body));
});

test("a form whose names have no quotes (managers before 0.2.0-beta.11) is read, byte for byte", async () => {
  const file = new Uint8Array(3000); for (let i = 0; i < file.length; i++) file[i] = i % 256; file.set(zip.subarray(0, 4));
  const head = Buffer.from("--b-1\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Disposition: form-data; name=meta\r\n\r\n" + JSON.stringify({ ...meta, note: "שלום" }) +
    "\r\n--b-1\r\nContent-Disposition: form-data; name=report; filename=report.zip; filename*=utf-8''report.zip\r\n\r\n", "utf-8");
  const body = Buffer.concat([head, file, Buffer.from("\r\n--b-1--\r\n")]);
  const e = env({ MAX_REPORT_BYTES: "10000" });
  const send = (b) => worker.fetch(new Request("https://relay.example/v1/report", { method: "POST", body: b,
    headers: { "content-type": 'multipart/form-data; boundary="b-1"', "content-length": String(b.length) } }), e.value);
  const response = await send(body);
  assert.equal(response.status, 201, await response.clone().text());
  assert.deepEqual([...[...e.store.values()][0]], [...file]);
  assert.ok(e.issues[0].body.body.includes("שלום"));
  assert.equal((await send(Buffer.from("not a form"))).status, 400);
});

test("a valid report is stored and opens one issue", async () => {
  const e = env();
  const response = await worker.fetch(post(form()), e.value);
  assert.equal(response.status, 201);
  const { id } = await response.json();
  assert.match(id, /^[0-9]{8}-[0-9a-f]{32}$/);
  assert.ok(e.store.has("reports/" + id + ".zip"));
  assert.equal(e.issues.length, 1);
  assert.equal(e.issues[0].url, "https://api.github.com/repos/owner/reports/issues");
  assert.deepEqual(e.issues[0].body.labels, ["beta-report"]);
});

test("bad reports are refused and nothing is stored", async () => {
  for (const [request, status] of [
    [post(form(meta, new Uint8Array(40))), 400],
    [post(form({ ...meta, appPackage: "" })), 400],
    [post(form(), 5000000), 413],
  ]) {
    const e = env();
    assert.equal((await worker.fetch(request, e.value)).status, status);
    assert.equal(e.store.size, 0);
    assert.equal(e.issues.length, 0);
  }
  const limited = env({ LIMIT: { limit: async () => ({ success: false }) } });
  assert.equal((await worker.fetch(post(form()), limited.value)).status, 429);
  assert.equal(limited.store.size, 0);
});

test("downloads need the admin token", async () => {
  const e = env();
  const { id } = await (await worker.fetch(post(form()), e.value)).json();
  const get = (auth) => worker.fetch(new Request("https://relay.example/v1/report/" + id, { headers: auth ? { authorization: auth } : {} }), e.value);
  assert.equal((await get()).status, 401);
  assert.equal((await get("Bearer wrong-secret")).status, 401);
  assert.equal((await get("Bearer admin-secret")).status, 200);
  assert.equal((await worker.fetch(new Request("https://relay.example/v1/report/../x", { headers: { authorization: "Bearer admin-secret" } }), e.value)).status, 404);
});

// ---- POST /v1/works ----------------------------------------------------------

const works = {
  appLabel: "Notes @team", appPackage: "com.example.notes", versionCode: "42", versionName: "4.2",
  signerSha256: "a".repeat(64), mark: "works", windows: "Windows 10.0.26100", managerVersion: "0.2.0", engineVersion: "0.2.0.3",
};

// A GitHub stand-in: issues by number with their state, comments, and every call.
function github(overrides = {}) {
  const store = new Map(); const calls = []; const issues = new Map(); let next = 100;
  globalThis.fetch = async (url, init) => {
    const body = init.body ? JSON.parse(init.body) : undefined;
    calls.push({ url, method: init.method, body, auth: init.headers.authorization });
    const path = url.replace("https://api.github.com/repos/owner/reports", "");
    if (init.method === "POST" && path === "/issues") {
      const number = next++; issues.set(number, { state: "open", title: body.title, labels: body.labels, comments: [] });
      return new Response(JSON.stringify({ number }), { status: 201 });
    }
    const one = path.match(/^\/issues\/(\d+)$/);
    if (init.method === "GET" && one) {
      const issue = issues.get(Number(one[1]));
      return issue ? new Response(JSON.stringify({ state: issue.state }), { status: 200 }) : new Response("{}", { status: 404 });
    }
    const comments = path.match(/^\/issues\/(\d+)\/comments$/);
    if (init.method === "POST" && comments) {
      issues.get(Number(comments[1])).comments.push(body.body);
      return new Response("{}", { status: 201 });
    }
    return new Response("{}", { status: 500 });
  };
  const r2 = {
    put: async (k, v) => store.set(k, v),
    get: async (k) => store.has(k) ? { body: store.get(k), text: async () => String(store.get(k)) } : null,
  };
  return { store, calls, issues, value: {
    GITHUB_REPO: "owner/reports", GITHUB_TOKEN: "t", ADMIN_TOKEN: "admin-secret", REPORTS: r2,
    LIMIT: { limit: async () => ({ success: true }) }, ...overrides } };
}

function postWorks(body, { type = "application/json", length, ip = "203.0.113.9" } = {}) {
  const text = typeof body === "string" ? body : JSON.stringify(body);
  return new Request("https://relay.example/v1/works", {
    method: "POST", body: text,
    headers: { "content-type": type, "content-length": String(length ?? new TextEncoder().encode(text).length), "cf-connecting-ip": ip },
  });
}

test("works reports are checked field by field", () => {
  assert.deepEqual(validateWorks(JSON.stringify(works)).report, { ...works });
  assert.ok(validateWorks(JSON.stringify({ ...works, versionName: "" })).report, "an empty versionName is allowed");
  assert.ok(validateWorks(JSON.stringify({ ...works, mark: "partial" })).report);
  assert.ok(validateWorks(JSON.stringify({ ...works, signerSha256: "a".repeat(64) + "," + "b".repeat(64) })).report);
  for (const [change, pattern] of [
    [{ extra: "x" }, /unknown field/], [{ log: "..." }, /unknown field/], [{ machine: "PC-1" }, /unknown field/],
    [{ mark: "great" }, /mark/], [{ mark: "WORKS" }, /mark/],
    [{ appPackage: "not a package" }, /appPackage/], [{ appPackage: "single" }, /appPackage/],
    [{ versionCode: "4.2" }, /versionCode/], [{ versionCode: "1".repeat(20) }, /versionCode/], [{ versionCode: 42 }, /versionCode/],
    [{ signerSha256: "A".repeat(64) }, /signerSha256/], [{ signerSha256: "a".repeat(63) }, /signerSha256/],
    [{ appLabel: "x".repeat(121) }, /too long/], [{ windows: "x".repeat(61) }, /too long/],
    [{ appLabel: "two\nlines" }, /control/], [{ versionName: "1\u0000" }, /control/], [{ engineVersion: "a\u2028b" }, /control/],
    [{ appLabel: "  " }, /empty/], [{ managerVersion: "" }, /empty/],
  ]) assert.match(validateWorks(JSON.stringify({ ...works, ...change })).error, pattern, JSON.stringify(change));
  // An app that does not work, with the code of its last failure; never with "works".
  assert.equal(validateWorks(JSON.stringify({ ...works, mark: "broken" })).report.failure, undefined);
  assert.equal(validateWorks(JSON.stringify({ ...works, mark: "broken", failure: "NATIVE-C0000005 libgame.so" })).report.failure, "NATIVE-C0000005 libgame.so");
  for (const change of [{ mark: "constructor" }, { failure: "START" }, { mark: "broken", failure: "" }, { mark: "broken", failure: "a`b" },
    { mark: "broken", failure: "x".repeat(121) }, { mark: "broken", failure: "a\nb" }, { mark: "partial", failure: 5 }])
    assert.match(validateWorks(JSON.stringify({ ...works, ...change })).error, /mark|failure/, JSON.stringify(change));
  const { appLabel, ...missing } = works;
  assert.match(validateWorks(JSON.stringify(missing)).error, /appLabel/);
  assert.match(validateWorks("[1]").error, /object/);
  assert.match(validateWorks("nope").error, /JSON/);
});

test("the works issue quotes every value and neutralises mentions", () => {
  const r = validateWorks(JSON.stringify({ ...works, appLabel: "Notes @team `x` | y", versionName: "@admin" })).report;
  const body = worksBody(r, new Date("2026-12-21T10:00:00Z"));
  assert.ok(body.includes("`Notes @\u200bteam 'x' \\| y`"), body);
  assert.ok(body.includes("`@\u200badmin`"));
  assert.ok(!/@team|@admin/.test(body), "a live mention is in the body");
  assert.ok(body.includes("| Received | `2026-12-21` |"));
  assert.ok(!body.includes("203.0.113"), "an address is in the body");
  assert.ok(!body.includes("Last failure"));
  const failed = { ...r, mark: "broken", failure: "START" };
  assert.ok(worksBody(failed, new Date()).includes("| Last failure | `START` |") && worksTitle(failed).startsWith("[broken] ") && worksTitle(failed).endsWith(": broken"));
  const title = worksTitle(r);
  assert.ok(!/@team/.test(title) && title.startsWith("[works] Notes @\u200bteam") && title.endsWith("(com.example.notes) v42: works"), title);
  assert.equal(cell(""), "` `");
});

test("a works report opens one issue labelled works-report; the same package, version and mark adds a comment", async () => {
  const e = github();
  const first = await worker.fetch(postWorks(works), e.value);
  assert.equal(first.status, 201);
  assert.deepEqual(await first.json(), { result: "opened" });
  const opened = e.calls.filter((c) => c.method === "POST" && c.url.endsWith("/issues"));
  assert.equal(opened.length, 1);
  assert.equal(opened[0].url, "https://api.github.com/repos/owner/reports/issues");
  assert.deepEqual(opened[0].body.labels, ["works-report"]);
  assert.equal(opened[0].auth, "Bearer t");
  // The mapping holds only the issue number, under a hash of package + versionCode + mark.
  const key = await worksKey(works);
  assert.match(key, /^works\/[0-9a-f]{64}\.json$/);
  assert.deepEqual(JSON.parse(e.store.get(key)), { issue: 100 });
  assert.ok(![...e.store.values()].some((v) => String(v).includes("203.0.113")), "the address was stored");

  const again = await worker.fetch(postWorks({ ...works, windows: "Windows 10.0.22631", appLabel: "Notes" }, { ip: "198.51.100.7" }), e.value);
  assert.equal(again.status, 200);
  assert.deepEqual(await again.json(), { result: "commented" });
  assert.equal(e.issues.size, 1);
  assert.equal(e.issues.get(100).comments.length, 1);
  assert.ok(e.issues.get(100).comments[0].includes("`Windows 10.0.22631`"));

  // Another mark or another version is another issue.
  assert.equal((await worker.fetch(postWorks({ ...works, mark: "broken", failure: "START" }), e.value)).status, 201);
  assert.deepEqual(e.issues.get(101).labels, ["works-report"]);
  assert.equal((await worker.fetch(postWorks({ ...works, mark: "partial" }), e.value)).status, 201);
  assert.equal((await worker.fetch(postWorks({ ...works, versionCode: "43" }), e.value)).status, 201);
  assert.equal(e.issues.size, 4);

  // When the issue was closed, the next report opens a new one and remembers it.
  e.issues.get(100).state = "closed";
  const reopened = await worker.fetch(postWorks(works), e.value);
  assert.equal(reopened.status, 201);
  assert.equal(e.issues.size, 5);
  assert.deepEqual(JSON.parse(e.store.get(key)), { issue: 104 });
  assert.equal((await worker.fetch(postWorks(works), e.value)).status, 200);
  assert.equal(e.issues.get(104).comments.length, 1);
});

test("bad works reports are refused and nothing is opened or stored", async () => {
  for (const [request, status] of [
    [postWorks({ ...works, extra: "x" }), 400],
    [postWorks({ ...works, mark: "great" }), 400],
    [postWorks("not json"), 400],
    [postWorks(works, { type: "text/plain" }), 415],
    [postWorks(works, { length: 5000 }), 413],
    [postWorks(JSON.stringify({ ...works, appLabel: "x".repeat(5000) }), { length: 100 }), 413],
  ]) {
    const e = github();
    assert.equal((await worker.fetch(request, e.value)).status, status);
    assert.equal(e.calls.length, 0);
    assert.equal(e.store.size, 0);
  }
});

test("works reports have the same per-client rate limit, keyed by a hash and not the address", async () => {
  const keys = [];
  const e = github({ LIMIT: { limit: async ({ key }) => { keys.push(key); return { success: false }; } } });
  const response = await worker.fetch(postWorks(works), e.value);
  assert.equal(response.status, 429);
  assert.equal(e.calls.length, 0);
  assert.equal(e.store.size, 0);
  assert.match(keys[0], /^works:[0-9a-f]{24}$/);
  assert.ok(!keys[0].includes("203.0.113"));
  // The problem-report limit uses the same hash, with its own counter.
  const r = env({ LIMIT: { limit: async ({ key }) => { keys.push(key); return { success: false }; } } });
  const report = post(form());
  const withIp = new Request(report, { headers: new Headers([...report.headers, ["cf-connecting-ip", "203.0.113.9"]]) });
  assert.equal((await worker.fetch(withIp, r.value)).status, 429);
  assert.equal("works:" + keys[1], keys[0]);
});

test("a failing GitHub answer is a 502 and stores no mapping", async () => {
  const e = github();
  globalThis.fetch = async () => new Response("{}", { status: 500 });
  assert.equal((await worker.fetch(postWorks(works), e.value)).status, 502);
  assert.equal(e.store.size, 0);
});

// ---- GET and PUT /v1/compat ---------------------------------------------------

const list = {
  schema: "androdos-compat/1", updated: "2026-12-21",
  entries: [
    { package: "org.billthefarmer.editor", versionCode: { min: 198, max: 198 }, signerSha256: "d".repeat(64), status: "works", source: "ci", updated: "2026-12-21" },
    { package: "com.example.notes", versionCode: "any", signerSha256: "a".repeat(64), status: "partial", source: "reports", updated: "2026-12-20" },
  ],
};

function putCompat(body, auth = "Bearer admin-secret", length) {
  const text = typeof body === "string" ? body : JSON.stringify(body);
  return new Request("https://relay.example/v1/compat", {
    method: "PUT", body: text,
    headers: { ...(auth ? { authorization: auth } : {}), "content-type": "application/json", "content-length": String(length ?? text.length) },
  });
}

test("the compatibility list is checked like the manager checks it", () => {
  assert.ok(validateCompat(JSON.stringify(list)).list);
  assert.ok(validateCompat(JSON.stringify({ ...list, entries: [] })).list);
  const entry = list.entries[0];
  for (const [change, pattern] of [
    [{ schema: "androdos-compat/2" }, /schema/], [{ updated: "2026-02-30" }, /updated/], [{ extra: 1 }, /unknown field/],
    [{ entries: {} }, /array/],
    [{ entries: [{ ...entry, note: "x" }] }, /unknown field/],
    [{ entries: [{ ...entry, package: "bad name" }] }, /package/],
    [{ entries: [{ ...entry, signerSha256: "D".repeat(64) }] }, /signerSha256/],
    [{ entries: [{ ...entry, versionCode: "all" }] }, /versionCode/],
    [{ entries: [{ ...entry, versionCode: { min: 5, max: 3 } }] }, /range/],
    [{ entries: [{ ...entry, versionCode: { min: 1.5, max: 3 } }] }, /range/],
    [{ entries: [{ ...entry, versionCode: { min: 1 } }] }, /versionCode/],
    [{ entries: [{ ...entry, versionCode: { min: 1, max: 2, step: 1 } }] }, /versionCode/],
    [{ entries: [{ ...entry, status: "broken" }] }, /status/],
    [{ entries: [{ ...entry, source: "owner" }] }, /source/],
    [{ entries: [{ ...entry, updated: "21.12.2026" }] }, /updated/],
  ]) assert.match(validateCompat(JSON.stringify({ ...list, ...change })).error, pattern, JSON.stringify(change));
  assert.match(validateCompat("[]").error, /object/);
});

test("PUT /v1/compat needs the admin token and stores a valid list; GET serves it", async () => {
  const e = github();
  const get = () => worker.fetch(new Request("https://relay.example/v1/compat"), e.value);
  assert.equal((await get()).status, 404);
  assert.equal((await worker.fetch(putCompat(list, null), e.value)).status, 401);
  assert.equal((await worker.fetch(putCompat(list, "Bearer wrong-secret"), e.value)).status, 401);
  assert.equal((await worker.fetch(putCompat({ ...list, schema: "x" }), e.value)).status, 400);
  assert.equal((await worker.fetch(putCompat(list, "Bearer admin-secret", 5 * 1024 * 1024), e.value)).status, 413);
  assert.equal(e.store.size, 0);
  const stored = await worker.fetch(putCompat(list), e.value);
  assert.equal(stored.status, 200);
  assert.deepEqual(await stored.json(), { stored: true, entries: 2 });
  assert.ok(e.store.has(COMPAT_KEY) && COMPAT_KEY === "compat/compat.json");
  const served = await get();
  assert.equal(served.status, 200);
  assert.match(served.headers.get("content-type"), /application\/json/);
  assert.match(served.headers.get("cache-control"), /max-age=3600/);
  assert.deepEqual(JSON.parse(await new Response(served.body).text()), list);
  // Replacing: the new list is served.
  await worker.fetch(putCompat({ ...list, entries: [list.entries[1]] }), e.value);
  assert.equal(JSON.parse(await new Response((await get()).body).text()).entries.length, 1);
  assert.equal((await worker.fetch(new Request("https://relay.example/v1/compat", { method: "POST", body: "{}" }), e.value)).status, 405);
  assert.equal(e.calls.length, 0, "the list endpoints called GitHub");
});

// ---- updates ---------------------------------------------------------------

const b64 = (bytes) => Buffer.from(bytes).toString("base64");
const updateKeys = await crypto.subtle.generateKey({ name: "Ed25519" }, true, ["sign", "verify"]);
const updatePublic = b64(await crypto.subtle.exportKey("raw", updateKeys.publicKey));
const offer = { product: "AndroDos", version: "0.2.0-beta.6", published: "2026-12-22", notes: "x", notes_en: "x", notes_fr: "x",
  file: { name: "AndroDos-Setup-0.2.0-beta.6-x64.exe", bytes: 5, sha256: "a".repeat(64) } };

async function signed(value = offer, keys = updateKeys) {
  const payload = new TextEncoder().encode(JSON.stringify(value));
  const signature = await crypto.subtle.sign({ name: "Ed25519" }, keys.privateKey, payload);
  return JSON.stringify({ schema: "androdos-update/1", payload: b64(payload), signature: b64(new Uint8Array(signature)) });
}

function updateEnv(files = { [offer.file.name]: "setup" }) {
  const e = env({ UPDATE_PUBLIC_KEYS: updatePublic });
  for (const [name, body] of Object.entries(files)) e.store.set(UPDATE_FILES + name, body);
  const find = (k) => (e.store.has(k) ? { body: e.store.get(k), size: e.store.get(k).length } : null);
  e.value.REPORTS.get = async (k) => find(k);
  e.value.REPORTS.head = async (k) => find(k);
  return e;
}

const putUpdate = (body, token = "admin-secret") => new Request("https://relay.example/v1/update",
  { method: "PUT", body, headers: { authorization: "Bearer " + token } });
const get = (path) => new Request("https://relay.example" + path);

test("a signed update manifest is stored and served with its file", async () => {
  const e = updateEnv();
  assert.equal((await worker.fetch(get("/v1/update"), e.value)).status, 404);
  const text = await signed();
  const stored = await worker.fetch(putUpdate(text), e.value);
  assert.equal(stored.status, 200);
  assert.deepEqual(await stored.json(), { stored: true, version: "0.2.0-beta.6" });
  const served = await worker.fetch(get("/v1/update"), e.value);
  assert.equal(await served.text(), text);
  const file = await worker.fetch(get("/v1/update/file/" + offer.file.name), e.value);
  assert.equal(file.status, 200);
  assert.equal(file.headers.get("content-length"), "5");
  assert.equal(await file.text(), "setup");
});

test("an update manifest needs the token, a known signature, sound values and its file", async () => {
  const e = updateEnv();
  assert.equal((await worker.fetch(putUpdate(await signed(), "wrong"), e.value)).status, 401);
  const other = await crypto.subtle.generateKey({ name: "Ed25519" }, true, ["sign", "verify"]);
  assert.equal((await worker.fetch(putUpdate(await signed(offer, other)), e.value)).status, 400);
  const changed = JSON.parse(await signed());
  changed.payload = b64(new TextEncoder().encode(JSON.stringify({ ...offer, version: "9.9.9" })));
  assert.match((await validateUpdate(JSON.stringify(changed), updatePublic)).error, /not signed/);
  for (const bad of [{ ...offer, product: "Other" }, { ...offer, version: "0.2.0-beta.7" }, { ...offer, file: { ...offer.file, name: "../x.exe" } },
    { ...offer, file: { ...offer.file, sha256: "zz" } }, { ...offer, file: { ...offer.file, bytes: 0 } }])
    assert.equal((await worker.fetch(putUpdate(await signed(bad)), e.value)).status, 400);
  assert.equal((await worker.fetch(putUpdate("{}"), e.value)).status, 400);
  assert.equal((await worker.fetch(putUpdate(await signed()), updateEnv({}).value)).status, 409);
  assert.equal((await worker.fetch(putUpdate(await signed()), updateEnv({ [offer.file.name]: "other size" }).value)).status, 409);
  assert.ok(!e.store.has(UPDATE_KEY));
});

test("only Setup files are served", async () => {
  const e = updateEnv();
  e.store.set("reports/secret.zip", "x");
  for (const path of ["/v1/update/file/../../reports/secret.zip", "/v1/update/file/%2e%2e%2freports%2fsecret.zip", "/v1/update/file/secret.zip",
    "/v1/update/file/AndroDos-Setup-9.9.9-x64.exe"])
    assert.equal((await worker.fetch(get(path), e.value)).status, 404, path);
});
