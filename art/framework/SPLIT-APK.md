# Split APK install (merged at 7ec0839)

Status: implemented on branch `ccr-c55602af-jrd5ji-splitapk` (last code
commit 89bfc08, main bdda4fb merged). Evidence: full gates 49353819104 and
49353889171 and compiler 49326642357 at 89bfc08, green on windows-2022 and
windows-2025: the split APK gate (`windows-split-apk-results`), the owner
scripts with the split folder, and every other required report; no
0xC0000374 in any log (`docs/validation/windows-split-apk-2026-12-14.json`). Owner decision of 14 December 2026
(docs/CODEX-HANDOFF.md, "Owner decisions"): split APK install is approved.

An app installed from Google Play is stored on a phone as `base.apk` and
split APKs in `/data/app/<package>-<id>/`: configuration splits for the
screen density (`split_config.xxhdpi.apk`), the languages
(`split_config.he.apk`) and the CPU ABI (`split_config.x86_64.apk`), and
feature splits (`split_<feature>.apk`). `run-app` now installs and runs such
a set the way PackageManager does, with the original parsing code.

## Use

```
AndroDos.Engine.exe run-app RUNTIME FOLDER FRAMEWORK.jar SHA256 DATA_ROOT APP_ID [--internet]
AndroDos.Engine.exe run-app RUNTIME base.apk FRAMEWORK.jar SHA256 DATA_ROOT APP_ID --split split_a.apk --split split_b.apk
```

`FOLDER` holds `base.apk` and the splits (every `*.apk` in it). The owner
script takes the same: `owner-run-apk.ps1 -Apk C:\folder` or
`owner-run-apk.ps1 -Apk C:\base.apk C:\split_config.x86_64.apk ...`; its
report lists the splits, the splits the engine installed
(`installed_splits`) and a refusal (`install_refused`: PackageManager's
status and message, file names only).

## What happens

1. **Placement (engine, `engine/src/sandbox.cpp` `app_apks`).** The engine
   places every APK read-only in the app's guest code directory
   `/data/app/<id>/`, under its own file name (plain names ending in
   `.apk`, each once, at most 64; an APK file argument is `base.apk`).
   It does not read the APKs: which one is the base, and whether the set
   belongs together, is decided in the app process by original code.
2. **Validation (app process,
   `art/framework/host/java/com/androdos/host/HostPackageInstaller.java`).**
   When `/data/app/<id>/` holds more than `base.apk` (or no `base.apk`), the
   set is checked as PackageManager checks an install session, in this
   order:
   - `ApkLiteParseUtils.parseClusterPackageLite` (original): one package
     name and one versionCode in every APK ("Inconsistent package",
     "Inconsistent version"), each split name once ("defined more than
     once"), a base APK ("Missing base APK");
   - the split types the base requires (`android:isSplitRequired`,
     `android:requiredSplitTypes`) among the splits' `android:splitTypes`:
     the condition of PackageInstallerSession.validateApkInstallLocked
     (system_server code, so it is written in the host from it:
     `INSTALL_FAILED_MISSING_SPLIT`, "Missing split for <package>"). This is
     how a configuration split is matched to its base;
   - `PackageParser.parsePackage(directory)` (original): every manifest, and
     for apps that load splits in isolation, the split dependency tree
     (each configuration split's `configForSplit` names a feature split of
     the set; `uses-split` targets exist; no cycles);
   - `PackageParser.collectCertificates(pkg, false)` (original): every
     APK's signature verified (APK Signature Scheme v3/v2, or JAR signing
     for old targets) and every split signed exactly as the base
     (`INSTALL_PARSE_FAILED_INCONSISTENT_CERTIFICATES`, "has mismatched
     certificates"). The verifier first asks IncFS for a v4 signature:
     `IncrementalManager`'s natives answer as on a device whose files are
     not on IncFS (Windows has none; `art/windows/java/framework_services.cpp`),
     so it verifies the v3/v2 signing block. That check digests the APK in
     1 MB chunks mapped with `Os.mmap`: `libcore.io.Linux.mmap`/`munmap`
     are implemented for owned files, read-only or shared and writable
     (`art/windows/java/owned_files.cpp`; Windows maps from 64 KB
     granules, so the view starts at the granule and the address returned
     is the requested byte; FileChannel.map's quota). Runs 49292241722 and
     49310518665 failed at these two natives before they were registered.

   A refusal prints `ANDRODOS_PACKAGE_INSTALL_REFUSED error=<status>
   message=<message>` (guest paths only) and the launch ends before any app
   code runs, as any failed app start does (run-app exits 1 after
   "AppContainer child exit 3", with no passing proof). An accepted set prints
   `ANDRODOS_PACKAGE_INSTALLED package=... versionCode=... base=... splits=...
   certificates=N`.
3. **ApplicationInfo.** As PackageManagerService's scan records an install,
   the parsed package gets `splitSourceDirs` and `splitPublicSourceDirs`
   (the splits' guest paths, in the parser's split-name order); the parser
   itself sets `splitNames`, `splitDependencies` and
   `splitClassLoaderNames`. Every ApplicationInfo the host generates from
   the package (bindApplication, the `package` service's
   getApplicationInfo, getPackageInfo with `splitNames` and
   `splitRevisionCodes`) carries them.
4. **Resources and code (original, unchanged).** `LoadedApk` passes
   `splitSourceDirs` as the split resource directories to the original
   `ResourcesManager`, whose `AssetManager` loads every split's
   resources, so density and language configuration splits resolve as on a
   phone; `LoadedApk.makePaths` adds the splits to the app's class loader
   (feature splits with code; splits without dex are resource-only
   entries), unless the app asks for isolated split loading.
5. **Native libraries.** As NativeLibraryHelper: the first supported ABI
   (the device's primary ABI first) found in any APK of the set is chosen,
   and that ABI's `lib/<abi>/*.so` from the base and every split are
   extracted to `nativeLibraryDir`, the same way as for a single APK.

One APK alone is parsed exactly as before (no new checks).

## Evidence: the split fixture

`samples/art-split`, built in CI by `scripts/split-apk-fixture.py` with the
SDK's aapt2, d8, zipalign and apksigner and the NDK (no APK is committed):

| File | Content |
| --- | --- |
| `base.apk` | `SplitActivity`, `isSplitRequired`, `requiredSplitTypes="base__abi"`; no native code, no swatch value |
| `split_config.mdpi.apk` | density split (`aapt2 --split`): the only value of `drawable/split_swatch` (a 48x48 PNG of 0x129a6b) |
| `split_config.iw.apk` | language split (`aapt2 --split`): the Hebrew `split_greeting` |
| `split_config.x86_64.apk` | ABI split (`splitTypes="base__abi"`): `lib/x86_64/libsplitnative.so`, natives registered with `MAKE_JNI_NATIVE_METHOD` (pinned libnativehelper header) |
| `split_feature.apk` | feature split with code: `com.androdos.splitfixture.feature.FeatureGreeter` |

The device is he-IL at 160 dpi, so the language and density splits are the
ones Play would deliver. The window shows the Hebrew string (blue), the
swatch, `libsplitnative x86_64 sum=5050` (green) and `feature split class
FeatureGreeter` (red). `scripts/split-apk-windows-tests.py` (a required step
of `art-dex-windows.yml`, report `windows-split-apk-results`) reads the
window back from outside and checks each row's pixels where the app laid it
out, the app's own report (ApplicationInfo and PackageManager split fields,
the extracted library, the class loader path), the install line, guest
paths, no fault and no 0xC0000374. It then runs the refused sets:

| Set | Expected refusal |
| --- | --- |
| `negative-signature` (mdpi split signed with another key) | `INSTALL_PARSE_FAILED_INCONSISTENT_CERTIFICATES`: `/data/app/<id>/split_config.mdpi.apk has mismatched certificates` |
| `negative-version` (ABI split with versionCode 8) | `INSTALL_PARSE_FAILED_BAD_MANIFEST`: `Inconsistent version ...` |
| `negative-missing-base` (the four splits) | `INSTALL_PARSE_FAILED_BAD_MANIFEST`: `Missing base APK in /data/app/<id>` |
| `negative-missing-abi` (no ABI split) | `INSTALL_FAILED_MISSING_SPLIT`: `Missing split for com.androdos.splitfixture` |

Each must end with no window, a failed launch and exactly that refusal.
`scripts/owner/owner-scripts-ci.py` runs `owner-run-apk.ps1` on the bundle's
split folder (clean run, four installed splits) and on `base.apk` with the
splits but not the ABI split (refused, reported).

## Results (runs 49353819104 and 49353889171, both hosts)

- Accepted set: `ANDRODOS_PACKAGE_INSTALLED ... splits=config.iw,config.mdpi,config.x86_64,feature certificates=1`;
  the window within 1.8-2.8 s; the app's report: `שלום מפיצול השפה`, the
  swatch 48x48 `ff129a6b`, `libsplitnative x86_64 sum=5050`, `feature split
  class FeatureGreeter`, `splitNames`, `splitSourceDirs` and
  `splitPublicSourceDirs` (`/data/app/com.androdos.splitfixture/split_*.apk`)
  from the context and from PackageManager, `nativeLibraryDir` holding
  `libsplitnative.so`; read back from the window: the swatch's centre and
  corners (18,154,107), and each text row in its own colour where the app
  laid it out.
- Refused sets: each with exactly the status and message in the table
  above, no window, in 2-3 s.
- `owner-run-apk.ps1`: the split folder ran to a clean close
  (`installed_splits` the four names, `libsplitnative.so` loaded); base.apk
  with the splits but no ABI split reported `install_refused`
  `INSTALL_FAILED_MISSING_SPLIT`.
- Fixes found on the way: IncrementalManager natives (v4 lookup) and
  `Os.mmap` for owned files (v2/v3 digests) were missing; the sample's
  sources keep LF on Windows checkouts (their hashes are checked).

## JAR signatures

An app for API 29 or older may have a JAR (v1) signature alone, as every app had
before Android 7. The manager verifies it (`src/AndroDos.Core/JarSignature.cs`)
and refuses one for API 30 or newer, as Android does.

In the engine the original `ApkSignatureVerifier` reads such an APK through
`StrictJarFile`, whose five natives AndroDosFrameworkResources.dll registers
(`art/framework/windows/strict_jar.cpp`, over the pinned libziparchive). It is
used for a set, and when an app reads signing certificates from
`PackageManager`, which many old apps do to check their own.

Test: `scripts/old-app-windows-tests.py`, fixture `samples/art-old` built by
`scripts/old-app-fixture.py`: target API 22, signed by the SDK's apksigner with
SHA-1 digests, as one APK and as a set, a set changed after signing (refused),
and the same app for API 30 (refused by the manager). Passes on both servers (full gate [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)).

Apps for API 27 or older get the `org.apache.http.legacy` library (Apache
HttpClient) from Android without asking, others when their manifest names it
with `<uses-library>`. The engine does the same (`HostSharedLibraries`): AOSP's
`external/apache-http`, pinned by `apache-http-inputs.lock.json` and built
unchanged by `scripts/apache-http-build.py` (192 KB), staged at
`/system/framework/org.apache.http.legacy.jar`. The original `LoadedApk` gives it
a class loader of its own, before the app's code; it is not a boot jar, so an
app that brings its own copy keeps it. The fixture reads a page with
`DefaultHttpClient` and records it as `apache_http`.

## Limits

- One APK alone is not checked against `isSplitRequired` by the engine. The manager refuses it before
  the installation, and a split by itself, with words that say what to download (`InstallRefusals.RequireWhole`).
- Signatures are verified only for split sets (a single APK is run as
  before, unverified by the engine).
- No incremental install, no install of a split into an installed app
  (each run installs the set given), no `pm` command.
- Isolated split loading (`android:isolatedSplits`) follows the original
  LoadedApk path but has no fixture yet.
