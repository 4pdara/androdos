// node --test services/report-relay/test/relay.test.mjs
import test from "node:test";
import assert from "node:assert/strict";
import worker, { validateMeta, looksLikeZip, issueBody } from "../src/index.js";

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
