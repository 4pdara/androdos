# First independent-engine release: Windows x64

Decision: 2 December 2026. Windows 11 x64 on Intel/AMD is the first release
target. Windows ARM64 packaging, hardware qualification and compatibility are
a subsequent phase, after the x64 acceptance gates pass. Existing ARM64
source support and automated regression jobs can remain, but do not establish
release readiness or add ARM64 to the first release promise.

The requested target date is 9 December 2026. It is an aggressive goal, not an
assertion that the missing runtime and external Google approvals can be
completed in that time. An unmet mandatory gate means no public release.

**5 December review:** the 9 December date is not reachable for ordinary apps on
the current path. See [STRATEGY-REVIEW-2026-12-05.md](STRATEGY-REVIEW-2026-12-05.md)
for the analysis. The owner decided to run two tracks: an Android container on
WSL2 as the product track (moved to its own repository, [4pdara/androdos-ver.wsl2](https://github.com/4pdara/androdos-ver.wsl2), plan in docs/PLAN.md) and this
Windows-native path as the research track.

## Milestones and observable acceptance

| Gate | Target | Acceptance | Current state |
| --- | --- | --- | --- |
| M0: release scope | 2 December | Named apps and versions, exact Google scenarios, physical x64 reference hardware, distribution rights | x64-first decision agreed. Owner answers (6 December): target apps WhatsApp, Israeli banking apps (Hapoalim, Mizrahi, Pagi, Discount and others), games light and heavy, Waze navigation, Chrome; a matrix of 20-30 apps of all kinds. ARM, x86 and x64 apps all wanted. Public distribution (no paid Windows code signing required). Languages: Hebrew, English, French (CJK not needed now). Google services wanted in full. An own app store alongside Google's. Reference machine: the owner's PC from 7 December. Open constraints recorded in CODEX-HANDOFF (Play Integrity, Google licensing, store sources) |
| M1: Windows ART | 3-4 December | Real ART creates a VM inside the engine's AppContainer and executes Java from the trusted APK; JNI, Java exception, thread and GC tests pass | Trusted signed-APK gate passed on Windows 2022/2025 x64 on 3 December; [evidence](ART-JAVA-WINDOWS-VALIDATION.md). General app-thread/stability qualification remains separate |
| M2: ordinary APK | 4-5 December, after M1 | A Java/Kotlin Activity draws, handles input, and retains its data after closing and restarting through the independent engine | Passed with Markor (run 47676078972; re-qualified in run 47697993980 after the window focus and touch mode fixes); a real Windows reboot remains. A1 done: the original Activity lifecycle (onCreate..onDestroy) runs on Windows 2022/2025 through host services (run 47616003163). A2 done for the signed fixture (run 47641126560, ui_verified): drawing in a Win32 window, click, Hebrew text through the input method, keys, resize, hover, wheel and close. A3: app state (SharedPreferences, files) survives closing and restarting over the same AppContainer profile and data (run 47635935983); the product run mode `run-app` keeps it across three separate runs in a persistent per-app profile, including after the profile registration is deleted as after a Windows restart (run 47642767683), and the original SQLite keeps its rows across those runs (run 47646381429). Markor 2026.10.0 (published F-Droid build) passes M2 on Windows 2022/2025 (run 47676078972): driven from outside, it saves a note with Hebrew text and reopens it in a second run and after the profile registration is deleted (the restart simulation); the file holds exactly the typed text. A real Windows reboot remains to be shown on a machine |
| M3: required services | 5-6 December | Storage, permissions, network/HTTPS, Hebrew input, WebView/media and lifecycle pass the chosen applications' actual workflows | Not accepted. In place with Windows evidence: storage and SAF documents (47734697229), HTTPS (47689106264), Hebrew input, alarms/pending intents/broadcasts (47739414800), AndroidKeyStore with software keys (47764672084); real apps Markor and KeePassDroid required (47758031360). Services (47780165071) and Compose rendering (47801311096) added. AudioTrack playback (47890267940) added. Missing: WebView, decoded media, Google services |
| M4: Google | Investigate immediately; integration target 7 December | Agreed account sign-in/out, persistence, push, Maps and Play install/update scenarios pass as applicable; an eligible distribution/licensing path is documented | Missing; platform compatibility and external approval unresolved |
| M5: compatibility and stability | 6-8 December | Every named application completes its workflows on reference x64 hardware, including restart/recovery and diagnostics | Owner's priorities and a 20-30 app matrix set (6 December; see CODEX-HANDOFF); the closed list is not yet recorded |
| M6: release candidate | 8 December | Clean-machine installer, signing, upgrade/rollback, uninstall/data choice and full isolation verification pass | Independent-engine release candidate does not exist |
| M7: distribution | 9 December | All required gates above pass with exact artifact hashes and recorded evidence | Blocked by M0-M6 |

If M1 has no real Windows Java execution by 4 December, revise the forecast
immediately. Additional platform-service probes do not satisfy M1.

Proposed stability thresholds to freeze with the app/hardware matrix: twenty
consecutive launches without a crash, two hours of each app's primary workflows,
input-to-visible-response within 100 ms under a defined workload, and no loss of
saved data after app closure, Windows restart or upgrade. These are targets;
they have not been measured or met.

## Google and guest CPU architecture

Google services remain a requirement, not a completed feature. Google Mobile
Services is separate from AOSP and requires a Google license and compatibility
requirements. Do not bundle Google's binaries on an assumed entitlement. A
replacement implementation would require a separate product decision and must
not be described as official Google support. Play Integrity acceptance is an
additional application-dependent condition, not implied by sign-in working.

Sources: [Google GMS](https://www.android.com/gms/),
[Android compatibility](https://source.android.com/docs/compatibility/overview),
[Play Integrity verdicts](https://developer.android.com/google/play/integrity/verdicts).

The x64 host milestone also requires defining the Android APK's native ISA.
An x64 engine build does not execute an ARM-only Android native library.
ARM-to-x64 translation, if required by the chosen apps, remains explicit work;
deferring Windows ARM64 support does not remove that requirement.

## Next implementation boundary

The trusted signed-APK Windows ART gate is complete; see
[the Windows execution evidence](ART-JAVA-WINDOWS-VALIDATION.md). Signed Java Bitmap/Canvas raster now also passes; see
[JAVA-CANVAS-WINDOWS-VALIDATION.md](JAVA-CANVAS-WINDOWS-VALIDATION.md).
(Updated 7 December.) The ordinary Java/Kotlin Activity boundary is passed (M2 with
Markor). The next boundaries, by the owner's priority (banks, WhatsApp, Waze,
Chrome; games last): real apps' native libraries (A4 beyond the fixtures),
AndroidKeyStore and the original Google services, WebView and media (A7),
performance (A6) and GPU (A5).
General app compatibility, Google services, physical x64 reference hardware,
installer/signing and stability are still mandatory before distribution.

## Architecture work required by the Windows-native path

Added 5 December 2026 after the strategy review. These items had no plan before.
Each needs a design document and a first Windows acceptance before M2 can pass.

| Area | Required work | First acceptance |
| --- | --- | --- |
| A1: Activity host | Drive original `ActivityThread`/`Instrumentation` lifecycle for one APK in-process: an in-process stand-in for the ActivityManager/WindowManager/PackageManager calls the app process makes, built on the original Framework classes. Binder transactions stay in-process; no cross-process Binder yet. | Signed APK reaches `onCreate`/`onStart`/`onResume`/`onPause`/`onDestroy` in AppContainer |
| A2: Window and input | Present a Framework `Surface`/`ViewRootImpl` frame in a Windows window; translate Win32 mouse/keyboard/IME (including Hebrew) into `MotionEvent`/`KeyEvent`. | A `TextView`/`Button` layout draws in a Windows window and a click/typed Hebrew text reaches the app |
| A3: Persistence and package identity | Per-app data directory under the AppContainer, `Context.getFilesDir`/`SharedPreferences`/SQLite, package UID mapping. | Data survives app close and Windows restart. Qualified for the signed fixture (runs 47642767683, 47646381429): files, SharedPreferences and SQLite over three product runs, the third after the profile registration was deleted (hosted runners cannot reboot). Real Windows restart shown on the owner's PC (Windows 11 26H2, 7 December 2026: docs/validation/owner-pc-real-restart-2026-12-07.json). Host environment and goal item 7 (merged at a0216a3; evidence checked from both hosts, 9 December 2026; docs/validation/windows-host-environment-2026-12-09.json): the app sees an Android 16 app process's environment from Java and native code (init.environ.rc, PATH, BOOTCLASSPATH, TMPDIR), user.dir and getcwd `/`, user.name u0_a0, uname localhost, and no Windows account, computer or host path; every guest name, 8.3 short names and `..` included, stays in the guest file system, and canonical paths, ART's CanonicalPath and readlink of /proc/self/fd give guest names (failed first on the old engine, run 48275594864; compiler 48314220335 and libc probe 48314224591 green, full gate 48325115896 at 33e613d green, Markor, KeePassDroid and MetroVault included, 2022/2025) |
| A4: NDK syscall layer | Decide and design how app `.so` files reach the OS: bionic built against an AndroDos syscall table (futex, mmap, epoll, signals, `/proc` subset), not raw Linux syscalls. | An NDK library using pthreads, mmap and files runs from a Java APK through `System.loadLibrary`. First acceptance passed (run 47710512928): the fixture's NDK library through the ELF loader and a System V bionic subset (art/windows/NDK-HOST.md); C++ over libc++_shared (run 47715847819); the original bionic libm.so built from source and bit-identical to Google's in round-to-nearest (run 47725813820). The original libz.so, identical to Google's over 14,874 cases (runs 47763941940, 47772550843). Real app with native code in the required gate: KeePassDroid (libfinal-key, libargon2; run 47758031360). More real apps' libraries next (MetroVault, Silence, Navit from the audit). Original libc.so proof of concept (merged; evidence checked from both hosts): bionic libc.so/libdl.so built from pinned AOSP source (art/framework/bionic-libc-inputs.lock.json), interface identical to Google's (1,471 exports with versions, imports, DT_NEEDED); every `%fs` site rewritten to TEB slots at load time (libc.so: 119 `%fs:0`, 865 canary, 29 TLS; 0 unrewritten, 0 safety-net restores) and its 230 syscalls routed to a C++ layer over the guest mounts (of the 237 numbers libc uses, 87 implemented, 13 refused with -EPERM and logged, 137 -ENOSYS and logged); the fixture's libc suite over the original libc.so equals Google's linker64+libc.so result in every product run on 2022 and 2025 (run 48113886704; probe 48113877984; docs/validation/windows-original-libc-2026-12-08.json). Real apps stay on the subset; KeePassDroid passes over the original in the experiment (run 48113934943). Native gaps (merged at 48ae0cb, fast forward; evidence checked from both hosts; 9 December 2026; final runs at 70ff2e5: 48257646586 all nine probes, 48257650350 probe, 48257654365 compiler, 2022/2025; docs/validation/windows-native-gaps-2026-12-09.json): sockets over Winsock (TCP/UDP, IPv4/IPv6) and AF_UNIX in process, getaddrinfo through an in-process netd DNS proxy under the AppContainer's network rule, poll/select/epoll/eventfd/pipes, POSIX and OFD record locks over LockFileEx, delivery of SIGSEGV/SIGBUS/SIGFPE/SIGILL to app handlers with a ucontext (and raise/kill to self), ELF TLS in app libraries; the fixture's native-gaps suite (with SQLite in WAL mode) and TLS library equal Google's linker64+libc.so result in every product run; of the 237 numbers libc uses, 125 handled. The original libc.so is now the default for apps with native code (KeePassDroid passes over it on both hosts), `ANDRODOS_BIONIC_LIBC=subset` the fallback. Remain: signals to other threads, timerfd/POSIX timers, netlink, SCM_RIGHTS, properties/tzdata, namespaces, ASan |
| A5: GPU | GLES through ANGLE/D3D11 for HWUI and apps (CPU raster remains the fallback). | HWUI GPU pipeline draws a frame on Windows. Milestone 1 (run 47841096888, 2022 and 2025): ANGLE built from pinned Chromium source; EGL/D3D11 and Skia Ganesh GL inside the AppContainer match the CPU raster; with ANDRODOS_GPU the window is presented through an EGL surface (WARP), full window gate passes, pixels equal the frame. Milestone 2 (run 47999920685, 2022 and 2025): with ANDRODOS_GPU the window's frames are drawn by HWUI's own ThreadedRenderer, RenderThread and SkiaOpenGLPipeline over ANGLE D3D11 (WARP) in the AppContainer (hwui=11 frames, software=0); full window gate (click, Hebrew, keys, resize, hover/wheel, close) and a GPU persistence run pass; vs. the CPU frame: outside the app-reported shadow/scrollbar/EditText regions 99.989 % identical, 0 pixels over 8 levels. Milestone 3 (run 48026068741, 2022 and 2025): the renderer is selected automatically in each app process (first hardware D3D11 adapter, FL 11_0+, not software or deny-listed, used only after the GPU self-check on it; one ANDRODOS_GPU_SELECT line); any failure, and a device lost while running, falls back to CPU drawing with the app continuing; on the GPU-less runners default runs select CPU and draw in software; Markor, KeePassDroid and MetroVault pass every check with every frame drawn by HWUI on WARP. WARP costs 3.2-4.5x the CPU time of CPU drawing, so it is never chosen automatically. Owner PC (Intel Iris Xe, 2026-12-08, run 48133433324 bundle): no hardware display opened, because the hardware device type was written 0x322A (ANGLE: 0x320A, rejected with EGL_BAD_ATTRIBUTE); fixed, with per-step display errors, ANGLE debug messages, a default-hardware fallback, the LUID request exercised in CI on the Basic Render Driver, and gpu-diagnose; the owner scripts now find their window and run in CI from the bundle; apps see only guest paths (run 48216612179, 2022 and 2025; docs/validation/windows-owner-gpu-fixes-2026-12-08.json). Stability (merged at 21716fa, 2026-12-09, evidence checked from both hosts, docs/validation/windows-gpu-processor-pool-2026-12-09.json): the intermittent GPU-path crash (0xC0000374 and other signatures in Skia's flush on HWUI's RenderThread or the window presenter) was Skia's process-wide GrProcessor pool left unlocked by SK_BUILD_FOR_ANDROID_FRAMEWORK (one GrContext on a device) while HWUI and the presenter draw with two; windows-skia-gpu.patch keeps its lock. A required concurrency check (ANDRODOS_GPU_TEST=concurrent-contexts: the pool from four threads, three GrContexts at once) crashed every time before the fix and passes after it; the gate also repeats the fixture's GPU window gate and Markor's GPU pass (about 4 minutes per host). Full gates 48357484623 and 48384896282 and compilers 48340161001 and 48384901920 green on 2022 and 2025; stress run 48357517603: 20 of 20 GPU runs per app (Markor, KeePassDroid, MetroVault, fixture) on each host, no fault (before the fix: 3 faults in 80 runs at 10 per app). Remain: a hardware adapter run (owner PC, Intel Iris Xe: scripts/owner/owner-gpu-auto.ps1, also to confirm this fix there), WebView/TextureView (shared D3D11 textures), zero-copy presentation; minidumps of app processes (their job ends them before WER runs). Real hardware: on the owner PC (Intel Iris Xe) the engine selects the hardware GPU inside the AppContainer after the self-check, the fixture and Markor pass in GPU and CPU modes (docs/validation/owner-pc-gpu-hardware-2026-12-09.json); GPU frame time there is still higher than CPU raster (A6 follow-up). |
| A6: Performance | ART JIT or AOT (dex2oat) on Windows x64 instead of the switch interpreter only. | Measured startup/frame time for the app matrix. Measurement started (4c85a26): peak memory, CPU and run time per app process, time to the window. Plan with measured thread-register choice and milestones: art/windows/A6-PERFORMANCE.md. M0 (Thread* in TEB slot 63, `%gs:0x1678`) passed on 2022 and 2025, run 47723357956. M2: dex2oat.exe for Windows compiles okhttp/Conscrypt/fixture with the slot convention (runs 47739821500, 47742275137). M1+M-a: a Windows-compiled odex runs in the AppContainer with implicit NPE/SOE (runs 47780253557, 47780250350). M-b: the boot class path runs compiled from a boot image dex2oat.exe builds on each Windows host, staged hash-verified (runs 47828288845, 47836044781 with full page heap, 47828293369): fixture CPU 2515→656 ms (2022), 2374→812 ms (2025); time to window 3.6→2.3 s / 3.6→3.1 s. M-c: ART's own JIT compiles the apps' hot methods in the AppContainer over a W^X dual-view code cache; every JIT body passes the TEB-slot code gate on the host; app methods run as JIT code in every fixture, Markor, KeePassDroid and MetroVault run (runs 47895503949, 47913138359, page heap 47918491002): MetroVault CPU 10.3→6.3 s (2022), 13.3→4.1 s (2025), time to window about the same. Next: profile saver and profile-guided dex2oat, unwind tables for compiled frames. GPU frame time (merged at 9909d00; evidence checked from both hosts, 2026-12-10, docs/validation/windows-gpu-frame-stages-2026-12-10.json; full gate 48427896784 and compiler 48431614329 green on 2022 and 2025): the same frame stages measured for GPU and CPU drawing (ANDRODOS_FRAME_STAGES); HWUI frames reach the window as shared D3D11 textures (no GPU-to-CPU readback, no presenter GPU wait, swap interval 0), on WARP fixture frame total p50 37→14 ms (2025), Markor 33-53→10-23 ms, MetroVault 278→60 ms; Markor and KeePassDroid GPU-pass CPU time 3-23 % lower (MetroVault unchanged or higher: it now presents every frame); ANGLE's program cache in the app's own cache directory: Markor's shader wait 316-335→10-11 ms on later launches. Hardware numbers: the owner's rerun on the Iris Xe. |
| A7: Network, WebView, media | Sockets/DNS/TLS through Windows, then WebView and codecs. | HTTPS request from Java; later Nextcloud/NewPipe flows. First part qualified (run 47689106264): DNS, TCP and HTTPS (Conscrypt, Android CA certificates) from Java inside the AppContainer on 2022/2025, refused without the internetClient capability. Media first part (run 47890267940, 2022/2025): android.media.AudioTrack (stream and static) through the original Java and JNI to a host audio server; the samples the app wrote reach the renderer unchanged (SHA-256 checked by the test), focus and volume through the host audio service; WASAPI reachable from the AppContainer without capabilities (runners have no audio endpoint, so the capture sink is used; audible output still to be shown on the owner PC). WebView milestone 0 (runs 48039918719, 48041285406, 2022/2025): Microsoft's WebView2 runtime (part of Windows, not shipped) starts, renders a page with Hebrew text, runs scripts, keeps cookies and storage per app, from a process inside the app's AppContainer with no added capability; network only with internetClient; it needs a job that allows child processes. Design and options in art/framework/WEBVIEW-HOST.md; the owner chose the WebView2 provider. WebView milestones 1 and 2 (merged at d3e3375; runs 48161436257 all nine probes and 48161441228 compiler at d3e3375, also 48151475757 and 48151482846, 2022/2025; docs/validation/windows-webview-provider-2026-12-08.json): an app's new WebView reaches the provider com.androdos.webview through the original WebViewFactory (FEATURE_WEBVIEW, webviewupdate, createApplicationContext, WebViewLibraryLoader) and shows a Hebrew asset page through WebView2 in the app's window: JS bridge both ways, click and Hebrew typing reported by the page, WebViewClient/WebChromeClient basics, shouldInterceptRequest for assets and content://, cookies and localStorage kept across runs, network only with internetClient; the job widens to 16 processes only for an app that uses WebView and only for the Microsoft-signed runtime (anything else is killed); no runtime or one older than 156 gives a clean unavailable line; CI updates 2022's 131 runtime. Media milestone 2 (merged at 38497ba; runs 48169660704 and 48169666325 at 38497ba, earlier 48133057996 and 48151401709; 2022/2025): compressed audio through the original MediaExtractor/MediaCodec/MediaCodecList Java and JNI over the original AOSP extractors (mp4, ogg, mp3, wav, flac, aac) and Codec2 software decoders (aac, mp3, opus, vorbis, flac, raw) in process, built from pinned source; PCM bit-exact with the same decoders built on Linux for every test sound, in the app and in a standalone Windows tool; SoundPool over libmediandk plays a sound whose samples reach the audio server exactly (docs/validation/windows-media-codec-2026-12-08.json; FDK-AAC licensing is an owner decision before release, art/framework/MEDIA-HOST.md). Media milestone 3 (merged at 22e900a; evidence checked from both hosts; branch ccr-c55602af-jrd5ji-media3 at c0328ba with main e5a4635; run 49142769600 all nine probes and compiler 49142771670, 2022/2025; docs/validation/windows-media-video-2026-12-13.json): video through the original MediaExtractor/MediaCodec/MediaCodecList Java and JNI over Codec2 software decoders built from pinned source (AVC/libavc, VP8 and VP9/libvpx, AV1/libgav1), byte-buffer output and output to a Surface (SurfaceView layers composed by the host compositor), the WebM extractor, and MediaMuxer (MP4, WebM, Ogg writers) with its JNI; in every product run on both hosts the app's decodes of four clips made in CI by pinned FFmpeg from synthesized frames are bit-exact with the same decoders on Linux and with FFmpeg's own decode, and its MP4/WebM remuxes are the Linux writers' (H.264 patents are an owner decision before release). MediaPlayer through the original client and NuPlayer in process runs as a reported experiment, not a gate: it plays, seeks and completes with the reference sound and the clip in the window, but drops 5-6 early pictures (late MediaClock anchor from the host AudioTrack's start-up timestamps). MediaPlayer as a gate, encoders and HEVC open |
| A8: ARM-only apps, Google services | Separate decisions; unchanged from the sections above. | — |

Order: finish SystemFonts, then A1 → A2 → A3 (this is M2 with Markor), then A7,
A4, A5, A6. Every step still needs actual Windows evidence.

State on 5 December (evening): SystemFonts passed (run 47562073049). A1 steps 1-2
(local Binder natives and an in-process `servicemanager` serving `activity`)
passed on Windows 2022/2025 in run 47572906171, and A1 as a whole (the
original Activity lifecycle through host services) passed in run 47616003163.
See `art/framework/ACTIVITY-HOST.md`; A2 design: `art/framework/WINDOW-HOST.md`.

State on 6 December: A2's first part passed the required gate on Windows
2022/2025 in run 47628893294 at c61f1a6: Parcel, BLASTBufferQueue/Surface
software drawing, a Win32 window, MotionEvent and input dispatch, and a click
that runs the original OnClickListener and redraws. Run 47635935983 at
42acee3 added Hebrew text through the input method and app state restored on a
second run (writable files in the app's data directory only, by the
AppContainer ACL).
The manager verifies APK signatures itself and can export a redacted problem
report per app. The external-engine adapter was removed from the manager on
the owner's request (7 December 2026); the manager launches the independent
engine through `run-app` (engine bundle folder chosen in Settings or with
`configure-engine`).

State on 6 December (night): A7's first part passed on Windows 2022/2025 in run
47689106264 at 9b6a68f: sockets, DNS and HTTPS through Conscrypt from Java in
the AppContainer (`docs/validation/windows-network-https-2026-12-06.json`).
The open security items are closed in the same run: canonical `/system` names
with an 8.3-spelled runtime directory, and ART's native `CanonicalPath`
through the guest mounts.
Run 47697993980 at a09a97a passed the whole Windows gate on 2022/2025,
Markor M2 included, after the window focus and touch mode fixes
(`docs/validation/windows-markor-m2-requalified-2026-12-06.json`). Next, by
the owner's priority (banks, WhatsApp, Waze, Chrome; games last): A4 native
libraries, then AndroidKeyStore and the original Google services.
A4's first acceptance passed on Windows 2022/2025 in run 47710512928 at
062faa3: an NDK library loaded by System.loadLibrary runs pthreads, mmap
and files inside the AppContainer
(`docs/validation/windows-ndk-library-2026-12-06.json`).
Run 47715847819 at 25004cb: a C++ library over the NDK's libc++_shared.so
(threads, exceptions, streams) runs on 2022/2025
(`docs/validation/windows-ndk-cpp-library-2026-12-07.json`). Resource
measurement (peak memory, CPU, run time, time to window) is recorded per
run from 4c85a26.
