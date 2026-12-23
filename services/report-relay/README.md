# AndroDos problem-report relay

A Cloudflare Worker that receives the problem reports the AndroDos manager sends
when the user presses "Send" in the report dialog (`src/AndroDos.Desktop`,
`Dialogs/ReportProblemDialog`), the short "works" reports
(`Dialogs/WorksReportDialog`), and serves the compatibility list the manager
downloads at most once a day (see "Works reports and the compatibility list"). The user sees and approves every part of the
report first; user name, computer name and paths are already replaced by
placeholders in the app (`AndroDos.Core` Redactor).

What it does with a report:
- checks it: a ZIP of at most 2 MiB, metadata fields with fixed names and lengths;
- stores the ZIP in the R2 bucket `androdos-reports` (deleted after 90 days);
- opens one issue in the **private** repository `4pdara/androdos-reports` with the
  metadata and the user's note (quoted, so it cannot add links or mentions).

It keeps nothing else: no IP address, no cookies. The rate limit (5 reports a
minute per client) is keyed by a hash of the address that is not stored.
Reports are personal information under Israel's Privacy Protection Law and
are kept outside Israel (Cloudflare): the privacy policy
(`docs/legal/PRIVACY-POLICY.he.md`) must say so before the relay is used, and a
lawyer should check the transfer abroad.

## API

- `POST /v1/report`: `multipart/form-data` with `meta` (JSON: `appName`,
  `appPackage`, `appVersion`, `appStatus`, `windows`, `managerVersion`,
  `engineVersion`, `note`) and `report` (the ZIP). Answers `201 {"id": ...}`;
  `400`, `413` or `429` with an error.
- `GET /v1/report/ID` with `Authorization: Bearer ADMIN_TOKEN`: the stored ZIP.
- `POST /v1/works`: `application/json`, at most 4 KiB, exactly these string
  fields, all required: `appLabel` (120), `appPackage` (200, a package name),
  `versionCode` (digits, 19), `versionName` (60, may be empty), `signerSha256`
  (lowercase hex, several joined by commas), `mark` (`works`, `partial` or
  `broken`), `windows` (60), `managerVersion` (40), `engineVersion` (60); and,
  not with `works`, an optional `failure` (120, a code such as
  `NATIVE-C0000005 libgame.so`). Unknown fields
  and control characters are refused. Same per-client rate limit as reports
  (its own counter). Answers `201 {"result": "opened"}` (a new issue labelled
  `works-report`) or `200 {"result": "commented"}` (a comment on the open issue
  for the same package + versionCode + mark); `400`, `413`, `415`, `429`, `502`.
- `GET /v1/compat`: the compatibility list (`compat/compat.json` in R2),
  `404` until one is stored. Cached for an hour.
- `PUT /v1/compat` with `Authorization: Bearer ADMIN_TOKEN`: replaces the list
  (at most 4 MiB). Checked with the manager's rules (`AndroDos.Core`
  `CompatList.Parse`) before it is stored; `400` names the first problem.

## Marks ("works" reports) and the compatibility list

The manager sends every mark by itself once the user agreed (asked at the first
mark, a switch in Settings; `AndroDos.Core` `MarkReports`). `broken` and
`failure` need the relay of 23 December 2026 or later: an older one answers
`400`, and the mark stays on the computer until it is accepted.

A report of a mark holds only the fields above: no logs, no files, no user or
machine identifiers. The issue quotes every value as code (backticks and `|`
neutralised, `@` followed by a zero-width space, so it cannot mention anyone).
To add reports for the same package + versionCode + mark to one issue, the
relay keeps `works/<hash of package, version, mark>.json` in R2 holding only the
issue number. When that issue is closed, the next report opens a new one.

The list format (schema `androdos-compat/1`):

    {"schema": "androdos-compat/1", "updated": "2026-12-21", "entries": [
      {"package": "org.billthefarmer.editor", "versionCode": {"min": 198, "max": 198},
       "signerSha256": "dc44...", "status": "works", "source": "ci", "updated": "2026-12-21"},
      {"package": "org.example", "versionCode": "any", "signerSha256": "...",
       "status": "partial", "source": "reports", "updated": "2026-12-20"}]}

The manager shows "נבדק ועובד" or "עובד חלקית" for an app whose package and
signer match an entry (and whose versionCode is in the range, unless "any");
the user's own mark always wins. It downloads the list at most once a day and
keeps the last good copy when the network fails; the user can turn the
download off in Settings (the cached list is then deleted).

The CI part comes from the app matrix (`scripts/compat-from-matrix.py`, tests in
`scripts/compat-from-matrix-tests.py`): from the `app-matrix-report` artifact's
`app-matrix.json` or a `docs/validation/*.json` record, with the package,
version and signer pinned by `art/framework/app-matrix.lock.json`. Entries from
reports are added by hand after reading the `works-report` issues (`--merge`
keeps them when the CI part is rebuilt):

    python scripts/compat-from-matrix.py --report app-matrix.json --merge current.json --output compat.json
    curl -X PUT -H "Authorization: Bearer $ADMIN_TOKEN" -H "content-type: application/json" \
         --data-binary @compat.json https://androdos-report-relay.androdos.workers.dev/v1/compat

(`current.json` is what `GET /v1/compat` serves now.)

## Updates

The manager's in-app updates (`src/AndroDos.Core/Updates.cs`) come from here,
so they also work while the repository is private:

- `GET /v1/update`: `{"schema": "androdos-update/1", "payload": BASE64,
  "signature": BASE64}` (R2 `updates/manifest.json`), `404` when nothing is
  published. The payload is JSON: `product`, `version`, `published`, `notes`
  (Hebrew) and `file` (`name`, `bytes`, `sha256`); the signature is Ed25519
  over the payload's exact bytes.
- `GET /v1/update/file/AndroDos-Setup-VERSION-x64.exe` (R2 `updates/files/`).
- `PUT /v1/update` with the admin token: refused unless signed with a key in
  `UPDATE_PUBLIC_KEYS` (wrangler.toml) and unless the file is stored with the
  signed size.

The private key is only on the owner's PC
(`%USERPROFILE%\androdos-update-signing-key.pem`; keep a copy offline: without
it installed managers accept no further updates, and a new key reaches users
only with a Setup they install by hand). The manager accepts only that key
(`UpdateManifest.ProductKeys`), so neither this relay nor its admin token can
offer another file. It checks at most once a day, sends only its version
(User-Agent) and installs only on the user's click.

After a release is published (release-alpha.yml), in an up-to-date checkout of
main on the owner's PC:

    python scripts/owner/publish-update.py --tag v0.2.0-beta.12

It checks the published Setup against its pin, uploads it, signs the manifest
with `docs/update-notes/VERSION.he.txt` and reads both back. Tests:
`scripts/update-windows-tests.py` (windows.yml, both hosts).

From GitHub instead, without the PC: the job `offer` of release-alpha.yml does
the same after the release is out. Its secrets are in the environment
`update-signing`, limited to the branch `main`: `UPDATE_SIGNING_KEY` (the
key's file as it is), and an R2 API token with **Object Read & Write** on the
bucket `androdos-reports` alone: `R2_ACCESS_KEY_ID`, `R2_SECRET_ACCESS_KEY`,
`R2_ACCOUNT_ID`. The job stores the manifest in R2 itself, so it does not need
the admin token, and then removes older Setups from R2: the offered one and the
one before it stay, all are on the releases page. Whoever can push to main can then sign an update.
update-signing-check.yml (run by hand on main) tells whether the four secrets
work, without offering anything.
In a private repository environments need GitHub Pro (on Free, GitHub ignores
the environment's secrets once the repository is private), so before that
change: Pro, or the owner's PC again.

## Tests

    node --test services/report-relay/test/relay.test.mjs

## Deploy (owner, once)

1. On your PC, in a terminal: `npx wrangler login` (opens the browser).
2. Create the private repository `androdos-reports` on GitHub, and a
   fine-grained token with **Issues: read and write** on that repository only.
3. In `services/report-relay`:

        npx wrangler r2 bucket create androdos-reports
        npx wrangler r2 bucket lifecycle add androdos-reports expire-90 reports/ --expire-days 90
        npx wrangler r2 bucket lifecycle add androdos-reports expire-works works/ --expire-days 365
        npx wrangler secret put GITHUB_TOKEN
        npx wrangler secret put ADMIN_TOKEN
        npx wrangler deploy

   Type the secrets when asked; never put them in the repository or in a chat.
   The lifecycle rules are limited to `reports/` and `works/`: a rule for the
   whole bucket would also delete the compatibility list (`compat/compat.json`).
   If the bucket already has the earlier bucket-wide rule, replace it:

        npx wrangler r2 bucket lifecycle list androdos-reports
        npx wrangler r2 bucket lifecycle remove androdos-reports --name expire-90
        npx wrangler r2 bucket lifecycle add androdos-reports expire-90 reports/ --expire-days 90

4. In the private repository create the label `works-report` (Issues, Labels),
   so "works" issues can be found and filtered.
5. Store the first compatibility list (see "Works reports and the
   compatibility list"), for example from the last app-matrix run:

        python scripts/compat-from-matrix.py --report docs/validation/windows-app-matrix-2026-12-14.json --output compat.json

   and the `curl -X PUT` above.
6. The manager uses `https://androdos-report-relay.androdos.workers.dev`
   (`src/AndroDos.Desktop/Services/RelayEndpoints.cs`). If `wrangler deploy`
   prints another address, change it there.

## Keeping "works" reports at most 12 months (owner, monthly)

The privacy policy says "works" reports are deleted after 12 months at the
latest. GitHub keeps issues until they are deleted, and the relay's token can
not delete issues, so once a month delete the older ones with your own login:

    gh issue list -R 4pdara/androdos-reports --label works-report --state all \
       --search "created:<$(date -d '12 months ago' +%Y-%m-%d)" --json number -q '.[].number' |
       xargs -r -n1 gh issue delete -R 4pdara/androdos-reports --yes
