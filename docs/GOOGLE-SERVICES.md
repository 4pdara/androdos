# Google services (M4): what the owner delivers and how it is used

Status: everything that needs no Google file is built (22 December 2026); waiting for
the owner's delivery.
Owner decisions behind this page: docs/CODEX-HANDOFF.md, "Owner decisions —
14 December 2026" (Google states its approval; the genuine Google Play services,
not microG).

## What is needed from the owner

The engine is Android 16 (`android-16.0.0_r1`) on x86_64.

1. **Packages from Google's partner channel**, unmodified and signed by
   Google, for x86_64 (or universal) and Android 16:
   - Google Play services, `com.google.android.gms` (GmsCore): accounts, FCM
     push, Maps, location, Play Integrity;
   - Google Services Framework, `com.google.android.gsf`: device registration;
   - Google Play Store, `com.android.vending`: installing and updating apps,
     licensing;
   - if the partner package has them: `com.google.android.maps.jar` with its
     permission file, and the system configuration files
     `privapp-permissions-google.xml`, `default-permissions-google.xml` and
     `google.xml` (sysconfig).
2. **The approval's scope**: the agreement's reference and the product and
   platform it covers (Windows x64). Kept outside the repository.
3. **Device certification (Play Protect)**: whether Google certifies AndroDos
   as a device, and if so the registered build fingerprint and model. Without
   certification GMS runs, sign-in and push work, but Play Integrity cannot
   report a certified device, so banking apps and Google Pay may refuse.
   Certification needs Google's compatibility suites (CTS, GTS).
4. **The redistribution terms in writing**: whether the installer may include
   the packages, or the user downloads them from Google at install time.
   Until they are on record the packages are used only for testing.

## How they are delivered and checked

- The repository is public: no Google binary is ever committed to it (the
  `.gitignore` refuses `*.apk`, `*.apks` and `*.xapk`), mirrored, or
  fetched from a third-party site or a phone.
- The owner puts the files in a private place that CI can read: for example a
  private GitHub repository's release, or private storage. Its base URL goes
  in the repository secret `GMS_SOURCE_URL` and, if it needs one, a token in
  `GMS_SOURCE_TOKEN`.
- `art/google/gms-inputs.lock.json` pins each file: name, size, SHA-256,
  package, version code, the SHA-256 of every signing certificate, and where it
  runs (its `/system` directory, its Android user, whether it is persistent).
  Permission and sysconfig files are pinned under `configuration`. The values are
  filled from the delivered files together with the owner.
- `scripts/gms-fetch.py --output <folder outside the repository> --report
  <report.json>` downloads each pinned file and accepts it only if:
  - its size and SHA-256 match the pin;
  - it verifies with the Android SDK's apksigner using a v2, v3 or v3.1
    signature;
  - it is signed only by the pinned certificates.

  It refuses an output folder inside the repository. Its report results:
  - `passed: null`: the lock pins nothing yet;
  - `passed: true`: every pinned file was verified;
  - `passed: false`: any mismatch.

## What is ready now (draft for merge, RUN_EVIDENCE)

Built and proved in CI with fixtures of our own, and no Google binary
(art/framework/SYSTEM-APPS.md, branch `ccr-c55602af-jrd5ji-gmsbase`):

- **System apps from a pinned folder.** `run-app ... --system-apps FOLDER
  MANIFEST_SHA256` stages a folder laid out as `/system` (`priv-app`, `app`,
  `etc/permissions`, `etc/sysconfig`, `etc/default-permissions`). Every
  file is pinned by the folder's manifest, and the caller pins the manifest.
  The original PackageParser installs each package and verifies its
  signatures. Each gets `FLAG_SYSTEM`, and `PRIVATE_FLAG_PRIVILEGED` in
  `priv-app`.
- **Permission files.**
  - The original `SystemConfig` reads `privapp-permissions-*.xml` and the
    sysconfig files (features, power-save allowlist).
  - The original `DefaultPermissionGrantPolicy` reads
    `default-permissions-*.xml`.
  - A privileged platform permission is granted only when the allowlist
    allows it; otherwise it is refused, as on an enforcing device.
- **Cross-package Binder.** Another package binds to a system app's
  exported service and calls it with `Binder.transact`. A service that is
  not exported, or whose permission the caller lacks, is refused.
- **Content providers across packages.** Another package queries a system
  app's exported provider, as apps query
  `content://com.google.android.gsf.gservices`. To open it, the caller needs
  the provider's permission.

### Processes of their own (22 December 2026)

Built for this delivery, and described in art/framework/SYSTEM-APPS.md
("Processes of their own"). Each part is proven with four apps of ours
(`samples/art-system-processes`):

- **Isolation.** The packages of one Android user (GmsCore and GSF share one)
  run in a process, an AppContainer and a data folder of their own. A hub outside
  the containers carries Binder transactions and stamps who calls.
- **What runs there:** persistent and bound services, activities (sign-in
  screens), manifest receivers, providers and native libraries.
- **Accounts.** `AccountManager` with an authenticator from a system app:
  adding an account on its screen, tokens, features, visibility. An app cannot
  read the password or data, or change the account.
- **Push.** What a push client does: registers with a started or bound service
  by a PendingIntent that says who it is, and gets a token and messages as
  broadcasts behind its own permission. The service sees the app's real package
  and signing certificate.
- **The manager.** `src/AndroDos.Core/GooglePackages.cs` takes the folder of
  delivered files, checks each file's size, SHA-256, signer, package, version and
  Android user against the built-in list, keeps them in
  `%LOCALAPPDATA%\AndroDos\google`, and passes them to `run-app --system-apps`.
  The list is `gms-inputs.lock.json`, built in: while it is empty the settings
  show nothing. microG and Google's packages cannot both be on. Turning it off
  deletes the files and everything they stored, accounts included.

Evidence, with our own four apps: everything above passed on both Windows
versions ([51612424991](https://github.com/4pdara/androdos/actions/runs/51612424991),
24 December 2026). What the runs showed is in
[SYSTEM-APPS.md](../art/framework/SYSTEM-APPS.md) "How it is proven".

## What only the real files can show

- Whether GmsCore starts here at all. It uses far more of the platform than a
  fixture, and each missing service or method will show up in
  `data\.system\<user>\process.log`.
- Time and memory of packages of Google's size. The files are copied and hashed once, for all apps.
- Whether Google's servers accept an uncertified device. Google's sign-in page itself opens in
  microG's screen on both Windows versions (51583239823); nobody has signed in there yet.
- Modules that GmsCore downloads and loads by itself (Chimera, Dynamite). An app runs such a module's code in its own process. When it
  comes from the package's APK, that works here since 24 December 2026 (both Windows versions, [51612424991](https://github.com/4pdara/androdos/actions/runs/51612424991), and microG's map in 51625664250). When GmsCore has unpacked it into its own data
  (`app_chimera/m`), a phone lets every app read it there. Built here on 25 December 2026 (art/framework/SYSTEM-APPS.md, "Code a package unpacks for others"), to be proven with a
  package of ours on Windows; that Google's modules lie only there, and need nothing else of its data, only the real files can show.
- Real FCM: the connection to Google lives in GmsCore's process, so messages
  arrive only while an AndroDos app is open (system processes end 30 seconds
  after the last app).
- Play Store installing an app: built on 25 December 2026 (art/framework/INSTALL-HOST.md, "A store that belongs to the system"), and to be proven with a store of ours on
  Windows. What Google Play itself does with it, only its files can show. It does not see which apps are installed.
- `com.google.android.maps.jar`, if delivered: the engine takes APKs and
  configuration files only.

Not carried between processes yet: access dialogs
(art/framework/SYSTEM-APPS.md, "Limits"). The account chooser works across
processes since 24 December 2026, and so do file descriptors (files, pipes,
shared memory), addresses given to another package (`content://`), and a
package's code with its native libraries in an app's process, as Google's
modules (maps) run: all passed on both Windows versions ([51612424991](https://github.com/4pdara/androdos/actions/runs/51612424991), system apps gate).

## The day they arrive

1. **Terms first.** The owner has the approval's scope and the redistribution
   terms in writing (above), and a lawyer has read them. Without
   redistribution terms: tests and the owner's own computer only.
2. **Put the files in one folder outside the repository**, unchanged, with their
   permission and sysconfig files. Set `ANDROID_HOME` and print the entries:

   ```
   python3 scripts/gms-lock-entries.py /path/to/delivered
   ```

   It refuses a folder in the repository and a file without a v2 or later
   signature.
3. **Confirm with the owner** that each `signer_sha256` is the certificate Google
   gave the partner for that package, and that packages, versions and `x86_64`
   are what was agreed. The script prints what is there; it does not decide who
   signed it.
4. **Copy the output** into `packages` and `configuration` of
   `art/google/gms-inputs.lock.json`, and update its `status`. Commit the lock
   only. A unit test says that the list is empty; update it in the same change:
   "Google packages: nothing is offered while the list is empty" in
   `tests/AndroDos.Tests/Program.cs`. From here on the settings show "שירותי
   Google המקוריים".
5. **For CI**: put the same files in the private place and set the repository
   secrets `GMS_SOURCE_URL` and, if needed, `GMS_SOURCE_TOKEN`. Then run
   `scripts/gms-fetch.py --output <outside the repository> --report <file>`; it must
   say `passed: true`. Add a workflow step that uses it, never one that uploads the
   files or puts them in an artifact.
6. **First run, on Windows:** in the manager, Settings, "שירותי Google
   המקוריים", choose the folder, then open an app. Read
   `%LOCALAPPDATA%\AndroDos\data\.system\hub.log` and each user's
   `process.log`. Fix what is missing in the host; never change a package.
7. **Prove in CI** on windows-2022 and windows-2025: the services start;
   sign-in with a test account the owner provides; an FCM message arrives; Play
   Store opens. Then WhatsApp with real registration, and Waze.
8. **Before the public gets it:** a section about Google's services in the privacy
   policy and terms (`src/AndroDos.Desktop/Services/LegalTexts.cs`): what goes to
   Google, that accounts are kept on the computer, and how to delete them.
   Draft it, marked "טיוטה, לבדיקת עורך דין", and wait for the lawyer. Then the
   accessibility check of the new settings row.
