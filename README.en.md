# AndroDos

[גרסה בעברית](README.md) | [Version française](README.fr.md)

AndroDos runs Android apps (APK files) directly on Windows 11 x64. Each app gets its own Windows window and runs isolated by Windows (AppContainer), with no virtual machine and no emulator.

> State as of 21 December 2026. A test (beta) version is on [Releases](https://github.com/4pdara/androdos/releases); it is not meant for wide distribution yet. Full progress log: [CODEX-HANDOFF.md](docs/CODEX-HANDOFF.md). Release gates: [RELEASE-X64.md](docs/RELEASE-X64.md). Evidence: [docs/validation](docs/validation).

## Download and install

1. Download `AndroDos-Setup-…-x64.exe` from [Releases](https://github.com/4pdara/androdos/releases). It installs both the manager and the engine, for the current user, without administrator rights.
2. Windows shows a SmartScreen warning because there is no commercial code-signing certificate yet: choose "More info", then "Run anyway".
3. Open AndroDos from the Start menu, drag an APK or a bundle (.apkm, .apks, .xapk) onto the window and choose "Open".

Uninstalling AndroDos (Windows Settings, Apps) removes the engine as well and keeps the apps' data.

## What works

Each item is tested automatically on Windows Server 2022 and 2025 in GitHub Actions:

- **Drawing and input:** a Win32 window, mouse, keyboard, Hebrew through the Windows input method, wheel, resizing and closing.
- **Data:** files, SharedPreferences and SQLite survive restarts of the app and a restart of Windows (tested on a real PC).
- **Network:** DNS, TCP and HTTPS (Conscrypt), only for apps that ask for the network permission. WebView (through Windows' WebView2) and audio playback; MediaPlayer works but is not yet fully stable on the CI runners.
- **Native libraries:** apps' `.so` files (x86_64), including C++, OpenGL ES and Android's original libc.
- **GPU:** drawing on the GPU through ANGLE and Direct3D 11, with automatic fallback to CPU drawing.
- **Performance:** ART's JIT and a compiled boot image.
- **Windows integration:** each app has its own name and icon in its window and on the taskbar, size and sharpness follow the Windows display scale, and the language and text direction (Hebrew right to left) follow Windows.
- **Installing:** a single APK or a bundle (.apks, .apkm from APKMirror, .xapk from APKPure); every part is checked (signature, same signer, same version).
- **Compatibility:** 48 of 50 test apps from F-Droid pass every check on both hosts ([list](docs/APP-COMPATIBILITY.md)).
- **In the manager:** light, dark and system themes; problem reports; and a per-app mark ("works well", "works partly", "doesn't work") with a "works" report to the developers. Both reports show exactly what is sent before sending.

- **New in beta 20:** Settings say correctly what there is of Google: signing in and notifications come with microG.
- **Since beta 19:** an app that has a fault of its own while you close it is no longer shown as crashed.
- **Since beta 18:** apps for 32-bit ARM: all 17 test apps open and draw their screen, Qt apps among them.
- **Since beta 17:** smoother videos on slow PCs, and problem reports that also show why a connection failed.
- **Since beta 16:** ads in apps can be blocked, sites can be blocked by kind and by lists of your own, browsers and other apps can be blocked, and the choices can be locked behind the approval of the PC's administrator.
- **Since beta 15:** a Google account through microG (off until you turn it on), notifications of apps that are closed, a dot for a notification that waits, sign-ins that return from your browser, Windows Hello in apps, and less memory for each app.
- **Since beta 14:** a window that tells of a new version; notices of updates to your apps, and "Update all"; an app that got stuck can be closed.
- **Since beta 13:** Android's alarm, ringtone and notification sounds; calendars kept on the PC; typing in calculators and code screens that only have buttons; IzzyOnDroid's apps in the store; clearing an app's cache or data.
- **Since beta 12:** apps can connect to Bluetooth devices, classic and Low Energy, after you allow it; an app can go on running in the background after its window is closed, with an icon beside the clock; the sound goes on in the next device when headphones are disconnected.
- **From beta 11:** the manager, its Setup and the questions it asks are in Hebrew, English and French; the language is that of Windows until you choose another in Settings.
- **Also from beta 11:** apps get the computer's time zone; a web page stays when another screen of the app covers it; more apps start, because the engine finds native code the way Android does; removing an app always removes its data.
- **Since beta 10:** the privacy policy and accessibility statement are up to date, and the source code of the open source components comes with every release.
- **Since beta 9:** apps whose native libraries are built for 64-bit ARM only run through translation ([details](docs/ARM-TRANSLATION.md)); apps open faster, from one runtime copy for all of them.
- **Since beta 8:** apps record video with sound from the PC's camera; text to speech with Windows' own voices, such as navigation; the whole manager works by keyboard and screen reader.
- **Since beta 7:** the PC's microphone, camera and location for apps, after AndroDos asks and you agree (change it in the app's details); apps' notifications as Windows notifications; copy and paste both ways; old apps signed only with the old (v1) scheme, PDF documents and fully native apps.
- **Since beta 6:** apps save files through Windows' own Save dialog; links from apps open in the Windows browser after you agree; copying the PC's files into an app; apps open in a phone-sized window; emoji, symbols and Arabic.
- **Since beta 5:** a store of free apps from F-Droid ([details](docs/STORE.md)); updates of AndroDos from inside the manager, only with your consent and only from a signed file; opening the PC's files through Windows' own Open dialog; a window size per app (phone, tablet, regular, full screen or automatic); and opt-in microG, off by default ([details](art/framework/MICROG-HOST.md)).

## Not yet

- **Google services** (Play, Google sign-in, push) are not included; apps that depend on them, most banking apps among them, do not work or work only partly. Google's device attestation (Play Integrity) is not forged or bypassed.
- **Apps built for 32-bit ARM only** run experimentally since beta 17: since beta 18 all 17 free apps tried on Windows open and draw their screen. They are slower than others, and other apps may still stop. Of 11 apps for 64-bit ARM, eight passed on both servers; Flauth and Helio do not work, and MuPDF is unsteady with GPU drawing.
- **Google's own push** to a closed app was not tried with a real Google account; notifications that arrive while an app is closed were tried with a test app of ours.
- **No commercial Windows code signing** yet.
- **Windows ARM64** comes after x64.

## Privacy, terms and accessibility

- [Privacy policy](docs/legal/PRIVACY-POLICY.en.md), [licence agreement](docs/legal/EULA.en.md) and [accessibility statement](docs/legal/ACCESSIBILITY-STATEMENT.en.md), also shown in the manager. These are translations: the binding texts are the Hebrew ones ([1](docs/legal/PRIVACY-POLICY.he.md), [2](docs/legal/EULA.he.md), [3](docs/legal/ACCESSIBILITY-STATEMENT.he.md)), approved by a lawyer (per the owner).
- No telemetry. Problem reports and "works" reports are sent only on a click; the compatibility list and the check for a new version run once a day and can be turned off in Settings.
- Pre-launch checklist: [LAUNCH-CHECKLIST.md](docs/legal/LAUNCH-CHECKLIST.md).

## How it works

- **Android's original ART** (reference: Android 16, `android-16.0.0_r1`) is built from source as Windows code and runs the app's Java/Kotlin code.
- **Android 16's original framework** (ActivityThread, ViewRootImpl, Resources, HWUI, Minikin, SQLite) runs in the app's process.
- **System services** that Android provides from system_server are local Java services ([`art/framework/host/java`](art/framework/host/java)).
- **Each app is a separate Windows process in an AppContainer** with its own persistent profile and data folder; access to the user's files and to other apps is refused, and every run checks it.
- **NDK libraries** load through AndroDos's ELF loader ([`art/windows/NDK-HOST.md`](art/windows/NDK-HOST.md)).
- **The manager** (C#, WPF) installs, verifies and runs apps through the engine's product mode, `run-app`.

## How CI proves each step

- The full gate, [`art-dex-windows.yml`](.github/workflows/art-dex-windows.yml), builds ART, the framework and the engine and runs them on `windows-2022` and `windows-2025`; tests drive apps from outside like a user (click, type including Hebrew, capture the window, close it).
- The app matrix ([`app-matrix-windows.yml`](.github/workflows/app-matrix-windows.yml)) runs 50 F-Droid apps pinned by SHA-256 and signer, on CPU and GPU.
- [`installer-windows.yml`](.github/workflows/installer-windows.yml) builds and signs the engine installer and tests clean install, upgrade, rollback and uninstall.
- [`windows.yml`](.github/workflows/windows.yml) builds the manager and the single Setup and tests, on a clean runner, install, engine discovery, an app and a bundle run through the manager, and uninstall.
- [`release-alpha.yml`](.github/workflows/release-alpha.yml) publishes a test version only from files that passed all of the above and match pinned SHA-256 digests.
- Every step that passed is recorded in [`docs/validation`](docs/validation) with its run id, commit and per-host result.

## Repository layout

| Path | Contents |
| --- | --- |
| [`engine`](engine) | The C++20 engine: ELF loader, AppContainer, Job, TLS and the `run-app` product mode |
| [`art/windows`](art/windows) | ART's Windows port: VM, libcore, files, sockets, framework JNI and Win32 windows |
| [`art/framework`](art/framework) | The framework on Windows: local system services, lock files and design notes |
| [`src`](src), [`tests`](tests), [`packaging`](packaging) | The manager (WPF and CLI), its tests and the installer scripts |
| [`services/report-relay`](services/report-relay) | The report relay (Cloudflare Worker): problem reports, "works" reports and the compatibility list |
| [`scripts`](scripts) | Build, test and Windows run scripts |
| [`samples`](samples) | Signed test apps |
| [`docs`](docs) | Documentation, decisions, legal documents, design ([`docs/ui`](docs/ui)) and evidence |

## More documentation

- [CODEX-HANDOFF.md](docs/CODEX-HANDOFF.md): progress log and decisions.
- [RELEASE-X64.md](docs/RELEASE-X64.md): release gates (M0 to M7).
- [INSTALLER.md](docs/INSTALLER.md), [BUNDLES.md](docs/BUNDLES.md): the installer and bundle installs.
- [APP-COMPATIBILITY.md](docs/APP-COMPATIBILITY.md): the compatibility matrix.
- [GOOGLE-SERVICES.md](docs/GOOGLE-SERVICES.md): Google services.
- [ARCHITECTURE.md](docs/ARCHITECTURE.md), [ENGINE-DESIGN.md](docs/ENGINE-DESIGN.md): architecture and design; parts describe early stages.

© 2026 AndroDos. All rights reserved. Open-source components are under their own licences.
