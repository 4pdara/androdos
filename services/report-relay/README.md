# AndroDos problem-report relay

A Cloudflare Worker that receives the problem reports the AndroDos manager sends
when the user presses "Send" in the report dialog (`src/AndroDos.Desktop`,
`Dialogs/ReportProblemDialog`). The user sees and approves every part of the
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

## Tests

    node --test services/report-relay/test/relay.test.mjs

## Deploy (owner, once)

1. On your PC, in a terminal: `npx wrangler login` (opens the browser).
2. Create the private repository `androdos-reports` on GitHub, and a
   fine-grained token with **Issues: read and write** on that repository only.
3. In `services/report-relay`:

        npx wrangler r2 bucket create androdos-reports
        npx wrangler r2 bucket lifecycle add androdos-reports expire-90 --expire-days 90
        npx wrangler secret put GITHUB_TOKEN
        npx wrangler secret put ADMIN_TOKEN
        npx wrangler deploy

   Type the secrets when asked; never put them in the repository or in a chat.
4. The address `wrangler deploy` prints goes into the manager's settings
   (report endpoint).
