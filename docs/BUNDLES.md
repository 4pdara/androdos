# App bundles: .apks, .apkm, .xapk

Status: branch `ccr-c55602af-jrd5ji-bundles`, not merged. Evidence: see the
end of this file.

Apps downloaded from APKMirror, APKPure or exported with SAI or bundletool
often come as a bundle: a ZIP that holds the base APK and the split APKs a
phone gets from Google Play. The manager (desktop app and `AndroDos.Cli`)
accepts them beside single `.apk` files. The engine already installs split
sets as PackageManager does (`art/framework/SPLIT-APK.md`); the manager
chooses the splits, verifies them, stores them and passes each with
`--split` to `run-app`.

## Accepted

| Kind | Layout |
| --- | --- |
| `.apks` (SAI) | `base.apk`, `split_*.apk`, optional `meta.sai_v2.json` (`label`) |
| `.apks` (bundletool) | `splits/*.apk`, optional `toc.pb`; `standalones/` is ignored (whole APKs for old devices) |
| `.apkm` (APKMirror) | `base.apk`, `split_*.apk`, `info.json` (`app_name`) |
| `.xapk` (APKPure) | `<package>.apk`, `config.*.apk`, `manifest.json` (`name`) |

The app name shown is the one in the bundle's metadata file, else the file
name; it can be edited before installing. Nothing else is taken from the
metadata: the base is the APK whose manifest has no `split` attribute.

## How the intake works (`src/AndroDos.Core/AppBundles.cs`)

1. The bundle is opened as a ZIP: at most 4 GB, 10,000 entries, 500 APKs,
   1 GB per entry, 4 GB expanded; exact duplicate names, absolute paths,
   `:` and `.`/`..` segments are refused; encrypted entries are refused.
   Nothing is executed. Every APK is extracted to the staging folder under a
   numbered name (an entry name never becomes a path) and gets the APK
   preflight (`ApkFiles.InspectArchive`).
2. The manifests give each APK's split name. Exactly one base, each split
   name once.
3. Splits chosen for this PC, per module (the base and each feature):
   - ABI: one for the whole app, the first that every module with native code
     has: `x86_64`, then what the engine says it translates
     ([ARM-TRANSLATION.md](ARM-TRANSLATION.md)): `arm64_v8a`, and `armeabi_v7a`
     or `armeabi` of an engine that says `"arm32_apps":true`. Native code
     (`lib/<abi>/`) for 32-bit x86 only is refused.
   - Density: the bucket nearest the density the engine gives apps on this
     PC (ldpi 120 ... xxxhdpi 640; a tie goes to the higher one): 160 x the
     primary monitor's effective DPI / 96, where the engine opens an app's
     windows (Windows 100% = 96 DPI = Android mdpi 160, 150% = hdpi 240,
     200% = xhdpi 320; `DisplayDensity` in AndroDos.Core, the engine's
     `HostDisplayManager`). The desktop app and the CLI use it; the CLI's
     `--dpi N` overrides it. A window moved to a monitor with another scale
     changes the density (art/framework/WINDOW-HOST.md); resources from the
     chosen density split still resolve there (Android scales them).
   - Languages: he (also the legacy `iw`), en and fr, and the Windows user's
     display languages (`WindowsLanguages`, the list the engine gives apps as the
     device's); the base keeps its own default resources. A bundle that has
     language parts, but neither a part nor resources in its base for the first
     of the Windows languages, says so before the installation
     (`BundleIntake.MissingLanguage`): the app will be in another language.
     Report #26's Moovit was such a file: 35 APKs with English and French parts
     and no Hebrew one. A choice of language inside an app cannot add a part.
   - Every feature split, with its own configuration splits; other
     configuration splits (for example texture formats) are kept.
   At most 64 APKs (the engine's limit).
4. Every chosen APK is verified with AndroDos's own verifier
   (`ApkVerifier`, APK Signature Scheme v3/v2) and must have the base's
   package name, signer and versionCode. Splits that are not chosen are
   deleted without being verified.
5. The base and the splits are stored by SHA-256 in `apks\` like a single
   APK. The catalog entry (`apps.json`) keeps the base's SHA-256 in `Sha256`
   and adds `Splits` (SHA-256 of each split) and `SplitNames`; older
   catalogs without them load unchanged. An update keeps the rules of a
   single APK (same package, same signer, versionCode not lower).
6. Launch checks every stored part's SHA-256 and runs
   `run-app RUNTIME base.apk FRAMEWORK SHA256 DATA_ROOT APP_ID [--internet] --split <sha>.apk ...`.
   The engine then checks the set again as PackageManager does (one package
   and version, matching certificates, required split types).

`AndroDos.Cli bundle FILE` shows what would be installed (base identity,
chosen splits with their role, skipped splits) without importing.

## Refused, with the reason shown in the desktop app's language

| Refusal | Why |
| --- | --- |
| Not a ZIP, or encrypted entries | Newer APKMirror `.apkm` files are encrypted for APKMirror's own installer. The message says to open the file with the APKMirror Installer, or to download the app as a plain APK or an unencrypted bundle. |
| No base / two bases / a split twice | Not a complete split set. |
| Other package, other signer, other versionCode | Every part must come from the same app build and key. |
| Native code only for ABIs the engine does not run | AndroDos runs x86_64 code and translates the ARM code that its engine names (`doctor`: `arm64_apps`, `arm32_apps`). It does not run 32-bit x86 code. Single APKs too. |
| OBB expansion files (`Android/obb/...` or `expansions` in `manifest.json`) | Expansion files are not supported yet. |
| A chosen part that does not verify | Same rule as a single APK. |
| Structure (unsafe or duplicate names, no manifest) / size | As for a single APK. |

Single APKs: entry names that differ only by case (`res/aB.xml` and
`res/Ab.xml`, common in large R8-optimized apps) are distinct ZIP entries and
are accepted, as on Android; before this change the preflight compared names
case-insensitively and refused such APKs ("Ambiguous or unsafe APK entry
name", seen with a real APKMirror YouTube APK). The desktop app now titles
each failure by its class (structure, signature, ABI, size) instead of
showing the signature message for every refusal.

## Tests

- `tests/AndroDos.Tests`: split choice (ABI, density, languages, features,
  orphan configuration splits, ARM with and without the translator), `.apks` (SAI and bundletool
  layouts), `.apkm` and `.xapk` with their metadata, every refusal above,
  library round-trip (stored parts, catalog reload, `--split` arguments,
  changed split blocked before launch, updates), old catalogs, case-distinct
  entries accepted and exact duplicates refused. The bundles are built in the
  test from really signed test APKs.
- Windows end to end (`windows.yml`, job "Single Setup",
  `scripts/combined-setup-windows-test.py`): the gate's split fixture
  (`samples/art-split`: base, `config.iw`, `config.mdpi`, `config.x86_64`,
  `feature`; from run 50685401668's `androdos-owner-test-bundle`, each file's
  SHA-256 pinned in the workflow) is zipped into an `.apks` in the test,
  imported with the installed manager's CLI and launched through the
  installed engine: `apks` 5 in run-app's proof, AppContainer, host file
  refused (`host_read` -5), `ANDRODOS_PACKAGE_INSTALLED ...
  splits=config.iw,config.mdpi,config.x86_64,feature certificates=1`.
  No APK or bundle is committed.

## Limits

- OBB expansion files are refused (not placed under the app's data).
- Encrypted APKMirror files cannot be opened.
- The pinned gate's artifacts expire (the signed fixture on 27 December
  2026, the owner test bundle with the split fixture on 19 January 2027); a
  later run needs newer pins.

## Evidence

Desktop workflow run 50782155553 at 9068868 (this branch): all four jobs
green on windows-2022 and windows-2025. Core tests 36/36 and the rendered UI
smoke in the "Windows" jobs; in "Single Setup" on both hosts the `.apks` was
imported (5 of 5 APKs chosen, 4 splits stored by SHA-256) and launched by the
installed manager through the installed engine: proof `passed` true,
`appcontainer` 1, `host_read` -5, `apks` 5, window after 1.5 s, clean close,
`ANDRODOS_PACKAGE_INSTALLED package=com.androdos.splitfixture versionCode=7
... splits=config.iw,config.mdpi,config.x86_64,feature certificates=1`
(artifacts `single-setup-results-windows-2022` and `-windows-2025`).
