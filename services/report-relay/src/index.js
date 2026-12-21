// AndroDos problem-report relay (services/report-relay/README.md).
//
// POST /v1/report   multipart/form-data: "meta" (JSON) and "report" (the ZIP the
//                   user reviewed in the app). Stores the ZIP in R2 and opens an
//                   issue in a private repository. Returns {"id": "..."}.
// GET  /v1/report/ID  the stored ZIP; needs "Authorization: Bearer ADMIN_TOKEN".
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

function json(status, body) {
  return new Response(JSON.stringify(body), { status, headers: { "content-type": "application/json" } });
}

async function hashKey(text) {
  const digest = await crypto.subtle.digest("SHA-256", new TextEncoder().encode(text));
  return [...new Uint8Array(digest)].slice(0, 12).map((b) => b.toString(16).padStart(2, "0")).join("");
}

function timingSafeEqual(a, b) {
  if (typeof a !== "string" || typeof b !== "string" || a.length !== b.length) return false;
  let diff = 0;
  for (let i = 0; i < a.length; i++) diff |= a.charCodeAt(i) ^ b.charCodeAt(i);
  return diff === 0;
}

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    if (request.method === "POST" && url.pathname === "/v1/report") {
      const key = await hashKey(request.headers.get("cf-connecting-ip") || "unknown");
      if (env.LIMIT) {
        const { success } = await env.LIMIT.limit({ key });
        if (!success) return json(429, { error: "too many reports, try again in a minute" });
      }
      const max = Number(env.MAX_REPORT_BYTES || 2097152);
      const length = Number(request.headers.get("content-length") || "0");
      if (!length || length > max + 16384) return json(413, { error: "report too large" });
      let form;
      try { form = await request.formData(); } catch { return json(400, { error: "expected multipart/form-data" }); }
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
      const auth = request.headers.get("authorization") || "";
      if (!env.ADMIN_TOKEN || !timingSafeEqual(auth, "Bearer " + env.ADMIN_TOKEN)) return json(401, { error: "unauthorized" });
      if (!ID.test(match[1])) return json(400, { error: "bad id" });
      const object = await env.REPORTS.get("reports/" + match[1] + ".zip");
      if (!object) return json(404, { error: "not found" });
      return new Response(object.body, { headers: { "content-type": "application/zip" } });
    }
    return json(404, { error: "not found" });
  },
};
