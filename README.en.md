# AndroDos

[גרסה עברית (Hebrew, main README)](README.md)

AndroDos runs Android apps directly on Windows x64, with no virtual machine and no emulator. This repository is the **independent Windows engine**, also called "research track A". The project is in development. There is no release yet.

> State as of 6 December 2026. The most up-to-date sources are [CODEX-HANDOFF.md](docs/CODEX-HANDOFF.md) and [RELEASE-X64.md](docs/RELEASE-X64.md). Evidence is kept in [docs/validation](docs/validation).

## What AndroDos is and how it differs from an emulator

Emulators and systems such as Windows Subsystem for Android or Google Play Games run a complete Android system inside a virtual machine. AndroDos works differently:

- **Android's original ART runtime** (reference point Android 16, `android-16.0.0_r1`) is built from source as ordinary Windows code and runs the app's Java/Kotlin code.
- **The original Android 16 Framework** (ActivityThread, ViewRootImpl, Resources, Skia/HWUI in CPU mode, Minikin and SQLite) runs in the same process.
- **Each app runs as its own Windows process inside an AppContainer**, Windows' isolation mechanism. Each app has its own persistent profile and data directory.
- **System services** that Android normally provides through system_server are implemented as local Java services inside the app's process ([`art/framework/host/java`](art/framework/host/java)).
- **Windows and input** are ordinary Win32 windows. Mouse, keyboard and the Windows input method (Hebrew included) are translated into Android events ([`art/windows/java`](art/windows/java), the `framework_*.cpp` files).
- **App NDK libraries** (`.so` files) are loaded by AndroDos's own ELF loader ([`art/windows/NDK-HOST.md`](art/windows/NDK-HOST.md)).

The engine uses no external Android engine (emulator, VM or third-party runtime). [Original design](docs/ENGINE-DESIGN.md).

## Two tracks

On 5 December 2026 the owner decided to run two tracks in parallel ([decision](docs/CODEX-HANDOFF.md#owner-decision--5-december-2026-two-tracks-in-parallel), [the review that preceded it](docs/STRATEGY-REVIEW-2026-12-05.md)):

| Track | What it is | Where |
| --- | --- | --- |
| A: independent Windows engine | The original ART and Framework as Windows code, no VM | this repository |
| C: container | An Android container (Waydroid/Lepton style) on the WSL2 kernel shipped with Windows | [4pdara/androdos-ver.wsl2](https://github.com/4pdara/androdos-ver.wsl2) |

Both tracks are active. So far, most of the progress has been on track A.

## Current state: qualified steps

Every step in the table passed on Windows Server 2022 and Windows Server 2025 x64 on GitHub Actions hosted runners. The runs were not on a user's physical PC.

| Step | What was shown | Run | Evidence |
| --- | --- | --- | --- |
| M1: Java on Windows | Original ART creates a VM inside an AppContainer and runs Java from a signed APK, including JNI, exceptions and GC | [47115983654](https://github.com/4pdara/androdos/actions/runs/47115983654) | [document](docs/ART-JAVA-WINDOWS-VALIDATION.md), [JSON](docs/validation/windows-art-java-2026-12-03.json) |
| A1: lifecycle | A signed Activity goes from onCreate to onDestroy through the original ActivityThread and the local system services | [47616003163](https://github.com/4pdara/androdos/actions/runs/47616003163) | [JSON](docs/validation/windows-activity-lifecycle-2026-12-06.json), [design](art/framework/ACTIVITY-HOST.md) |
| A2: window and input | Drawing in a Win32 window, click, Hebrew text through the input method, keys, resize, hover, wheel and close (`ui_verified`) | [47641126560](https://github.com/4pdara/androdos/actions/runs/47641126560) | [JSON](docs/validation/windows-window-ui-2026-12-06.json), [design](art/framework/WINDOW-HOST.md) |
| A3: persistence | Files, SharedPreferences and SQLite are kept across three runs in a persistent profile | [47642767683](https://github.com/4pdara/androdos/actions/runs/47642767683), [47646381429](https://github.com/4pdara/androdos/actions/runs/47646381429) | [JSON](docs/validation/windows-product-run-2026-12-06.json), [SQLite JSON](docs/validation/windows-sqlite-product-run-2026-12-06.json) |
| M2: a real app | Markor 2026.10.0 from F-Droid creates a note with Hebrew text, saves it and reopens it in another run. The test drives the app from outside, as a user does | [47676078972](https://github.com/4pdara/androdos/actions/runs/47676078972), re-qualified in [47697993980](https://github.com/4pdara/androdos/actions/runs/47697993980) | [JSON](docs/validation/windows-markor-m2-acceptance-2026-12-06.json), [re-qualification JSON](docs/validation/windows-markor-m2-requalified-2026-12-06.json) |
| A7 (first part): network | DNS, TCP and HTTPS from Java through Conscrypt and Android's CA certificates. Without the network capability, Windows blocks the request | [47689106264](https://github.com/4pdara/androdos/actions/runs/47689106264) | [JSON](docs/validation/windows-network-https-2026-12-06.json) |
| Security | 8.3 short names and ART's `CanonicalPath` do not expose real Windows paths | [47689106264](https://github.com/4pdara/androdos/actions/runs/47689106264) | [JSON](docs/validation/windows-network-https-2026-12-06.json) |
| A4 (first acceptance): NDK code | An NDK library is loaded with `System.loadLibrary` and runs pthreads, mmap and files inside the AppContainer | [47710512928](https://github.com/4pdara/androdos/actions/runs/47710512928) | [JSON](docs/validation/windows-ndk-library-2026-12-06.json), [design](art/windows/NDK-HOST.md) |

Some limits on the table:
- **A Windows restart** was only simulated: the test deletes the AppContainer profile registration and runs again. CI runners cannot be rebooted, and a real reboot has not been shown yet.
- The SQLite run (47646381429) ended as "cancelled" only because the Markor step exceeded the job's time limit. The Framework step passed on both hosts.
- Apart from Markor, every step was tested on the project's own signed test app ([`samples/art-resource`](samples/art-resource)), not on commercial apps.

## In progress

- **C++ libraries over `libc++_shared.so`**: most real apps use them. Parts of bionic were added (stdio, locale, wchar and more). A function that is still missing stops the process and prints its name. The fixture's C++ library over `libc++_shared.so` (threads, C++ exceptions with a Hebrew message, streams) passed in run [47715847819](https://github.com/4pdara/androdos/actions/runs/47715847819) on Windows 2022 and 2025 ([evidence](docs/validation/windows-ndk-cpp-library-2026-12-07.json)); real apps' libraries (banks, WhatsApp) are not tested yet.
- **Research on the original bionic** as a base for apps' native code.
- **Resource measurement**: each run records the app process's peak memory, CPU time and run time. These are measurements only, with no thresholds yet.

## What does not work yet

- WebView and media (the rest of A7).
- A5: GPU. Drawing is CPU only for now.
- A6: performance. There is no JIT and no AOT, only ART's interpreter.
- Google services, an app store, a signed installer and distribution. A release happens only with the owner's approval.
- ARM-only apps. There is no ARM-to-x64 translator yet.
- Windows ARM64 support comes after x64.
- The Framework binary's full correspondence to a source build has not been shown. A rebuild from source is required before distribution ([details](art/framework/README.md)).
- A CJK font (not needed for now).

## Owner decisions (6 December 2026)

Details in [CODEX-HANDOFF.md](docs/CODEX-HANDOFF.md):
- **Priority:** banking apps, then WhatsApp, Waze, Chrome, then other apps. Games last.
- **Languages:** Hebrew, English and French.
- **Distribution:** public distribution, without paid Windows code signing.
- **Google services:** the original Google services, not microG. The user installs them. They will not be bundled without a license from Google.
- **Store:** an AndroDos store that gets its apps from APKMirror. A Google Play-like experience, with AndroDos's own name and marks.
- **Play Integrity:** device attestation is not forged or bypassed.

## How CI proves each step

- The full gate runs in the [`art-dex-windows.yml`](.github/workflows/art-dex-windows.yml) workflow ("Original ART DEX on Windows x64"). It builds the engine and ART on Linux, then runs them on `windows-2022` and `windows-2025`. It is dispatched manually with the probe inputs (`framework_probe`, `resource_probe`, `app_probe` and others).
- [`scripts/framework-windows-tests.py`](scripts/framework-windows-tests.py) runs the signed test app through the `ANDRODOS_ACTIVITY_HOST` stages and the `run-app` product mode, and checks the results from outside.
- [`scripts/app-windows-run.py`](scripts/app-windows-run.py) downloads real APKs pinned by SHA-256 in [`art/framework/app-probes.lock.json`](art/framework/app-probes.lock.json). It drives them from outside, as a user does: it clicks, types, captures the window and closes it.
- The launching process verifies the AppContainer SID. Negative checks make sure access to host files and to other apps is denied.
- Every qualified step is recorded in [`docs/validation`](docs/validation) with its run number, commit and per-host results. Dispatching a run is not proof. Only a completed and inspected run counts.
- Other workflows: [`native-engine.yml`](.github/workflows/native-engine.yml) (engine tests and AppContainer isolation), [`native-apk.yml`](.github/workflows/native-apk.yml) (NativeActivity), [`art-vm.yml`](.github/workflows/art-vm.yml) (ART as a Linux reference). [`windows.yml`](.github/workflows/windows.yml) and [`release-alpha.yml`](.github/workflows/release-alpha.yml) belong to the old alpha and run only when dispatched manually.

## Repository layout

| Path | Contents |
| --- | --- |
| [`engine`](engine) | The C++20 engine: ELF loader, AppContainer, Job, TLS, and the `run-app` product mode |
| [`art/windows`](art/windows) | The ART port to Windows: VM, libcore, files, sockets, Framework JNI and Win32 windows |
| [`art/framework`](art/framework) | The Framework on Windows: local system services, JNI patches, lock files and design documents (A1, A2) |
| [`art/vm`](art/vm), [`art/link`](art/link) | ART as a Linux reference and linking of the base libraries |
| [`scripts`](scripts) | Build, tests and Windows runs |
| [`samples`](samples) | Signed test apps (Java, NDK, NativeActivity) |
| [`docs`](docs) | Documentation, decisions and evidence ([`docs/validation`](docs/validation)) |
| [`src`](src), [`tests`](tests), [`packaging`](packaging) | The C# app manager (WPF and CLI) and its tests. The manager runs apps with the independent engine through `run-app` (see "Building and running"). ([0.1 alpha documentation](docs/LEGACY-ALPHA.md)) |

## Building and running

There is no installer or user release yet. The following commands exist in the repository:

Build the engine on Windows (CMake and the Visual Studio C++ tools for x64 are required):

```powershell
cmake -S engine -B build-engine -A x64
cmake --build build-engine --config Release --parallel 2
```

`AndroDos.Engine.exe` with no arguments prints its commands. The product mode runs an APK in a persistent AppContainer profile:

```text
AndroDos.Engine.exe run-app RUNTIME APK FRAMEWORK.jar FRAMEWORK_SHA256 DATA_ROOT APP_ID [--internet]
```

`RUNTIME` and `FRAMEWORK.jar` are outputs of the ART and Framework cross-build on Linux. The `art-dex-windows.yml` workflow builds them. Build instructions are in [`art/windows/vm/README.md`](art/windows/vm/README.md), [`art/windows/java/README.md`](art/windows/java/README.md) and [`art/framework/README.md`](art/framework/README.md). `--internet` gives the app network access (`internetClient`).

The app manager (`src/`) runs apps with the same command. In Settings ("Engines") you choose an engine bundle folder that holds `AndroDos.Engine.exe`, the `runtime` folder, `framework.jar` and `framework.jar.sha256` (the Framework's SHA-256, 64 hex digits). From the CLI: `AndroDos.Cli configure-engine FOLDER`. The manager passes the stored APK after checking its SHA-256; `DATA_ROOT` is the `data` folder of the manager's profile and `APP_ID` is the app's library ID. `--internet` is given only when the manifest requests `android.permission.INTERNET`. The engine's output (stdout and stderr) is kept in the manager's logs and included in problem reports. Packaging the bundle with the installer is part of M6; until then the manager reports that the engine is not configured.

## More documentation

- [CODEX-HANDOFF.md](docs/CODEX-HANDOFF.md): the progress and decisions log.
- [RELEASE-X64.md](docs/RELEASE-X64.md): release gates and the A1 to A8 plan.
- [ARCHITECTURE.md](docs/ARCHITECTURE.md), [ENGINE-DESIGN.md](docs/ENGINE-DESIGN.md): architecture and design. Parts of them describe early stages.
- [APP-COMPATIBILITY.md](docs/APP-COMPATIBILITY.md): the compatibility matrix and the ARM and Google questions.
- [LEGACY-ALPHA.md](docs/LEGACY-ALPHA.md) (Hebrew): the 0.1 alpha with external engines. It was removed from active development on 2 December 2026.
