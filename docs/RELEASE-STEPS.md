# Publishing a version, step by step

How a beta goes from the branch to the people who use it. Every step needs the one before it to be green on windows-2022 and
windows-2025. The owner approved (23 December 2026) that every version which passes all its tests is published without asking
again, and is told after each one. Only `gh api` (REST) is used.

## 1. On the branch

1. Version: `packaging/androdos.iss` (two places and `VersionInfoVersion`), `.github/workflows/windows.yml` (three), `Directory.Build.props`
   (two), the engine's in `scripts/installer/installer-build.py` (`--previous-version`, `--version`), the release notes (`docs/RELEASE-NOTES-1.0.md`; `RELEASE-NOTES-0.2.md` was the betas'), the READMEs,
   `docs/update-notes/<version>.{he,en,fr}.txt` (the same number of lines in each).
   `python3 scripts/version-identity-check.py` says whether they agree.
2. Local checks: `dotnet run --project tests/AndroDos.Tests -c Release`; `dotnet build src/AndroDos.Desktop -c Release -p:EnableWindowsTargeting=true`;
   `scripts/version-identity-check.py`, `third-party-notices-tests.py`, `third-party-sources-tests.py`, `compat-from-matrix-tests.py`;
   the fixtures the change touched (`scripts/apps-fixture.py --output DIR` and its neighbours, with `ANDROID_HOME`).
3. The program: `gh api -X POST repos/4pdara/androdos/actions/workflows/windows.yml/dispatches -f ref=BRANCH` (about an hour). A new audited screen
   must be named in `SCREENS` of `scripts/windows-smoke.py`.
4. The engine, the **full gate** (about three hours), one run for all the work:

   ```bash
   I=""; for k in framework_probe resource_probe graphics_probe hwui_probe canvas_probe image_probe font_probe system_font_probe app_probe app_reported; do I="$I -F inputs[$k]=true"; done
   gh api -X POST repos/4pdara/androdos/actions/workflows/art-dex-windows.yml/dispatches -f ref=BRANCH $I
   ```

   To look for a fault faster, not as evidence for a release: the same without `app_reported`, with `-f 'inputs[diagnose_build]=A_BUILT_RUN'`,
   `-f 'inputs[diagnose_only]=apps'` (words of: framework webview apps arm64 bluetooth microg) and `-F 'inputs[diagnose_fixture]=true'`. It uses the engine of
   the run it is given, so a change of native code or of the host's Java needs a full gate. The gate of system apps' processes runs only in a full one.
   A change in `art/framework/angle-inputs.lock.json` builds ANGLE anew (over an hour): `angle-windows.yml` does it alone, and the gate then takes it from the cache.

`bash scripts/release/wait-run.sh RUN` ends when a run ends or names the first job that failed.

## 2. On main

5. Merge exactly the commit the full gate passed (a merge commit; later commits of the branch stay out), push.
6. Engine Setup with stability: `installer-windows.yml` with `-f ref=main -f 'inputs[bundle_run]=GATE_RUN' -f 'inputs[stability_minutes]=40'`; **120 for the final version**.
7. `python3 scripts/release/pin-windows.py ENGINE_RUN GATE_RUN ENGINE_VERSION`, commit, push.
8. `windows.yml` with `-f ref=main`. This run makes the Setup people download.
   Then the keyboard pass with a real screen reader on that build: `installer-windows.yml` with `desktop_run` and `screen_reader=true`; both servers must pass, and look at its pictures.
9. Identity (AGENTS.md): download the run's artifacts, `scripts/release/file-identity.py` over the Setup and `AndroDos.exe`, and look at the pictures of both hosts:
   the icon of the file, of the program, of the Start menu, of the window and taskbar, of Setup's own button in the taskbar during an update (`taskbar-*.png` of `update-windows-tests.py`) and of the removal entry; name, version, publisher, rights.
10. `python3 scripts/release/pin-release.py DESKTOP_RUN BETA_NUMBER`, commit (it touches `.github/`), push.
11. A second commit, of documents only: evidence and results in `docs/STABILITY.md`, `docs/RELEASE-X64.md`, `docs/CODEX-HANDOFF.md`. The release is tagged on this commit,
    which must not touch `.github/`: GitHub refuses the tag to the workflow otherwise. Between the commit of step 8 and the tag only `docs/`, the READMEs and
    `release-alpha.yml` may differ.

## 3. Publishing

12. `release-alpha.yml` with `-f ref=main`. It takes the pinned files, compares their digests, publishes the pre-release; its second job, `offer`,
    signs the update with the key in GitHub's `update-signing` environment and opens it to installed programs.
13. Check from outside: the release's files and digests; `GET https://androdos-report-relay.androdos.workers.dev/v1/update`, where the base64 `payload` holds the version.
14. Tell the owner: what is new, what was not checked, and that Settings, "בדוק עדכונים עכשיו" brings it.
15. Merge main back into the branch.

## The final version

- Its number is above the betas': **1.0.0**, not 0.2.0. Setup's file version is MAJOR.MINOR.PATCH.BETA, and 0.2.0.0 would look older to Windows than 0.2.0.19 (`version-identity-check.py` refuses it).
- A version without `-beta.N` says nowhere that it is a beta: the mark beside the name, the first screen, the terms of use (`LegalTexts.TermsOf`), the title of a report (`Product.IsBeta`). The unit tests check both forms.
- Before it: the release notes and the READMEs without "beta" and "test version" (the publishing refuses notes that say so), the date at the top of the terms of use, `docs/update-notes/1.0.0.{he,en,fr}.txt`.
- The goal asks for two hours **on the final Setup file itself**: `installer-windows.yml` with `desktop_run=DESKTOP_RUN` and `stability_minutes=120` installs that run's
  `AndroDos-Setup-VERSION-x64.exe` as a user does and measures it. No engine is built then.
- Step 6 with **120** minutes; step 10 is `pin-release.py DESKTOP_RUN 1.0.0`. `release-alpha.yml` then publishes it as the latest release and not as a pre-release.

When the job `offer` cannot run, `scripts/owner/publish-update.py` does its work on the owner's PC.
