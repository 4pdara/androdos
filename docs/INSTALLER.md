# AndroDos Engine installer for Windows x64 (M6 release candidate)

**Status: merged at e67e3d8; WebView in the installed product: merged at a63375c**
(branch `ccr-c55602af-jrd5ji-stab1`, gate 49602031647; "WebView" below and
`docs/validation/windows-stabilisation-2026-12-15.json`). First installer: branch
`ccr-c55602af-jrd5ji-installer`, gate run 49443922244 (at 1dc1988, with the
installer job) green on windows-2022 and windows-2025; details in "Evidence"
and `docs/validation/windows-installer-2026-12-15.json`.
Nothing is released: the installers are CI artifacts, signed with a key that
exists only for one CI run.

## What it installs

One per-user installer (Inno Setup 6, `packaging/androdos-engine.iss`); no
administrator is needed and nothing is written for other users.

| What | Where |
|---|---|
| Program (engine, runtime, Framework, run script, license, `install-manifest.json`) | `%LOCALAPPDATA%\Programs\AndroDos Engine` |
| Apps' data (one folder per app, `run-app`'s data root) | `%LOCALAPPDATA%\AndroDos Engine\Apps` |
| Apps' AppContainer profiles (`AndroDos.App.<id>`, made by the engine on an app's first run) | Windows: the user's registry (AppContainer mappings) and `%LOCALAPPDATA%\Packages\androdos.app.<id>` |
| While an app that shows notifications runs: its name for Windows; and the user's own switch for it in Windows' settings | `HKCU\Software\Classes\AppUserModelId\AndroDos.App.<id>`, `HKCU\Software\Microsoft\Windows\CurrentVersion\Notifications\Settings\AndroDos.App.<id>` |
| Start menu | `AndroDos Engine\Run an Android app (APK)` and `Uninstall AndroDos Engine` |
| Uninstall entry | `HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\{6153C2DA-76DB-4B7D-B624-629A6AA2D247}_is1` |

The payload is the owner bundle of a qualified gate job
(`scripts/owner/make-owner-bundle.py`; every file checked against the bundle's
manifest): the engine without its test programs, the runtime (with its
`/system`: fonts, original bionic libraries, CA certificates) and the audited
Framework, plus `scripts/owner/owner-run-apk.ps1` (run an APK; now with
`-DataRoot`, which the Start menu entry sets to the data folder above),
`LICENSE.txt` and `THIRD-PARTY-NOTICES.txt` (the open source components with
their licences, from `packaging/`; `scripts/third-party-notices.py` makes and
checks it, and the build stops if a file of the payload belongs to no component
in it).

The WebView provider (our own `com.androdos.webview`, built in CI from
`art/framework/webview/provider`) ships as an AndroDos package, not an APK:
`runtime/system/app/AndroDosWebView/AndroDosWebView.adpkg`, with its native
library `lib/x86_64/AndroDosWebView2.dll` (our WebView2 bridge, built with the
pinned SDK, signed like every PE file) and the SDK's notice. See "WebView".

It does **not** ship: any APK (the fixture and Markor APKs of the bundle are
left out), the WebView2 runtime (Windows' Evergreen runtime is used), FFmpeg,
or any Google prebuilt. `installer-build.py` scans the payload for these
(APK/ZIP content, WebView2 runtime and FFmpeg file names, `prebuilts`
folders, Google app names; an `.adpkg` other than the provider's) and fails
the build on a hit.

## WebView

The provider package format (`scripts/framework-windows-tests.py`,
`write_provider_package`; read by `engine/src/sandbox.cpp`,
`stage_provider_package`): a text header `ANDRODOS-PACKAGE 1`, then
`package com.androdos.webview output AndroDosWebView.apk bytes <n> sha256 <hex>
records <k>`, then k records (`<bytes> <name>`: each entry's local header and
data, `classes.dex`, `resources.arsc`, `AndroidManifest.xml`, `res/...`, then
the APK signing block, the central directory and its end), then their bytes.
The file is not a ZIP and has no `.apk` name.

Pinning, equivalent to the APK's: the CI build verifies the provider's v2
signature with the official apksigner and records its SHA-256; staging checks
that hash and writes it into the package header; the installer build checks
the header again (records cover exactly the pinned size, SHA-256 equal) and
lists the package's own SHA-256 in `install-manifest.json` inside the signed
Setup. At each app start the engine reads the installed package, checks the
header, the records and the pinned SHA-256, and only then stages the signed
provider package read-only for the app's AppContainer, where the host package
manager reads it with the original `PackageParser` (signing certificate
collected) and the original `WebViewFactory` loads it
(`ANDRODOS_WEBVIEW_PROVIDER_PACKAGE staged ... sha256=<pinned>`). Every
other run (gates, app matrix, WebView tests) stages the provider the same way.

## Upgrade, rollback, uninstall

- **Upgrade:** run the newer Setup. Every install first removes the program
  folders (`engine`, `runtime`, `framework`, `docs` and the top-level program
  files), then installs its own files: the program is exactly that version's
  file set. The data folder and the AppContainer profiles are never touched by
  an install, so apps keep their data and their AppContainer SID.
- **Rollback:** run the previous version's Setup over the newer one. The same
  rule leaves exactly the previous version's files (CI checks that a file only
  the newer version has is gone). Keep the previous Setup to be able to roll back.
- **Language**: Hebrew, English or French, that of Windows (English for any
  other). `/LANG=he`, `en` or `fr` chooses one.
- **Uninstall** (Settings > Apps, or the Start menu entry) asks whether to
  delete the apps' data too (default **No**, keep). Kept data is found again by
  a later install. Deleting removes the data folder and every
  `AndroDos.App.*` AppContainer profile (`DeleteAppContainerProfile`) and
  notification key. Silent
  uninstall keeps the data unless `/DELETEDATA` is given (`/KEEPDATA` says
  it explicitly):
  `unins000.exe /VERYSILENT /DELETEDATA`. The uninstall log states the
  decision (`AndroDos data: kept` / `deleted`).
- Nothing else is written: CI compares `%LOCALAPPDATA%`, `Programs`,
  `Packages`, `%APPDATA%`, the Start menu, the desktop, `HKCU\Software`, the
  HKCU and HKLM uninstall entries and the AppContainer profiles with a
  snapshot taken before the first install. After uninstall with deletion
  nothing new is left (only Windows' own `Packages` folder, if the first
  AppContainer profile on that machine created it); after uninstall keeping
  data only the data folder and the app's profile are left. Entries other
  software of the runner image writes meanwhile (Firefox's background tasks
  made `Mozilla` on windows-2025, run 49442355219) are reported in
  `other_software_created`, not counted.

## Signing

CI (`scripts/installer/installer-build.py`, windows-2022):

1. A self-signed code-signing certificate (RSA 3072, SHA-256, 30 days,
   subject `CN=AndroDos CI per-run test signing`) is created in the build
   job's `CurrentUser\My` store with a **non-exportable** key. The key never
   exists as a file and is deleted (`Remove-Item -DeleteKey`) at the end of
   the job; the build report records that. Only the public certificate
   (`androdos-ci-signing.cer`) is uploaded. No key is committed.
2. `signtool sign /fd SHA256` signs every PE file of the payload (found by
   content: the runtime's JNI libraries are PE files named `.so`) and the
   PowerShell script; Inno Setup's `SignTool` signs the uninstaller and Setup.
   Non-PE files (jars, ELF libraries, boot image, fonts, data) cannot carry an
   Authenticode signature: they are covered by the manifest below, which ships
   inside the signed Setup.
3. Verification: `signtool verify /pa` and `Get-AuthenticodeSignature` must
   say Valid with the run's thumbprint, for every signed file and both Setups,
   with the certificate trusted only on that runner for the check. On each
   test host Setup is first checked **not** Valid before the certificate is
   trusted, then every installed signed file and `unins000.exe` are checked
   after each install.
4. Manifests: `install-manifest.json` in the program folder and
   `AndroDos-Engine-Setup-<version>-x64.install-manifest.json` beside each
   Setup list every shipped file with its size, SHA-256 and whether it is
   signed; `release-manifest.json` adds both Setups' hashes and the signer.

Without a paid certificate (owner decision: public distribution without one)
Windows SmartScreen shows "Unknown publisher" for a CI-signed Setup; users
must choose "More info > Run anyway". A per-run key cannot build reputation;
publishing the `.cer` thumbprint with a release lets users check the file.

### Signing with the owner's certificate

Only the signing command changes; the payload, manifests and checks stay:

1. Import the certificate into the signing machine's `CurrentUser\My` (a PFX
   or a hardware token / cloud HSM with its CSP; never commit the key or put
   a PFX in the repository; in CI use an encrypted secret or a signing service).
2. In `installer-build.py` replace the per-run certificate with the owner's
   thumbprint (`/sha1 <thumbprint>`), drop the temporary trust (a real
   certificate chains to a trusted root), and add a timestamp:
   `signtool sign /fd SHA256 /tr http://timestamp.digicert.com /td SHA256 /sha1 <thumbprint> <files>`
   (any RFC 3161 timestamp server of the CA). The same command goes into
   ISCC's `/Sandrodos=...`.
3. `signtool verify /pa /all` on every signed file and on Setup; the test job
   then needs no certificate import.

## CI

- `.github/workflows/installer-windows.yml`: job `build` (windows-2022) builds
  two installers from the same payload, the previous version `0.2.0.1` and the
  candidate `0.2.0.2` (which adds `docs/INSTALLER.md`, so upgrade and rollback
  switch between different file sets); job `test` on windows-2022 and
  windows-2025 runs `scripts/installer/installer-windows-tests.py`, which writes
  `installer-results-<host>/report.json` (`passed`).
- Called by `art-dex-windows.yml` (job `installer`, after `windows`, when
  `app_probe` is set) with the owner bundle of the same run; can be
  dispatched alone with `bundle_run=<gate run id>`.
- Steps on each host: signatures; clean install of `0.2.0.1` (per user, only
  the program folder, Start menu folder and HKCU uninstall entry appear; the
  files are exactly the manifest's); the signed resource fixture APK
  (`com.androdos.resourcefixture`, the bundle's, verified by hash) through the
  installed engine with the installed run script (Windows PowerShell 5.1) to
  a clean close; run-app's own checks decide (`passed`: AppContainer token
  with the app's SID, the user's canary file beside its data refused with
  `ERROR_ACCESS_DENIED`, i.e. `host_read` = -5, lifecycle ran and closed; no
  internet capability); a marker file in the app's data; upgrade to `0.2.0.2`
  and run (same SID, `data_existing`, marker); rollback to `0.2.0.1` and run;
  uninstall keeping data; reinstall `0.2.0.2` and run on the kept data;
  then the signed WebView fixture (`com.androdos.webviewfixture`, the bundle's,
  verified by hash) through the installed engine: no APK installed, the
  installed provider package is the manifest's, the engine staged it with the
  pinned SHA-256, `PackageParser` collected its signing certificate, the
  original `WebViewFactory` created the provider, WebView2 ran in the app's
  AppContainer (job widened, every WebView2 process in it) and the app closed
  with run-app's checks (AppContainer, `host_read` -5); uninstall deleting
  data (both apps' profiles) and the snapshot comparison.

## Evidence

WebView in the installed product, merged at a63375c
(`docs/validation/windows-stabilisation-2026-12-15.json`): gate 49602031647 (14487bb, with the app matrix; windows-2022 re-run once after a lost runner) green on both hosts; installer tests `passed: true` on both. The installed engine staged the pinned provider package (`records=9 bytes=49356`, SHA-256 checked), `PackageParser` collected its certificate (`collected=1 scheme=2`) and `WebViewFactory` created the provider on both hosts; on windows-2025 WebView2 158 ran in the app's AppContainer (job widened to 16, 7 processes, all in the AppContainer); on windows-2022 the image's WebView2 131 is below the engine's minimum (156), so the engine did not start it and the job stayed at one process, as in the WebView gate on that image. Gate 49577351717 (6eb373c) found that windows-2022 case.

First installer, merged at e67e3d8; `docs/validation/windows-installer-2026-12-15.json`.

- Gate 49443922244 (1dc1988; framework, resource, graphics, hwui, canvas,
  image, system font, font and app probes; no app matrix): green. windows and
  app-regression on both hosts; MediaPlayer (non-blocking) passed on both;
  installer build green; installer tests `passed: true` on windows-2022 and
  windows-2025 (Setup 0.2.0.1 `78f606d2…`, 220 files; 0.2.0.2 `299c83f3…`, 221
  files; 19 signed files plus the uninstaller Valid after each install; the
  fixture `appcontainer` 1, `host_read` -5 in all four runs; nothing left after
  uninstall with deletion).
- Branch validation of the installer workflow alone (bundle of gate
  49421392555): 49437549354 and 49439263375 (Windows PowerShell module
  loading in the build, fixed), 49440818756 (`unins000.msg` accepted),
  49442355219 (windows-2022 green; windows-2025: the image's Firefox entries).

## What remains for M6

- The owner's certificate (or a decision to ship CI-signed builds with a
  published thumbprint) and a timestamped release signature.
- An interactive check of the uninstall question (CI covers both answers with
  `/KEEPDATA` and `/DELETEDATA`; the question itself is only shown interactively).
- A run as a standard (non-administrator) user on a clean machine outside CI
  (CI runners are administrators; the installer itself requests no elevation).
- An upgrade from a real earlier release once one exists (CI uses two
  versions built from one payload).
