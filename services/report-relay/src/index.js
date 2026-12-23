// AndroDos problem-report relay (services/report-relay/README.md).
//
// POST /v1/report   multipart/form-data: "meta" (JSON) and "report" (the ZIP the
//                   user reviewed in the app). Stores the ZIP in R2 and opens an
//                   issue in a private repository. Returns {"id": "..."}.
// GET  /v1/report/ID  the stored ZIP; needs "Authorization: Bearer ADMIN_TOKEN".
// POST /v1/works    JSON: a user's mark of an app ("works", "partial" or
//                   "broken", then with the code of its last failure). Opens an issue labelled works-report, or adds a
//                   comment to the open issue for the same package + versionCode +
//                   mark. Returns {"result": "opened" | "commented"}.
// GET  /v1/compat   the compatibility list (R2 compat/compat.json).
// PUT  /v1/compat   replaces it; needs "Authorization: Bearer ADMIN_TOKEN".
// GET  /v1/update   the signed update manifest (R2 updates/manifest.json).
// GET  /v1/update/file/NAME   the Setup the manifest names (R2 updates/files/).
// PUT  /v1/update   replaces the manifest; needs ADMIN_TOKEN and a signature
//                   by one of UPDATE_PUBLIC_KEYS (the manager checks it too).
//
// Nothing else is kept: no IP address, no cookies. The rate limit is keyed by a
// hash of the client address that is not stored.

const META_FIELDS = {
  appName: 120, appPackage: 200, appVersion: 60, appStatus: 30,
  windows: 120, managerVersion: 40, engineVersion: 60, note: 2000,
};
const ID = /^[0-9]{8}-[0-9a-f]{32}$/;

export function validateMeta(raw) {
  let meta;
  try { meta = JSON.parse(raw); } catch { return { error: "meta is not JSON" }; }
  if (!meta || typeof meta !== "object" || Array.isArray(meta)) return { error: "meta must be an object" };
  const clean = {};
  for (const [key, value] of Object.entries(meta)) {
    if (!(key in META_FIELDS)) return { error: "unknown field: " + key };
    if (typeof value !== "string") return { error: key + " must be a string" };
    if (value.length > META_FIELDS[key]) return { error: key + " is too long" };
    clean[key] = value.replace(/[\u0000-\u0008\u000b\u000c\u000e-\u001f\u007f]/g, "");
  }
  if (!clean.appPackage || !/^[A-Za-z][\w]*(\.[A-Za-z][\w]*)+$/.test(clean.appPackage))
    return { error: "appPackage is missing or invalid" };
  return { meta: clean };
}

export function looksLikeZip(bytes) {
  return bytes.length >= 22 && bytes[0] === 0x50 && bytes[1] === 0x4b && bytes[2] === 0x03 && bytes[3] === 0x04;
}

// Markdown for the issue: every user-supplied value is quoted as code or a quote
// block, so it cannot add links, mentions or HTML to the issue.
export function issueBody(id, meta, bytes) {
  const code = (v) => "`" + String(v ?? "").replace(/`/g, "'") + "`";
  const note = (meta.note || "(none)").split(/\r?\n/).map((l) => "> " + l.replace(/@/g, "@\u200b")).join("\n");
  return [
    "| | |", "|---|---|",
    "| Report | " + code(id) + " |",
    "| App | " + code(meta.appName) + " " + code(meta.appPackage) + " " + code(meta.appVersion) + " |",
    "| Status in the app | " + code(meta.appStatus) + " |",
    "| Windows | " + code(meta.windows) + " |",
    "| Manager / engine | " + code(meta.managerVersion) + " / " + code(meta.engineVersion) + " |",
    "| ZIP | " + bytes + " bytes, kept 90 days |",
    "", "**What happened (user's words, redacted by the app):**", "", note, "",
    "Download: `GET /v1/report/" + id + "` with the admin token (services/report-relay/README.md).",
  ].join("\n");
}

// ---- "works" reports -------------------------------------------------------

export const WORKS_FIELDS = {
  appLabel: 120, appPackage: 200, versionCode: 19, versionName: 60, signerSha256: 649,
  mark: 10, windows: 60, managerVersion: 40, engineVersion: 60,
};
// Only with "partial" and "broken": a code such as "NATIVE-C0000005 libgame.so".
const FAILURE = /^[A-Za-z0-9_.+$ -]{1,120}$/;
const MARKS = { works: "works (עובד טוב)", partial: "partial (עובד חלקית)", broken: "broken (לא עובד)" };
const PACKAGE = /^[A-Za-z][A-Za-z0-9_]*(\.[A-Za-z][A-Za-z0-9_]*)+$/;
const SIGNERS = /^[0-9a-f]{64}(,[0-9a-f]{64}){0,9}$/;
const CONTROL = /[\u0000-\u001f\u007f-\u009f\u2028\u2029]/;
export const MAX_WORKS_BYTES = 4096;

// Every field but failure is required, a string, within its length and free of control
// characters; unknown fields are refused. versionName may be empty.
export function validateWorks(raw) {
  let body;
  try { body = JSON.parse(raw); } catch { return { error: "body is not JSON" }; }
  if (!body || typeof body !== "object" || Array.isArray(body)) return { error: "body must be an object" };
  for (const key of Object.keys(body)) if (!(key in WORKS_FIELDS) && key !== "failure") return { error: "unknown field: " + key };
  const clean = {};
  for (const [key, max] of Object.entries(WORKS_FIELDS)) {
    const value = body[key];
    if (typeof value !== "string") return { error: key + " is missing or not a string" };
    if (value.length > max) return { error: key + " is too long" };
    if (CONTROL.test(value)) return { error: key + " has control characters" };
    if (key !== "versionName" && !value.trim()) return { error: key + " is empty" };
    clean[key] = value.trim();
  }
  if (!PACKAGE.test(clean.appPackage)) return { error: "appPackage is invalid" };
  if (!/^[0-9]{1,19}$/.test(clean.versionCode)) return { error: "versionCode is invalid" };
  if (!SIGNERS.test(clean.signerSha256)) return { error: "signerSha256 is invalid" };
  if (!Object.hasOwn(MARKS, clean.mark)) return { error: "mark must be works, partial or broken" };
  if (body.failure !== undefined) {
    if (clean.mark === "works" || typeof body.failure !== "string" || !FAILURE.test(body.failure)) return { error: "failure is invalid" };
    clean.failure = body.failure;
  }
  return { report: clean };
}

// One value as inline code in a table cell: no backticks, no table breaks, no mentions.
export function cell(value) {
  const text = String(value ?? "").replace(/`/g, "'").replace(/\|/g, "\\|").replace(/@/g, "@\u200b");
  return "`" + (text || " ") + "`";
}

export function worksTitle(r) {
  const label = r.appLabel.replace(/@/g, "@\u200b").replace(/[`\[\]<>]/g, "").slice(0, 60);
  return "[" + (r.mark === "broken" ? "broken" : "works") + "] " + label + " (" + r.appPackage + ") v" + r.versionCode + ": " + r.mark;
}

export function worksBody(r, now) {
  return [
    "| | |", "|---|---|",
    "| App | " + cell(r.appLabel) + " |",
    "| Package | " + cell(r.appPackage) + " |",
    "| versionCode / versionName | " + cell(r.versionCode) + " / " + cell(r.versionName) + " |",
    "| Signer SHA-256 | " + cell(r.signerSha256) + " |",
    "| Mark | " + cell(MARKS[r.mark]) + " |",
    ...(r.failure ? ["| Last failure | " + cell(r.failure) + " |"] : []),
    "| Windows | " + cell(r.windows) + " |",
    "| Manager / engine | " + cell(r.managerVersion) + " / " + cell(r.engineVersion) + " |",
    "| Received | " + cell(now.toISOString().slice(0, 10)) + " |",
    "",
    "A user marked this app in the AndroDos manager and agreed that marks are sent. " +
      "No logs, files or user or machine identifiers are sent; the relay keeps no IP address.",
  ].join("\n");
}

// The R2 key that maps package + versionCode + mark to its open issue.
export async function worksKey(r) {
  return "works/" + (await hashKey(r.appPackage + "\n" + r.versionCode + "\n" + r.mark, 32)) + ".json";
}

function github(env, path, method, body) {
  return fetch("https://api.github.com/repos/" + env.GITHUB_REPO + path, {
    method,
    headers: {
      authorization: "Bearer " + env.GITHUB_TOKEN,
      accept: "application/vnd.github+json",
      "user-agent": "androdos-report-relay",
      "x-github-api-version": "2022-11-28",
    },
    body: body === undefined ? undefined : JSON.stringify(body),
  });
}

async function handleWorks(request, env) {
  if (!(request.headers.get("content-type") || "").toLowerCase().startsWith("application/json"))
    return json(415, { error: "expected application/json" });
  const length = Number(request.headers.get("content-length") || "0");
  if (!length || length > MAX_WORKS_BYTES) return json(413, { error: "report too large" });
  const text = await request.text();
  if (new TextEncoder().encode(text).length > MAX_WORKS_BYTES) return json(413, { error: "report too large" });
  const checked = validateWorks(text);
  if (checked.error) return json(400, { error: checked.error });
  const r = checked.report;
  const now = new Date();
  const key = await worksKey(r);
  const known = await env.REPORTS.get(key);
  let issue = null;
  if (known) {
    try { issue = Number(JSON.parse(await known.text()).issue) || null; } catch { issue = null; }
  }
  if (issue) {
    const state = await github(env, "/issues/" + issue, "GET");
    const open = state.ok && (await state.json()).state === "open";
    if (open) {
      const comment = await github(env, "/issues/" + issue + "/comments", "POST", { body: "Another report:\n\n" + worksBody(r, now) });
      if (!comment.ok) return json(502, { error: "the report could not be added" });
      return json(200, { result: "commented" });
    }
  }
  const opened = await github(env, "/issues", "POST", { title: worksTitle(r), body: worksBody(r, now), labels: ["works-report"] });
  if (!opened.ok) return json(502, { error: "the issue could not be opened" });
  const number = Number((await opened.json()).number);
  if (number) await env.REPORTS.put(key, JSON.stringify({ issue: number }), { httpMetadata: { contentType: "application/json" } });
  return json(201, { result: "opened" });
}

// ---- updates ---------------------------------------------------------------
// The manifest is {"schema":"androdos-update/1","payload":BASE64,"signature":BASE64}:
// an Ed25519 signature over the payload's exact bytes, made with the owner's
// key, which is not here (scripts/owner/publish-update.py). The manager
// accepts nothing without it, so this relay cannot offer another file.

export const UPDATE_KEY = "updates/manifest.json";
export const UPDATE_FILES = "updates/files/";
const MAX_UPDATE_BYTES = 64 * 1024;
const SETUP_NAME = /^AndroDos-Setup-[0-9A-Za-z.-]{1,40}-x64\.exe$/;

const fromBase64 = (text) => Uint8Array.from(atob(text), (c) => c.charCodeAt(0));

export async function validateUpdate(text, publicKeys) {
  try {
    const envelope = JSON.parse(text);
    if (envelope.schema !== "androdos-update/1") return { error: "schema must be androdos-update/1" };
    const payload = fromBase64(envelope.payload), signature = fromBase64(envelope.signature);
    let signed = false;
    for (const encoded of String(publicKeys || "").split(",").filter(Boolean)) {
      const key = await crypto.subtle.importKey("raw", fromBase64(encoded), { name: "Ed25519" }, false, ["verify"]);
      if (await crypto.subtle.verify({ name: "Ed25519" }, key, signature, payload)) { signed = true; break; }
    }
    if (!signed) return { error: "not signed by a known key" };
    const offer = JSON.parse(new TextDecoder("utf-8", { fatal: true }).decode(payload));
    if (offer.product !== "AndroDos" || !SETUP_NAME.test(offer.file?.name || "")
        || offer.file.name !== `AndroDos-Setup-${offer.version}-x64.exe`
        || !Number.isSafeInteger(offer.file.bytes) || offer.file.bytes <= 0
        || !/^[0-9a-f]{64}$/.test(offer.file.sha256 || "")) return { error: "unexpected values in the payload" };
    return { offer };
  } catch {
    return { error: "not a valid update manifest" };
  }
}

// ---- compatibility list ----------------------------------------------------

export const COMPAT_KEY = "compat/compat.json";
export const MAX_COMPAT_BYTES = 4 * 1024 * 1024;
const DATE = /^[0-9]{4}-[0-9]{2}-[0-9]{2}$/;

function isDate(text) {
  if (typeof text !== "string" || !DATE.test(text)) return false;
  const d = new Date(text + "T00:00:00Z");
  return !Number.isNaN(d.getTime()) && d.toISOString().slice(0, 10) === text;
}

// The same rules as AndroDos.Core CompatList.Parse: a list the manager would
// refuse is never stored.
export function validateCompat(raw) {
  let list;
  try { list = JSON.parse(raw); } catch { return { error: "list is not JSON" }; }
  if (!list || typeof list !== "object" || Array.isArray(list)) return { error: "list must be an object" };
  for (const key of Object.keys(list)) if (!["schema", "updated", "entries"].includes(key)) return { error: "unknown field: " + key };
  if (list.schema !== "androdos-compat/1") return { error: "schema must be androdos-compat/1" };
  if (!isDate(list.updated)) return { error: "updated must be YYYY-MM-DD" };
  if (!Array.isArray(list.entries)) return { error: "entries must be an array" };
  if (list.entries.length > 20000) return { error: "too many entries" };
  for (const [i, e] of list.entries.entries()) {
    const at = "entries[" + i + "]: ";
    if (!e || typeof e !== "object" || Array.isArray(e)) return { error: at + "must be an object" };
    for (const key of Object.keys(e))
      if (!["package", "versionCode", "signerSha256", "status", "source", "updated"].includes(key)) return { error: at + "unknown field: " + key };
    if (typeof e.package !== "string" || e.package.length > 200 || !PACKAGE.test(e.package)) return { error: at + "package is invalid" };
    if (typeof e.signerSha256 !== "string" || !SIGNERS.test(e.signerSha256)) return { error: at + "signerSha256 is invalid" };
    const v = e.versionCode;
    if (v !== "any") {
      if (!v || typeof v !== "object" || Array.isArray(v) || Object.keys(v).sort().join(",") !== "max,min")
        return { error: at + "versionCode must be \"any\" or {min, max}" };
      if (![v.min, v.max].every((n) => Number.isSafeInteger(n) && n >= 0) || v.min > v.max) return { error: at + "versionCode range is invalid" };
    }
    if (e.status !== "works" && e.status !== "partial") return { error: at + "status must be works or partial" };
    if (e.source !== "ci" && e.source !== "reports") return { error: at + "source must be ci or reports" };
    if (!isDate(e.updated)) return { error: at + "updated must be YYYY-MM-DD" };
  }
  return { list };
}

function authorized(request, env) {
  const auth = request.headers.get("authorization") || "";
  return Boolean(env.ADMIN_TOKEN) && timingSafeEqual(auth, "Bearer " + env.ADMIN_TOKEN);
}

function json(status, body) {
  return new Response(JSON.stringify(body), { status, headers: { "content-type": "application/json" } });
}

async function hashKey(text, bytes = 12) {
  const digest = await crypto.subtle.digest("SHA-256", new TextEncoder().encode(text));
  return [...new Uint8Array(digest)].slice(0, bytes).map((b) => b.toString(16).padStart(2, "0")).join("");
}

// Per-client limit shared by both report endpoints' rules (5 a minute, wrangler.toml);
// each endpoint has its own counter. The key is a hash; the address is never stored.
async function limited(request, env, route) {
  if (!env.LIMIT) return false;
  const key = await hashKey(request.headers.get("cf-connecting-ip") || "unknown");
  const { success } = await env.LIMIT.limit({ key: route === "report" ? key : route + ":" + key });
  return !success;
}

function timingSafeEqual(a, b) {
  if (typeof a !== "string" || typeof b !== "string" || a.length !== b.length) return false;
  let diff = 0;
  for (let i = 0; i < a.length; i++) diff |= a.charCodeAt(i) ^ b.charCodeAt(i);
  return diff === 0;
}

/**
 * The request's form, or null. Managers before 0.2.0-beta.11 name the fields without quotes
 * (name=meta), which formData() refuses: the names are quoted then, and it is read again.
 */
export async function readForm(request) {
  const type = request.headers.get("content-type") || "";
  const bytes = new Uint8Array(await request.arrayBuffer());
  const parse = async (body) => { try { return await new Response(body, { headers: { "content-type": type } }).formData(); } catch { return null; } };
  return await parse(bytes) || await parse(quoteFormNames(bytes));
}

export function quoteFormNames(bytes) {
  // One character for each byte, so the file's bytes stay as they are.
  let text = "";
  for (let i = 0; i < bytes.length; i += 8192) text += String.fromCharCode(...bytes.subarray(i, i + 8192));
  text = text.replace(/(\r\nContent-Disposition: form-data)((?:; [a-z]+\*?=[^\r\n;]*)+)(?=\r\n)/gi, (_, start, fields) => start +
    fields.replace(/; ([a-z]+)=([^";\r\n]*)(?=;|$)/gi, '; $1="$2"').replace(/; filename\*=[^;]*/gi, ""));
  const out = new Uint8Array(text.length);
  for (let i = 0; i < text.length; i++) out[i] = text.charCodeAt(i);
  return out;
}

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    if (request.method === "POST" && url.pathname === "/v1/works") {
      if (await limited(request, env, "works")) return json(429, { error: "too many reports, try again in a minute" });
      return handleWorks(request, env);
    }
    if (url.pathname === "/v1/compat") {
      if (request.method === "GET") {
        const object = await env.REPORTS.get(COMPAT_KEY);
        if (!object) return json(404, { error: "no list yet" });
        return new Response(object.body, {
          headers: { "content-type": "application/json; charset=utf-8", "cache-control": "public, max-age=3600" },
        });
      }
      if (request.method === "PUT") {
        if (!authorized(request, env)) return json(401, { error: "unauthorized" });
        const length = Number(request.headers.get("content-length") || "0");
        if (!length || length > MAX_COMPAT_BYTES) return json(413, { error: "list too large" });
        const text = await request.text();
        if (new TextEncoder().encode(text).length > MAX_COMPAT_BYTES) return json(413, { error: "list too large" });
        const checked = validateCompat(text);
        if (checked.error) return json(400, { error: checked.error });
        await env.REPORTS.put(COMPAT_KEY, text, { httpMetadata: { contentType: "application/json" } });
        return json(200, { stored: true, entries: checked.list.entries.length });
      }
      return json(405, { error: "method not allowed" });
    }
    if (url.pathname === "/v1/update") {
      if (request.method === "GET") {
        const object = await env.REPORTS.get(UPDATE_KEY);
        if (!object) return json(404, { error: "no update published" });
        return new Response(object.body, {
          headers: { "content-type": "application/json; charset=utf-8", "cache-control": "public, max-age=300" },
        });
      }
      if (request.method === "PUT") {
        if (!authorized(request, env)) return json(401, { error: "unauthorized" });
        const text = await request.text();
        if (new TextEncoder().encode(text).length > MAX_UPDATE_BYTES) return json(413, { error: "manifest too large" });
        const checked = await validateUpdate(text, env.UPDATE_PUBLIC_KEYS);
        if (checked.error) return json(400, { error: checked.error });
        // The file first: a manifest never names one that is not here.
        const file = await env.REPORTS.head(UPDATE_FILES + checked.offer.file.name);
        if (!file || file.size !== checked.offer.file.bytes) return json(409, { error: "the Setup file is not stored, or has another size" });
        await env.REPORTS.put(UPDATE_KEY, text, { httpMetadata: { contentType: "application/json" } });
        return json(200, { stored: true, version: checked.offer.version });
      }
      return json(405, { error: "method not allowed" });
    }
    if (request.method === "GET" && url.pathname.startsWith("/v1/update/file/")) {
      const name = url.pathname.slice("/v1/update/file/".length);
      if (!SETUP_NAME.test(name)) return json(404, { error: "not found" });
      const object = await env.REPORTS.get(UPDATE_FILES + name);
      if (!object) return json(404, { error: "not found" });
      return new Response(object.body, {
        headers: { "content-type": "application/octet-stream", "content-length": String(object.size),
                   "cache-control": "public, max-age=86400", "content-disposition": `attachment; filename="${name}"` },
      });
    }
    if (request.method === "POST" && url.pathname === "/v1/report") {
      if (await limited(request, env, "report")) return json(429, { error: "too many reports, try again in a minute" });
      const max = Number(env.MAX_REPORT_BYTES || 2097152);
      const length = Number(request.headers.get("content-length") || "0");
      if (!length || length > max + 16384) return json(413, { error: "report too large" });
      const form = await readForm(request);
      if (!form) return json(400, { error: "expected multipart/form-data" });
      const checked = validateMeta(String(form.get("meta") || ""));
      if (checked.error) return json(400, { error: checked.error });
      const file = form.get("report");
      if (!file || typeof file === "string") return json(400, { error: "report file missing" });
      const bytes = new Uint8Array(await file.arrayBuffer());
      if (bytes.length > max) return json(413, { error: "report too large" });
      if (!looksLikeZip(bytes)) return json(400, { error: "report must be a ZIP file" });

      const now = new Date();
      const day = now.toISOString().slice(0, 10).replace(/-/g, "");
      const id = day + "-" + crypto.randomUUID().replace(/-/g, "");
      await env.REPORTS.put("reports/" + id + ".zip", bytes, {
        httpMetadata: { contentType: "application/zip" },
        customMetadata: { appPackage: checked.meta.appPackage },
      });
      const title = "[beta] " + (checked.meta.appName || checked.meta.appPackage).slice(0, 80) +
        " (" + checked.meta.appPackage + ")";
      const response = await fetch("https://api.github.com/repos/" + env.GITHUB_REPO + "/issues", {
        method: "POST",
        headers: {
          authorization: "Bearer " + env.GITHUB_TOKEN,
          accept: "application/vnd.github+json",
          "user-agent": "androdos-report-relay",
          "x-github-api-version": "2022-11-28",
        },
        body: JSON.stringify({ title, body: issueBody(id, checked.meta, bytes.length), labels: ["beta-report"] }),
      });
      if (!response.ok) return json(502, { error: "stored, but the issue could not be opened", id });
      return json(201, { id });
    }
    const match = url.pathname.match(/^\/v1\/report\/([^/]+)$/);
    if (request.method === "GET" && match) {
      if (!authorized(request, env)) return json(401, { error: "unauthorized" });
      if (!ID.test(match[1])) return json(400, { error: "bad id" });
      const object = await env.REPORTS.get("reports/" + match[1] + ".zip");
      if (!object) return json(404, { error: "not found" });
      return new Response(object.body, { headers: { "content-type": "application/zip" } });
    }
    return json(404, { error: "not found" });
  },
};
