# Google services (M4): what the owner delivers and how it is used

Status: prepared, waiting for the owner's delivery (15 December 2026).
Owner decisions behind this page: docs/CODEX-HANDOFF.md, "Owner decisions —
14 December 2026" (Google states its approval; the genuine Google Play services,
not microG; Play Integrity is never forged).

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
   Certification needs Google's compatibility suites (CTS, GTS); it is never
   imitated.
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
  package, version code, and the SHA-256 of every signing certificate. The
  values are filled from the delivered files together with the owner.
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

Still needed for the real packages:

- one process per package, or at least a host process for GmsCore's
  persistent services, and Binder between AppContainers;
- system apps' native libraries, activities and receivers;
- the accounts and FCM services GmsCore registers with the system;
- device certification (above).

## What happens when they arrive

1. Pin the files in the lock with the owner, and add the two secrets.
2. Install GmsCore, GSF and Play Store into the engine as privileged system
   apps with Google's own permission files (`--system-apps`, with the folder
   built from the pinned files). Then prove in CI on
   windows-2022 and windows-2025:
   - the services start;
   - account sign-in works, with a test account the owner provides;
   - an FCM push message is delivered;
   - Play Store opens.
3. Then WhatsApp with real registration, and Waze.
