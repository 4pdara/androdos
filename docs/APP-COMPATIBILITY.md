# Windows x64 application compatibility

## M3 round 10: Picture JNI, compat config, Camera, System.exit (48 of 50; gate 50787223105 green on both hosts)

Read You, Termux and Mindustry now pass everywhere (45 → 48). Remaining: Open Camera (no sticky ACTION_BATTERY_CHANGED broadcast), SimpleX (arm64 only), MuPDF on the windows-2025 GPU pass (no x86_64 code). Owner decision, 21 December 2026: these wait; more apps follow the reports users send from the product.

Branch `ccr-c55602af-jrd5ji-apps10` (from main at 0cd5dd9). Evidence:
`docs/validation/windows-apps-round10-2026-12-21.json`. Gate 50721053892 at
6199c71 failed in the build job (D8 turned a method reference into a
synthetic class the host build refuses; fixed at 8d2d948). **Gate 50723765912
at a59bf1b: build, gate (windows) and installer jobs green on windows-2022
and windows-2025**, every report passed on both hosts. Its app-matrix and
app-regression verify jobs were cancelled at their 45-minute limit in five
attempts: f-droid.org served some APKs at a trickle and the per-read timeout
never moved the download to the mirror. Fixed at d6232b4 (an overall
deadline and a minimum rate per URL, then the next URL); no gate has run at
that head, so **the app count is not measured this round (45 of 50 before)**.

- **Read You**: the original `android_graphics_Picture.cpp` table (nine
  natives, unpatched) over `Picture.cpp`, built with the View graphics JNI
  and registered with it; the Canvas JNI audit checks it (281 -> 290).
- **Termux** (target 28): `bindApplication` now gets PlatformCompat's
  disabled and loggable changes (`HostPlatformCompat`, see
  art/framework/ACTIVITY-HOST.md): the build's compat config from
  framework.jar in process-compat-config's device form, read by the original
  `XmlParser`, `CompatChange` and `CompatConfig`. Before, every change was on
  for every app, so PendingIntent required FLAG_IMMUTABLE of a target-28 app.
  Both hosts: 151 files, 314 changes; the fixture (target 35) has 94
  disabled; the product run's test requires the line.
- **Open Camera**: `android.hardware.Camera` natives answer as the original
  JNI does when the camera service reports no camera (0 cameras, "Unknown
  camera ID", `-EACCES` on connect; art/framework/MEDIA-HOST.md).
- **Mindustry**: it calls `System.exit(0)` when its window closes, and the
  process ended before the engine's child wrote its report ("Read child
  report: Windows error 0"; on windows-2022's GPU pass `exit()` hung). ART's
  exit hook (the runtime's `exit` option) now completes the report as
  `exit_group` does (`ANDRODOS_APP_PROCESS_END=system-exit`) and ends the
  process.
- Not attempted: SimpleX (arm64 only), MuPDF's windows-2025 GPU pass (no
  x86_64 code), netstats.

## M3 round 9: Java's Math over the original libm, install source (merged at 37e9637; gate 50674696672 green on both hosts)

Branch `ccr-c55602af-jrd5ji-apps9` (from main at 52552b8, main 618bf5d merged).
Evidence: `docs/validation/windows-apps-round9-2026-12-20.json`. Gate with the
matrix 49702918235 at 9b2f682: every app-matrix and regression job green on
windows-2022 and windows-2025; the gate job failed on both hosts (see below,
fixed at 43dfb28). Gate 50653523536 at 43dfb28 never started: GitHub refused
every job for the account's billing (spending limit). Gate with the matrix
50664023962 at 767ba19 (after the repository became public): matrix and
regression green on both hosts, 45 of 50; the gate job failed on both hosts
because the Math copy of libm.so was logged as an app library (product run
and KeePassDroid libc checks), fixed by its own `ANDRODOS_APP_MATH_LIBM` line,
which both tests now check (loaded once, `%fs` rewritten, nothing stubbed).
**Gate 50674696672 at 37e9637: every job green on windows-2022 and
windows-2025** (framework, apps, installer, regression; every report
passed except the non-blocking MediaPlayer report on windows-2025).

**Apps: 45 of 50 pass every pass on both hosts (45 before, gate 49686127422).**

- **Read You: the NaN is gone.** `pow(3424/4096, 1.7*2523/32)` is one ulp low
  in the Windows maths; Read You's ZCAM `Iz = I - epsilon` became negative and
  its lightness NaN ("Must provide Qz or Jz"). `java.lang.Math` (libcore's
  `Math.c` in libopenjdk.so) and ART's math entry points now call bionic's
  original `libm.so` (sin..nextafter, linked with `--wrap` in
  `scripts/art-vm-windows-java-build.py`; `app_native.cpp`, "Java's Math over
  libm"). That copy is loaded on its own, its libc imports bound to the
  subset: the first version started the original libc in every process
  (gate job: native `TMPDIR` missing, GPU stress native faults), fixed.
  Read You now stops later: `UnsatisfiedLinkError` for
  `android.graphics.Picture.nativeConstructor` (the Picture JNI is not built).
- **Aves**: `PlatformException(Name not found, ...)` was package_info_plus's
  `getInstallSourceInfo`; `HostPackageManager` answers it (no installer).
- **Termux**: `TermuxService` crashes on a `PendingIntent` without
  FLAG_IMMUTABLE: Termux targets SDK 28, but bindApplication passes no
  disabled compat changes, so every app gets the newest behaviour. Needs the
  build's compat config (not small); not fixed.
- **netstats**: not attempted.

## M3 round 8: java.nio.file, the wallpaper, locale, AudioEffect (merged at 8468500)

Branch `ccr-c55602af-jrd5ji-apps8` (from main at cac4dd8). Evidence:
`docs/validation/windows-apps-round8-2026-12-15.json`. First gate with the
matrix 49649968545 at bde6013: every app-matrix and regression job green on
windows-2022 and windows-2025; the gate job failed on both hosts in the
Activity probe (CheckJNI: a JNI call with an ErrnoException pending in the
new dispatcher's error path, fixed). Second gate 49669484843 at 8beda7c:
matrix and regression jobs green on both hosts again (45 of 50, no
0xC0000374), the gate job failed on both hosts in the same probe: the
resource fixture (`FontProbe`) expected the fallback provider's
UnsupportedOperationException for a WRITE channel on `/system/etc/fonts.xml`;
the original provider refuses it as Android does (AccessDeniedException:
the AppContainer may not write there). The fixture now expects that; no
gate has run at this head yet (the round's two dispatches are used).

**Apps: 45 of 50 pass every pass on both hosts (40 before, run 49607919329).**
Gained: KISS, Fossify Launcher, Olauncher, Just Player, WhatsApp (its
windows-2025 GPU pass now passes too). Lost: none.

- **java.nio.file.** The original `LinuxFileSystemProvider` now runs:
  `sun.nio.fs.UnixNativeDispatcher`, `LinuxNativeDispatcher` and
  `UnixCopyFile` natives (`art/windows/java/unix_dispatcher.cpp`, registered
  with NATIVE_METHOD from `register_java_io_UnixFileSystem`) call libcore's
  own natives (`Libcore.rawOs`: stat, lstat, fstat, open, access, mkdir,
  rename, remove, unlink, chmod, chown, statvfs, read, write, strerror,
  getpwuid) and `java.io.File` (list, getCanonicalPath, setLastModified), so
  paths and the sandbox are exactly theirs; an ErrnoException becomes a
  UnixException with the same errno. Directory streams are host IDs, never
  pointers. No *at calls, futimes or birth time (capabilities 0); links,
  the mount table and extended attributes fail as a file system without
  them. Read You's DataStore atomic move now works (it was the
  AndroDosFileSystemProvider fallback's "atomic move not supported").
- **Wallpaper** (`HostWallpaperManager`, replacing the empty one in
  `HostDeviceIdle`): the factory default (`WallpaperManager.openDefaultWallpaper`,
  the framework's `default_wallpaper`, 1080x1200; a solid image of monet's
  default seed #1B6EF3 only if none), its `WallpaperColors.fromBitmap`, and
  the compositor (`framework_surface.cpp`) draws it below a window with
  FLAG_SHOW_WALLPAPER, scaled to cover and centred, as the lowest composed
  layer (CPU and GPU paths; no readback). KISS and Fossify Launcher pass.
- **Olauncher**: the NoSuchElementException was caught; the fatal one was
  ActivityNotFoundException for `Settings.ACTION_MANAGE_DEFAULT_APPS_SETTINGS`
  (PermissionController's default apps screen). The host answers it as it
  answers role requests: cancelled (`HostPermissionRequest`).
- **Just Player**: `files/positions` was caught; the fatal one was
  UnsatisfiedLinkError in `AudioEffect.<clinit>` (no `libaudioeffect_jni`).
  `libaudioeffect_jni.so` (the media stub, entry `AndroDosAudioEffectOnLoad`
  in `audio_runtime.cpp`) registers AudioEffect natives that answer as a
  device without the effect: `native_setup` returns ERROR_BAD_VALUE, the
  queries list no effects.
- **Locale** (`HostLocaleManager`): no per-app locales (empty list), the
  device's system locales; a language the app sets is kept for the run.
- **Remaining**: Read You (wallpaper colours and the locale service now
  reach it; its palette still gets a NaN lightness, `Must provide Qz or Jz`,
  from pure math in `toZcamLightness`: the next suspect is a host math
  difference, not an input), Open Camera (Camera JNI), Mindustry, Termux,
  SimpleX (arm-only), MuPDF's windows-2025 GPU pass (arm/x86 only).
  `netstats` is published since beta 8 (`HostNetworkStats`): counters say
  UNSUPPORTED, the app's own history is empty, others' is refused.
- **The network, since beta 8** (`HostNetwork`, `HostConnectivityManager`,
  `art/windows/java/framework_network.cpp`): until beta 7 every app was told
  that there is no network, while its sockets worked. Apps that ask first never
  connected: Telegram turned its spinner for ever after the phone number. Now
  the PC's network is the device's one network (id 100, `wlan0`, Wi-Fi to the
  app), with its addresses, metered state and Windows' own check of the
  internet, and its changes reach callbacks, pending intents and the
  CONNECTIVITY_ACTION broadcast. Without `--internet` there is none. Checked by
  `ConnectivityProbe.java` (framework gate) and `Services.java` (app patterns).

## Stabilisation: whole log lines, the shared-frame pool, software windows (merged at a63375c)

Branch `ccr-c55602af-jrd5ji-stab1` (from main at 1b92eaf). Evidence:
`docs/validation/windows-stabilisation-2026-12-15.json`. Gates 49577351717
(at 6eb373c, before the owner decision) and 49602031647 (final, at 14487bb; windows-2022 re-run once after a lost runner): green on windows-2022 and windows-2025.

### Owner decision, 15 December 2026: windows that ask for software drawing

The GPU pass (`scripts/app-windows-run.py`, `require_hwui_frames(...,
software_windows=True)` in `scripts/framework-windows-tests.py`) counts frames
drawn in software and fails on any. A window is now exempt from that count
only if it asked for software drawing itself, as the original framework
resolved it, never by an app list:

- the host reports each window as it is added (`HostWindowSession`,
  `ANDRODOS_WINDOW_RENDERING layer=<title> component=<activity>
  hardware_accelerated=<0|1> activity_hardware_accelerated=<0|1|->
  software_requested_by=<activity-info|window-attributes|->`): the window's
  attributes' `FLAG_HARDWARE_ACCELERATED` (set by `Activity.attach` from the
  `ActivityInfo` the original `PackageParser` resolved, or by the app), and
  for an activity's window that `ActivityInfo`'s flag;
- the surface counts software frames by layer (`framework_surface.cpp`,
  `ANDRODOS_SOFTWARE_WINDOW_FRAMES layer=<title> frames=<n>`, each line one
  write under the stderr lock);
- a layer's software frames are exempt only if every window of that layer
  had `hardware_accelerated=0` with a reason; any other software frame fails
  the pass, every other window still needs HWUI frames only, and readbacks
  (`require_shared_frames`) are never exempt;
- the run's report lists the exempt windows (`gpu.software_windows`: layer,
  component, reason, software frames; also `software_windows` in the matrix
  pass);
- negative test without a dispatch: `scripts/app-matrix-tests.py`
  (`check_software_windows`, run in the app matrix workflow): the
  GPU-accelerated fixture fails on one software frame, one readback, or a
  software frame no window reported; an exempt window does not excuse
  another window's software frame or a readback.

WhatsApp: `com.whatsapp.Main` declares `android:hardwareAccelerated="false"`
(one software frame, as on Android). Final gate 49602031647: WhatsApp passes its GPU pass on both hosts; its report lists `com.whatsapp/com.whatsapp.Main`, reason `activity-info`, 1 software frame (on each host).

### Fixes

- **Whole log lines** (FlorisBoard's windows-2022 CPU pass, 49532401665: its
  `ANDRODOS_APP_ENV` line inside ART's `ThreadCpuNanoTime() unimplemented`
  warning). The C runtime writes an unbuffered, redirected stderr in pieces
  (character by character), holding its stream lock for the whole call, and
  libcore's `System.err` writes in 128-byte chunks. Now the app process's
  `System.out`/`System.err` write each complete line once (`HostLineOutput`,
  installed by `HostActivityLauncher`), and the engine's standard-stream write
  (`os_bootstrap.cpp`), the bionic log line (`bionic_runtime.cpp`) and the
  frame report lines (`framework_surface.cpp`) hold that same CRT stderr lock,
  so no line lands inside another. The harness check is unchanged.
- **Shared-frame pool** (KeePassDX's windows-2025 GPU pass, 49553061531: 2 of
  8820 swaps read back; Material Files earlier: "no shared-frame slot was
  free"). The presenter's queue holds a reference to every queued present
  and nothing throttled HWUI, so a burst could hold all eight slots for a
  moment. `take_slot` (`hwui_egl.cpp`) now waits for a slot to be given back,
  up to 1 s, as BufferQueue's `dequeueBuffer` waits for a buffer; only past
  that is the frame read back (and fails the pass, as before). Pool size and
  the allowed readbacks (none) are unchanged.

### Results

Gate 49577351717 (6eb373c): 39 of 50 apps pass everywhere (38 before);
KeePassDX and FlorisBoard passed every pass on both hosts. Partial: MuPDF
(windows-2025 GPU pass, 2 colours, as in round 7) and WhatsApp (its one
software frame, before the decision). Final gate 49602031647: 40 of 50 pass everywhere (WhatsApp now too); partial: MuPDF only (its windows-2025 GPU pass, 2 colours, unchanged since round 7). Every report.json passed:true (MediaPlayer included), no 0xC0000374.

## M3 round 7: the GPU passes (merged at da09d37)

Added 15 December 2026 (branch `ccr-c55602af-jrd5ji-apps7`, from main at
d366bde). Same matrix, smoke scenario and checks (unchanged: no GPU-pass
check, readback or software frame count was loosened). Evidence:
docs/validation/windows-apps-round7-2026-12-15.json.

### Results

**F-Droid apps that pass every pass on both hosts: 36 of 50 before (run
49505398756), 38 of 50 after (full gate with the matrix 49532401665 at
a2af960).** Every job of 49532401665 is green on windows-2022 and
windows-2025 (gate, app-matrix, app-regression, installer); reports
passed:true on both hosts, MediaPlayer included; no 0xC0000374 in any log.
Aves, Luanti and OsmAnd now pass every pass on both hosts (+3). FlorisBoard
(-1) failed only its windows-2022 CPU pass, on a check of the log, not of
the app: its one ANDRODOS_APP_ENV line was printed in the middle of a native
log line written by another thread ("expected one ANDRODOS_APP_ENV line, got
0"); its three other passes pass, and it passed everywhere in 49505398756.

| App | Run 49505398756 | Run 49532401665 |
|---|---|---|
| Aves Libre | timeout (Flutter: Failed to set up Skia Gr context) | passes everywhere (85 GL extensions offered, 31 hidden) |
| Luanti | GPU pass: reads=compose:1 | passes everywhere |
| OsmAnd~ | GPU pass: reads=compose:19 | passes everywhere (shared=23, compose:0) |
| WhatsApp (CI comparison only) | GPU pass: 1 software frame, 11398 HWUI frames | unchanged (1 software frame, 11396 HWUI frames): see below |

### Fixes

1. **Window layers composed on the presenter** (Luanti, OsmAnd): a window
   with layers of its own (a SurfaceView's GL frames) was composed by the
   presenter only when each layer was unscaled, unclipped, opaque and every
   colour layer was covered (presenter_composable); otherwise the window was
   composed on the CPU and HWUI's shared frame read back. The presenter now
   draws those layers as paint_layer does (scaled with nearest sampling,
   clipped, with layer alpha, colour layers, over black when they are below
   the window), so the CPU path is left only after a device loss
   (art/windows/java/framework_surface.cpp, art/windows/java/framework_gpu.h,
   art/framework/windows/gpu_present.cpp).
2. **GL extensions apps see** (Aves): scripts/app-gl-names.py also reads each
   extension block of the original GLES/glext.h and GLES2/gl2ext.h and its
   functions; the app GL layer answers glGetString(GL_EXTENSIONS),
   glGetStringi and GL_NUM_EXTENSIONS with only the extensions whose
   functions the table has, as a driver advertises what eglGetProcAddress
   answers. ANGLE's and Chromium's own extensions (no slot in the table) are
   no longer advertised, and Flutter's Skia accepts the interface
   (art/framework/windows/app_gl.cpp).

### What remains, and why

- **WhatsApp:** com.whatsapp.Main declares `android:hardwareAccelerated="false"`
  in its manifest (checked in the official APK 2.26.49.81), so ViewRootImpl
  draws its one-colour trampoline window in software (Surface.lockCanvas), as
  Android does; the EULA after it is drawn by HWUI. The engine follows the
  app's manifest; forcing HWUI would not be Android's behaviour, and the
  GPU-pass check ("every frame by HWUI") is not changed here. A decision for
  the owner: keep WhatsApp's GPU pass failing, or define the check for
  windows whose activity asks for software drawing.
- **FlorisBoard:** the log interleaving above (native log lines and Java's
  System.err are not written as whole lines together); not investigated
  further.
- The others as in round 6 (Mindustry, the camera, launchers, arm-only apps).

## M3 round 6: app libraries the app still holds open, the report at a native exit (merged at ece3cce)

Added 15 December 2026 (branch `ccr-c55602af-jrd5ji-apps6`, from main at
8b4fab6). Same matrix, smoke scenario and checks. Design:
art/windows/NDK-HOST.md ("M3 round 6"). Evidence:
docs/validation/windows-apps-round6-2026-12-15.json.

### Results

**F-Droid apps that pass every pass on both hosts: 36 of 50 before (run
49470339307), 36 of 50 after (full gate with the matrix 49505398756 at
08f0ac5; compiler 49487258717 at 2e33a3c).** Every app-matrix and
app-regression job is green on windows-2022 and windows-2025; the gate job is
green on windows-2022 (reports passed:true, MediaPlayer included); no
0xC0000374 in any log. The windows-2025 gate job of 49505398756 did not
finish: its hosted runner lost communication with the server after 67 minutes
(an infrastructure failure, not re-run here), so its installer job was
skipped. The first run, 49487255185 at 2e33a3c, was green on both hosts
after one re-run of the windows-2025 installer job (the runner image
provisioned Microsoft.SecHealthUI and VCLibs during its snapshot, as in round
5); it counted 35 of 50 (KeePassDX's windows-2025 GPU pass had one frame fall
back to readback; it passes in 49505398756).

| App | Run 49470339307 | Run 49505398756 | First failure now |
|---|---|---|---|
| WhatsApp (official APK, CI comparison only) | crash-java (CorruptInstallationActivity) | CPU passes on both hosts | GPU pass: one software frame (com.whatsapp.Main) among 11398 HWUI frames |
| Luanti | gpu-path (no report) | CPU passes on both hosts | GPU pass composes its GL surface by readback (as OsmAnd) |
| Aves Libre | timeout | timeout | Flutter: Failed to set up Skia Gr context (below) |

### Fixes

1. **Libraries the app still holds open** (WhatsApp): the loader opened an
   app library sharing read only, so a library SoLoader had unpacked and
   still held open failed with ERROR_SHARING_VIOLATION ("load PE module
   (error 32)"); now it is opened sharing read, write and delete, as the
   guest's own opens (art/windows/vm/loader_platform.cpp,
   art/windows/java/app_native.cpp). WhatsApp loads libqpl.so,
   libwhatsappmerged.so and libwhatsapp.so, no longer shows
   CorruptInstallationActivity, and stops at its EULA, the smoke scenario's
   end.
2. **The report at a native exit** (Luanti): exit_group completes the run
   report from the host's lifecycle state and the engine's child writes it
   before the process ends (bionic_runtime.cpp, framework_probe.cpp,
   engine/src/sandbox.cpp, HostActivityLauncher.java, HostTask.java). The
   checks are unchanged.

### What remains, and why

- **WhatsApp:** the GPU pass's first frame of com.whatsapp.Main (a one-colour
  trampoline window) is drawn in software (Surface.lockCanvas; "Surface's
  mNativeObject != mLockedObject"), so "every frame by HWUI" fails. Past the
  EULA is phone-number registration; Firebase Messaging already logs "Google
  Play services missing". Google services are not provided, emulated or
  spoofed.
- **Aves:** Flutter's Skia rejects the GL interface. Likely cause, from one
  look: ANGLE advertises GL extensions (GL_ANGLE_*, GL_CHROMIUM_*) whose entry
  points are not in the app GL table (generated from Android's NDK headers,
  809 of 1182 found), so eglGetProcAddress answers null and
  GrGLInterface::validate fails. Fix to try: offer the app only the GL
  extensions whose functions the layer provides, as it already does for EGL
  extensions (art/framework/windows/app_gl.cpp).
- **Luanti, OsmAnd:** GPU composition of app GL surfaces (readback).
- The others as in round 5.

## M3 round 5: native system properties, FUTEX_WAKE_OP, AAsset_openFileDescriptor, screen_brightness (merged at 255fc2a)

Added 15 December 2026 (branch `ccr-c55602af-jrd5ji-apps5`, from main at
7eb7726). Same matrix, smoke scenario and checks as below. Design:
art/windows/NDK-HOST.md ("M3 round 5"). Evidence:
docs/validation/windows-apps-round5-2026-12-15.json.

### Results

**F-Droid apps that pass every pass (CPU and GPU WARP) on both hosts: 34 of
50 before (run 49421392555), 36 of 50 after (full gate with the matrix
49470339307 and compiler 49470341943 at 09a2ab2).** Every gate,
app-regression and app-matrix job is green on windows-2022 and windows-2025;
every report passed:true, MediaPlayer included; no 0xC0000374. The run's
installer job failed on windows-2025 only: the runner image provisioned
Microsoft.SecHealthUI and VCLibs packages (and their AppContainer profiles)
while the installer test compared its snapshots (this branch does not touch
the installer). The two regained apps (Shattered Pixel Dungeon, FlorisBoard)
had lost one pass to a missing report line in 49421392555. Along the way:
49457860552 at c1bf431 (35 of 50; KeePassDX's windows-2025 GPU pass and the
windows-2022 regression shard's Material Files GPU pass each had frames fall
back to readback for want of a free shared-frame slot, hwui_egl.cpp).

| App | Run 49421392555 | Run 49470339307 | First failure now |
|---|---|---|---|
| FlorisBoard | guest-environment (partial) | pass |  |
| Shattered Pixel Dungeon | timeout (partial) | pass |  |
| WhatsApp (official APK, CI comparison only) | timeout | crash-java | its CorruptInstallationActivity (SoLoader could not load the libraries it unpacked; below) |
| Aves Libre | crash-java | timeout | Flutter: Failed to set up Skia Gr context |
| OsmAnd~ | timeout | gpu-path (CPU passes on both hosts) | the GPU pass composes its GL surface by readback |
| Luanti | gpu-path | gpu-path | no child report (the app's own exit_group); below |

The other 44 apps are as in round 4.

### Fixes, by apps they were for

1. **Native system properties** (WhatsApp's libfbbuild aborted on an empty
   `ro.build.version.sdk`): `/dev/__properties__` is the original libc's
   property area, built as `prop_area::add` builds it, from the table the
   Java side reads (bionic_runtime.cpp, system_properties.hpp,
   framework_services.cpp).
2. **AAsset_openFileDescriptor(64)** (WhatsApp's libsuperpack): the original
   function's range; the descriptor is the app's APK by its guest name
   (app_native.cpp, ndk_assets.cpp, ndk_assets.h).
3. **FUTEX_WAKE_OP** (OsmAnd's core, Qt's QSemaphore): OsmAnd now ends after
   its window closes (bionic_runtime.cpp).
4. **Settings.System screen_brightness** (102) and screen_brightness_mode (0),
   AOSP SettingsProvider's defaults (Aves: HostSettingsProvider.java).

### Regression list

32 apps: VLC, FOSS Browser, Privacy Browser, Element, ConnectBot and Binary
Eye joined by the three-run rule (49393741511, 49421392555, 49457860552) and
passed the regression shards of 49470339307.

### What remains, and why

- **WhatsApp:** shows com.whatsapp.Main, the EULA, then
  CorruptInstallationActivity (the smoke click hits its uninstall button:
  ACTION_DELETE has no activity). Cause: SoLoader's System.load of
  libqpl.so and libwhatsappmerged.so, which it unpacks into the app's data,
  fails with "Windows ART loader: load PE module (error 32)", a sharing
  violation in the engine's loader. An engine fix; nothing of Google
  services is involved so far.
- **Aves:** past screen_brightness; Flutter's Skia cannot make its GL
  context over the app GL layer (809 of 1182 GL functions resolved).
- **Luanti:** a real engine issue, not renderer threads. Luanti ends its
  process itself (exit_group(0) after "Shutting down"), before the engine
  writes its child report ("Read child report: Windows error 0"), so every
  proof check fails; on the CPU path the first one is the renderer-thread
  check. The fix is a report at a native exit_group; the check is unchanged.
- **OsmAnd:** CPU passes; the GPU pass reads its GL surface back to compose it.
- **Unchanged:** Mindustry, the camera (Open Camera), crash-java in the
  apps' own code, Fossify Launcher, Termux, abi-arm-only.

## M3 round 4: NIO channels, FIFOs, a native Looper, ':' in guest names, libvulkan, WebView glue (merged at f78fc61)

Added 15 December 2026 (branch `ccr-c55602af-jrd5ji-apps4`, from main at
cea1966; main 0837c89 merged at 10787ca). Same matrix, smoke scenario and
checks as the sections below. Design: art/windows/NDK-HOST.md ("M3 round 4"),
art/framework/WEBVIEW-HOST.md ("AndroidX WebKit glue").

### Results

**F-Droid apps that pass every pass (CPU and GPU WARP) on both hosts: 30 of
50 before (run 49369399500), 34 of 50 after (full gate with the matrix
49421392555 and compiler 49421395376 at b9238c4, green on windows-2022 and windows-2025,
app-regression included; every report passed:true on both hosts, the
MediaPlayer report included, no 0xC0000374).** Along the way: 34
(49393741511 at 7812351; its windows-2022 job failed only in the
MediaPlayer first-pictures timing, now non-blocking by the owner's decision
in main 0837c89). New: VLC, FOSS Browser, Privacy Browser, Element, ConnectBot,
Binary Eye. Lost in 49421392555: Shattered Pixel Dungeon (one pass without the
first-frame report line) and FlorisBoard (one pass without its
ANDRODOS_APP_PATHS line): harness report lines, both passed the
regression shards of the same run; Unciv lost one pass the same way in
49393741511 and passes in 49421392555.

| App | Run 49369399500 | Run 49421392555 | First failure now |
|---|---|---|---|
| Editor | pass | pass |  |
| Notally \| Minimalist Notes | pass | pass |  |
| Wikipedia | pass | pass |  |
| Material Files | pass | pass |  |
| Fossify File Manager | pass | pass |  |
| Meshtastic | pass | pass |  |
| KISS Launcher | crash-java | crash-java | java.lang.RuntimeException: Unable to resume activity {fr.neamar.kiss/fr.neamar.kiss.MainActivity}: java.lang.NullPointerException: Attempt to invoke ... |
| Olauncher | crash-java | crash-java | java.util.NoSuchElementException |
| Fossify Launcher Beta | blank-window | blank-window | the window showed 1 colours |
| HeliBoard | pass | pass |  |
| Simple Keyboard | pass | pass |  |
| FlorisBoard | pass | guest-environment (partial) | dev.patrickgold.florisboard-run1: expected one ANDRODOS_APP_PATHS line, got [] |
| VLC | blank-window | pass |  |
| Auxio | pass | pass |  |
| Just (Video) Player | crash-java | crash-java | java.io.FileNotFoundException: /data/user/0/com.brouken.player/files/positions: open failed: ENOENT (No such file or directory) |
| NewPipe | pass | pass |  |
| Transistor - Simple Radio App | pass | pass |  |
| Open Camera | missing-jni | missing-jni | java.lang.UnsatisfiedLinkError: No implementation found for int android.hardware.Camera._getNumberOfCameras(android.os.Parcel, int) (tried Java_androi... |
| Fossify Gallery | pass | pass |  |
| Aves Libre | missing-syscall | crash-java | android.provider.Settings$SettingNotFoundException: screen_brightness |
| Organic Maps・Offline Map & GPS | pass | pass |  |
| OsmAnd~ | crash-native | timeout | the app did not end after the window closed |
| FOSS Browser | unsupported-feature | pass |  |
| Privacy Browser | unsupported-feature | pass |  |
| Feeder | pass | pass |  |
| Read You | crash-java | crash-java | java.lang.IllegalArgumentException: Must provide Qz or Jz. |
| AntennaPod - Podcast Player | pass | pass |  |
| KeePassDX Passkey Vault | pass | pass |  |
| Aegis Authenticator | pass | pass |  |
| Calculator++ | pass | pass |  |
| Fossify Calculator Beta | pass | pass |  |
| Conversations | pass | pass |  |
| Element Classic | timeout | pass |  |
| Delta Chat | pass | pass |  |
| Shattered Pixel Dungeon | pass | timeout (partial) | no first frame within 60000 ms (got None) |
| Mindustry | missing-jni | crash-java | [E] Failed to fetch community servers: java.net.UnknownHostException: Unable to resolve host "cdn.jsdelivr.net": hostname nor servname provided, or no... |
| Unciv | pass | pass |  |
| Luanti | missing-jni | gpu-path | net.minetest.minetest-run1: renderer threads on the CPU path |
| Librera Reader | crash-java | crash-java | java.lang.RuntimeException: Unable to create application com.foobnix.LibreraApp: java.lang.NullPointerException: Attempt to invoke virtual method 'byt... |
| MuPDF viewer | abi-arm-only (partial) | abi-arm-only (partial) | the APK has native code only for arm64-v8a,armeabi-v7a,x86; x86_64 needs a native build or binary translation |
| Termux | timeout | timeout | no app window within 150 s |
| ConnectBot | missing-service | pass |  |
| Fossify Clock Beta | pass | pass |  |
| Tasks.org: Open-source To-Do Lists & Reminders | pass | pass |  |
| Etar - OpenSource Calendar | pass | pass |  |
| Loop Habit Tracker | pass | pass |  |
| Binary Eye | unsupported-feature | pass |  |
| URLCheck | pass | pass |  |
| K-9 Mail | pass | pass |  |
| SimpleX Chat | abi-arm-only | abi-arm-only | the APK has native code only for arm64-v8a; x86_64 needs a native build or binary translation |
| WhatsApp (official APK, CI comparison only) | missing-jni | timeout | no app window within 150 s |

### Fixes, by apps they were for

1. **Loader memory** (VLC, OsmAnd): the rewrite planner no longer keeps every
   decoded instruction; libvlc.so and OsmAnd's core library load
   (art/windows/java/elf_rewrite.hpp).
2. **FileDispatcherImpl and FileChannelImpl natives** (WhatsApp:
   owned_files.cpp); **sun.nio.ch pipes, PollSelector, Net, socket, server and
   datagram channels** (Mindustry: owned_sockets.cpp).
3. **mknodat: FIFOs** (Element's Realm: bionic_runtime.cpp).
4. **A native Looper, timerfd, mremap** (Aves/Flutter: app_native.cpp,
   framework_queue.cpp, bionic_runtime.cpp); **libvulkan.so without a
   driver** (Aves' libmpv.so).
5. **':' in guest names** stored as U+F03A (Binary Eye:
   guest_system_path.hpp, windows_path.hpp, file_system.cpp,
   bionic_runtime.cpp; rule in NDK-HOST.md, tests/guest_system_path_test.cpp).
6. **AudioSystem.listAudioPorts/listAudioPatches** without a policy service
   (Luanti: audio_runtime.cpp).
7. **wifi service and android.hardware.wifi** (ConnectBot: HostWifiManager.java).
8. **AndroidX WebKit glue with ALGORITHMIC_DARKENING** and a provider version
   name of 156 (FOSS Browser, Privacy Browser: webview/provider).
9. Also: __android_log_assert, android.os.Debug native heap,
   java.lang.UNIXProcess (exec refused as a missing program),
   getDeviceConfigurationInfo, the frame report at a native exit_group.

### Regression list

Unchanged (26 apps). The six new apps have two passing matrix runs
(49393741511, 49421392555); they join by the three-run rule after one more run.

### What remains, by apps blocked (run 49421392555)

- **Aves:** past ALooper and libvulkan; Flutter starts, then
  Settings.System screen_brightness is not found (a settings value).
- **Mindustry:** past NIO and Debug; ends after its community-server fetch
  fails to resolve a host (no network in the matrix).
- **Luanti:** draws GL frames; the CPU pass's check sees renderer threads.
- **OsmAnd:** past the loader, the native fault and the device
  configuration; does not end after its window closes.
- **WhatsApp:** past FileDispatcherImpl and the log assert; no window within
  150 s.
- **Unchanged:** crash-java in the apps' own code (KISS, Olauncher, Just
  Player, Read You, Librera), Open Camera (camera JNI), Fossify Launcher
  (blank window), Termux (timeout), abi-arm-only (SimpleX, MuPDF).

## M3 NDK apps: EGL and OpenGL ES, libOpenSLES.so, libstdc++.so and more (merged at a50a85f)

Added 14 December 2026 (branch `ccr-c55602af-jrd5ji-ndkapps`, from main at
bdda4fb; main 02175c6, the split APK install, merged at 3e925a2). Same matrix, smoke scenario and checks as the
sections below; every run is a full gate with the matrix (all nine probes,
`app_matrix=true`) plus the compiler gate. Design and limits of the native
pieces: art/windows/NDK-HOST.md ("NDK apps").

### Results

**F-Droid apps that pass every pass (CPU and GPU WARP) on both hosts:
24 of 50 before (run 49278704350), 30 of 50 after (run 49346088875 at
1069b70).** Along the way: 25 (49305481314, e7d2ecc), 25 (49322216182,
3b6e6b0), 28 (49344282023, 458d5cc). New: Material Files, Auxio,
Transistor, Organic Maps, Delta Chat, Shattered Pixel Dungeon, Unciv. Lost:
MuPDF viewer (no x86_64 code; its GPU pass failed in most runs before this
work as well, see below). Apps whose system libraries were missing
(missing-ndk-library): 8 → 0.
Final evidence after the merge of main 02175c6: full gate with the matrix
49369399500 and compiler 49369404656 at 729ba05, green on windows-2022 and
windows-2025 (app-regression with the 26 apps and the split APK gate
included), 30 of 50 again, no app gained or lost.

| App | Run 49278704350 | Run 49346088875 | First failure now |
|---|---|---|---|
| Editor | pass | pass |  |
| Notally | Minimalist Notes | pass | pass |  |
| Wikipedia | pass | pass |  |
| Material Files | missing-syscall (partial) | pass |  |
| Fossify File Manager | pass | pass |  |
| Meshtastic | pass | pass |  |
| KISS Launcher | missing-jni | crash-java | java.lang.RuntimeException: Unable to resume activity {fr.neamar.kiss/fr.neamar.kiss.MainActivity}: java.lang.NullPointerException: Attempt to invo... |
| Olauncher | crash-java | crash-java | java.util.NoSuchElementException |
| Fossify Launcher Beta | blank-window | blank-window | the window showed 1 colours |
| HeliBoard | pass | pass |  |
| Simple Keyboard | pass | pass |  |
| FlorisBoard | pass | pass |  |
| VLC | missing-ndk-library | blank-window | the window showed None colours |
| Auxio | missing-service | pass |  |
| Just (Video) Player | crash-java | crash-java | java.io.FileNotFoundException: /data/user/0/com.brouken.player/files/positions: open failed: ENOENT (No such file or directory) |
| NewPipe | pass | pass |  |
| Transistor - Simple Radio App | missing-service | pass |  |
| Open Camera | missing-jni | missing-jni | java.lang.UnsatisfiedLinkError: No implementation found for int android.hardware.Camera._getNumberOfCameras(android.os.Parcel, int) (tried Java_and... |
| Fossify Gallery | pass | pass |  |
| Aves Libre | missing-ndk-library | missing-syscall | ANDRODOS_APP_NATIVE unimplemented function called: ALooper_prepare |
| Organic Maps・Offline Map & GPS | missing-ndk-library | pass |  |
| OsmAnd~ | missing-ndk-library | crash-native | ANDRODOS_RESOURCE_NATIVE_FAULT pc=0x000002932bff6920 |
| FOSS Browser | unsupported-feature | unsupported-feature | java.lang.RuntimeException: Unable to resume activity {de.baumann.browser/de.baumann.browser.activity.BrowserActivity}: java.lang.UnsupportedOperat... |
| Privacy Browser | unsupported-feature | unsupported-feature | java.lang.UnsupportedOperationException: This method is not supported by the current version of the framework and the current WebView APK |
| Feeder | pass | pass |  |
| Read You | crash-java | crash-java | java.lang.IllegalArgumentException: Must provide Qz or Jz. |
| AntennaPod - Podcast Player | pass | pass |  |
| KeePassDX Passkey Vault | pass | pass |  |
| Aegis Authenticator | pass | pass |  |
| Calculator++ | pass | pass |  |
| Fossify Calculator Beta | pass | pass |  |
| Conversations | pass | pass |  |
| Element Classic | missing-jni | timeout | no app window within 150 s |
| Delta Chat | missing-jni | pass |  |
| Shattered Pixel Dungeon | missing-ndk-library | pass |  |
| Mindustry | missing-ndk-library | missing-jni | java.lang.UnsatisfiedLinkError: No implementation found for long sun.nio.ch.IOUtil.makePipe(boolean) (tried Java_sun_nio_ch_IOUtil_makePipe and Jav... |
| Unciv | missing-ndk-library | pass |  |
| Luanti | missing-ndk-library | missing-jni | java.lang.UnsatisfiedLinkError: No implementation found for int android.media.AudioSystem.listAudioPorts(java.util.ArrayList, int[]) (tried Java_an... |
| Librera Reader | crash-java | crash-java | java.lang.RuntimeException: Unable to create application com.foobnix.LibreraApp: java.lang.NullPointerException: Attempt to invoke virtual method '... |
| MuPDF viewer | pass | abi-arm-only (partial) | the APK has native code only for arm64-v8a,armeabi-v7a,x86; x86_64 needs a native build or binary translation |
| Termux | timeout | timeout | no app window within 150 s |
| ConnectBot | missing-service | missing-service | java.lang.RuntimeException: Unable to create service org.connectbot.service.TerminalManager: java.lang.NullPointerException: Attempt to invoke virt... |
| Fossify Clock Beta | pass | pass |  |
| Tasks.org: Open-source To-Do Lists & Reminders | pass | pass |  |
| Etar - OpenSource Calendar | pass | pass |  |
| Loop Habit Tracker | pass | pass |  |
| Binary Eye | timeout | timeout | no app window within 150 s |
| URLCheck | pass | pass |  |
| K-9 Mail | pass | pass |  |
| SimpleX Chat | abi-arm-only | abi-arm-only | the APK has native code only for arm64-v8a; x86_64 needs a native build or binary translation |
| WhatsApp (official APK, CI comparison only) | missing-jni | missing-jni | java.lang.UnsatisfiedLinkError: No implementation found for int sun.nio.ch.FileDispatcherImpl.pread0(java.io.FileDescriptor, long, int, long) (trie... |

### Fixes, by apps they were for

1. **EGL and OpenGL ES for apps** (Organic Maps, Delta Chat, Shattered Pixel
   Dungeon, Unciv, VLC, Aves, OsmAnd, Element, and the libGDX/Arc games whose
   GLSurfaceView draws through EGL10 and android.opengl.GLES20): the original
   GL JNI of libandroid_runtime (EGL14, EGL15, EGLExt, GLES10 to GLES32 and
   their extensions, EGL10's EGLImpl and GL10's GLImpl; frameworks/base at
   99b01a6, pinned in art/framework/app-gl-inputs.lock.json; 1194 natives
   through MAKE_JNI_NATIVE_METHOD, `windows-app-gl-jni.patch`) over one app
   GL layer in the resource module (art/framework/windows/app_gl.cpp), whose
   table has a slot for every function of the original EGL and GLES headers
   (1182), filled with ANGLE's entry points on first use. Apps' ELF libraries
   that link libEGL.so or libGLESv1_CM/v2/v3.so load and bind to its System V
   entry points. eglGetDisplay is an ANGLE display of its own on the
   process's adapter, or WARP when windows are drawn in software. A window
   surface of a Surface is a pbuffer whose frames are read back at the swap
   and queued to the Surface's compositor queue as a producer's frames (one
   per 16.6 ms at most). libandroid's ANativeWindow functions (fromSurface,
   geometry, lock, unlockAndPost, size, format) work on the same windows. The
   window presenter composes SurfaceView layers with the window when they are
   unscaled and opaque, so a GL game's GPU pass shows its frames without a
   read-back (Shattered Pixel Dungeon's GPU pass failed the shared-frames
   check before).
2. **libstdc++.so in original-libc mode** (OsmAnd, Shattered Pixel Dungeon,
   Unciv, Mindustry): bionic's own libstdc++.so (operator new/delete and the
   static-local guards) built from the pinned bionic by
   scripts/bionic-libc-build.py, pinned (512eda76…, 18616 bytes) in the lock
   and the engine, staged in /system/lib64.
3. **libOpenSLES.so** (Mindustry, Luanti, Aves): wilhelm's own
   implementation is not buildable here (its Android back end needs
   libaudioclient through binder, the media player service and
   stagefright); the subset the apps' audio back ends use (engine, output
   mix, PCM buffer-queue players with play, buffer queue, volume and Android
   configuration interfaces) is implemented over the media host's AudioTrack,
   with wilhelm's original headers and interface IDs
   (art/framework/opensles-inputs.lock.json). Recorders and other objects
   are refused and logged.
4. **libmediandk.so** loads with no function yet (VLC's libvlc.so links it
   and looks its functions up with dlsym).
5. **Threads that ELF code creates, attaching to the VM** (Organic Maps):
   such a thread runs on the stack bionic mapped for it; its TEB now gives
   that mapping as the stack reservation (DeallocationStack) with StackLimit
   a few pages above its bottom, so ART's SetThreadStackGuarantee on attach
   no longer fails with ERROR_INVALID_ADDRESS.
6. **Audio policy natives** (Delta Chat, Luanti): AudioProductStrategy's list
   and AudioPortEventHandler's callback answer as the original JNI does
   without an audio policy service.
7. **System calls and libcore natives**: statfs/fstatfs and extended
   attributes (Material Files), flock (Delta Chat), fallocate (Element's
   Realm), Linux.memfd_create (KISS), Process.getElapsedCpuTime (Element).
8. **Host services**: media_session (Auxio, Transistor), location with no
   provider (Organic Maps).
9. **GPU presenter** (Material Files): present() kept pointers to opened
   shared-frame slots while opening more; the slots were a vector that moved
   when it grew, and a window with two shared frames ended in present()
   reading address 0 (windows-2022 GPU pass, runs 49257037738, 49278704350,
   49322216182). The slots are a list now.
10. **Process end** (gate, owner scripts, resource fixture "auto-warm" on
    windows-2022, run 49322216182): ART's JavaVMExt destructor closed
    libjavacore.so while the fixture's network-check daemon was still in
    GetAddrInfoW called from it, and the thread returned into unmapped code.
    The runtime's JNI libraries (libjavacore.so, libopenjdk.so,
    libicu_jni.so) stay loaded for the process, as RTLD_NODELETE images;
    other libraries keep ordinary dlclose (loader-probe unchanged).

### Regression list

Four apps join by the three-run rule (26 now): Auxio and Transistor (runs
49305481314, 49322216182, 49344282023, 49346088875), Shattered Pixel Dungeon
(49322216182, 49344282023, 49346088875), Material Files (49305481314,
49344282023, 49346088875; its failure in 49322216182 was the presenter bug
above). Organic Maps, Delta Chat, Unciv and KeePassDX have fewer than three
passing runs. MuPDF viewer is not added.

### What remains, by apps blocked (run 49346088875)

- **crash-java (5):** KISS (null string on resume, after memfd_create),
  Olauncher (NoSuchElementException), Just Player (handled
  FileNotFoundException), Read You (its own check), Librera (null string in
  LibreraApp.onCreate).
- **missing-jni (4):** android.hardware.Camera (Open Camera),
  sun.nio.ch.IOUtil.makePipe and Net (Mindustry), AudioSystem.listAudioPorts
  (Luanti, now past OpenSL ES and the port callback),
  FileDispatcherImpl.pread0 (WhatsApp).
- **timeout (3):** Termux; Binary Eye (a SharedPreferences file name with
  ':' is refused by the guest path rule); Element (Realm's mkfifo: mknodat is
  not implemented, and Realm ends the process).
- **blank-window (2):** VLC (libvlc.so does not load: the loader's
  allocation fails), Fossify Launcher.
- **unsupported-feature (2):** WebView methods (FOSS Browser, Privacy
  Browser). **missing-service (1):** wifi (ConnectBot).
- **missing-syscall (1):** Aves (ALooper_prepare: Flutter needs a native
  Looper with a timerfd; mremap). **crash-native (1):** OsmAnd (a fault in
  generated code after its fonts load).
- **abi-arm-only (2):** SimpleX Chat, MuPDF viewer.

## M3 app fixes: connectivity JNI, asset descriptors, libandroid and more (merged at ffb7c09, verified on both hosts)

Added 14 December 2026 (branch `ccr-c55602af-jrd5ji-appfix`, from main at
d3ce30f; main ab2422d merged at 8bff7c0). Same matrix, same smoke scenario
and the same checks as the M3 app matrix below; every run below is a full gate with the
matrix (all nine probes, `app_matrix=true`) plus the compiler gate.

### Results

**F-Droid apps that pass every pass (CPU and GPU WARP) on both hosts:
10 of 50 before (run 49181225572), 24 of 50 after (run
49278704350 at 33be2e6).** Along the way: 11 (49233299806, c9e1e4f),
16 (49236705704, 36c98a6), 16 (49243540840, 92b0358), 24 (49247466544,
fd4dfe1), 23 (49257037738, 8bff7c0, main merged). Meshtastic and MuPDF
viewer have no x86_64 code and load none at start; MuPDF viewer
failed a pass in five of these six runs.

| App | Run 49181225572 | Run 49278704350 | First failure now |
|---|---|---|---|
| Editor | pass | pass |  |
| Notally \| Minimalist Notes | crash-java | pass |  |
| Wikipedia | missing-service | pass |  |
| Material Files | crash-java | missing-syscall | native fault after unimplemented system calls: getxattr(191), statfs(137) |
| Fossify File Manager | pass | pass |  |
| Meshtastic | abi-arm-only | pass |  |
| KISS Launcher | crash-java | missing-jni | java.lang.UnsatisfiedLinkError: No implementation found for java.io.FileDescriptor libcore.io.Linux.memfd_create(java.lang.String, int) (tried Java... |
| Olauncher | other/crash-java | crash-java | java.util.NoSuchElementException |
| Fossify Launcher Beta | crash-java | blank-window | the window showed 1 colours |
| HeliBoard | missing-jni | pass |  |
| Simple Keyboard | pass | pass |  |
| FlorisBoard | missing-ndk-library | pass |  |
| VLC | missing-ndk-library | missing-ndk-library | needs the Android system library libEGL.so (not provided yet) |
| Auxio | missing-service | missing-service | java.lang.RuntimeException: Unable to create service org.oxycblt.auxio.AuxioService: java.lang.NullPointerException: Attempt to invoke interface me... |
| Just (Video) Player | crash-java | crash-java | java.io.FileNotFoundException: /data/user/0/com.brouken.player/files/positions: open failed: ENOENT (No such file or directory) |
| NewPipe | missing-service | pass |  |
| Transistor - Simple Radio App | missing-service | missing-service | java.lang.RuntimeException: Unable to create service org.y20k.transistor.PlayerService: java.lang.NullPointerException: Attempt to invoke interface... |
| Open Camera | missing-jni | missing-jni | java.lang.UnsatisfiedLinkError: No implementation found for int android.hardware.Camera._getNumberOfCameras(android.os.Parcel, int) (tried Java_and... |
| Fossify Gallery | crash-java | pass |  |
| Aves Libre | missing-ndk-library | missing-ndk-library | needs the Android system library libEGL.so (not provided yet) |
| Organic Maps・Offline Map & GPS | missing-ndk-library | missing-ndk-library | needs the Android system library libEGL.so (not provided yet) |
| OsmAnd~ | unsupported-feature | missing-ndk-library | needs the Android system library libstdc++.so (not provided yet) |
| FOSS Browser | unsupported-feature | unsupported-feature | java.lang.RuntimeException: Unable to resume activity {de.baumann.browser/de.baumann.browser.activity.BrowserActivity}: java.lang.UnsupportedOperat... |
| Privacy Browser | blank-window/unsupported-feature | unsupported-feature | java.lang.UnsupportedOperationException: This method is not supported by the current version of the framework and the current WebView APK |
| Feeder | pass | pass |  |
| Read You | missing-service | crash-java | java.lang.IllegalArgumentException: Must provide Qz or Jz. |
| AntennaPod - Podcast Player | crash-java | pass |  |
| KeePassDX Passkey Vault | pass | pass |  |
| Aegis Authenticator | pass | pass |  |
| Calculator++ | unsupported-feature | pass |  |
| Fossify Calculator Beta | pass | pass |  |
| Conversations | missing-service | pass |  |
| Element Classic | missing-ndk-library | missing-jni | java.lang.RuntimeException: Unable to get provider androidx.startup.InitializationProvider: androidx.startup.StartupException: java.lang.Unsatisfie... |
| Delta Chat | missing-service | missing-jni | java.lang.UnsatisfiedLinkError: No implementation found for void android.opengl.EGL14._nativeClassInit() (tried Java_android_opengl_EGL14__1nativeC... |
| Shattered Pixel Dungeon | missing-ndk-library | missing-ndk-library | needs the Android system library libstdc++.so (not provided yet) |
| Mindustry | missing-ndk-library | missing-ndk-library | needs the Android system library libOpenSLES.so (not provided yet) |
| Unciv | missing-ndk-library | missing-ndk-library | needs the Android system library libstdc++.so (not provided yet) |
| Luanti | missing-ndk-library | missing-ndk-library | needs the Android system library libOpenSLES.so (not provided yet) |
| Librera Reader | missing-service | crash-java | java.lang.RuntimeException: Unable to create application com.foobnix.LibreraApp: java.lang.NullPointerException: Attempt to invoke virtual method '... |
| MuPDF viewer | pass | pass |  |
| Termux | missing-jni | timeout | no app window within 150 s |
| ConnectBot | unsupported-feature | missing-service | java.lang.RuntimeException: Unable to create service org.connectbot.service.TerminalManager: java.lang.NullPointerException: Attempt to invoke virt... |
| Fossify Clock Beta | pass | pass |  |
| Tasks.org: Open-source To-Do Lists & Reminders | missing-service | pass |  |
| Etar - OpenSource Calendar | crash-java | pass |  |
| Loop Habit Tracker | unsupported-feature | pass |  |
| Binary Eye | timeout | timeout | no app window within 150 s |
| URLCheck | pass | pass |  |
| K-9 Mail | crash-java/missing-service | pass |  |
| SimpleX Chat | abi-arm-only | abi-arm-only | the APK has native code only for arm64-v8a; x86_64 needs a native build or binary translation |
| WhatsApp (official APK, CI comparison only) | missing-jni | missing-jni | java.lang.UnsatisfiedLinkError: No implementation found for int sun.nio.ch.FileDispatcherImpl.pread0(java.io.FileDescriptor, long, int, long) (trie... |

Failure classes (apps), before → after: crash-java 9 → 4, missing-service 9 → 3, missing-ndk-library 9 → 8, unsupported-feature 5 → 2, missing-jni 4 → 5, abi-arm-only 2 → 1, other 1 → 0, blank-window 1 → 1, timeout 1 → 2, missing-syscall 0 → 1.

### Fixes, by apps unblocked

1. **framework-connectivity JNI** (Wikipedia, Read You, Delta Chat, Tasks,
   Librera; the connectivity service could not be published without it,
   run 49169219781). The original `framework/jni/android_net_NetworkUtils.cpp`
   and `onload.cpp` of the Connectivity module (android-16.0.0_r1, 627eb3c,
   pinned with the library's `Android.bp` in
   `art/framework/connectivity-inputs.lock.json`) are built by
   `scripts/connectivity-windows-build.py` into
   `libframework-connectivity-jni.so` beside the engine (a PE DLL exporting
   only JNI_OnLoad, as libjavacrypto), with
   `art/framework/windows-connectivity-jni.patch` (MAKE_JNI_NATIVE_METHOD for
   the 16 natives; `bindProcessToNetworkForHostResolution` takes the one
   argument its Java method passes) and stand-in headers with the original
   names for the Linux, bionic, NDK multinetwork, DnsProxyd and bpf headers
   (`art/framework/windows/connectivity`). `connectivity_host.cpp` answers as
   libandroid's multinetwork API and netd do for a process to which no
   network is published: binding to the default succeeds, to another network
   ENONET; raw resolver queries ENOSYS; socket filters, TCP repair and socket
   cookies ENOPROTOOPT (Linux errnos). HostConnectivityManager is registered
   again. Wikipedia and Tasks pass; Read You, Delta Chat and Librera got past it
   to later failures (below).
2. **Asset file descriptors** (OsmAnd, ConnectBot, Calculator++, Loop; also
   Just Player's fonts). `AssetManager.openFd/openNonAssetFd` keep the
   original flow (androidfw's `Asset::openFileDescriptor`, now opening the
   APK by name with `base::utf8::open` so guest paths resolve); the C runtime
   descriptor's file becomes a read-only descriptor of libcore's own table
   (`AndroDosGuestAdoptReadOnlyFile`, owned_files.cpp), so FileInputStream and
   FileChannel.map read it. Calculator++ and Loop pass.
3. **libandroid.so** (FlorisBoard, Aves, Organic Maps, Element). The whole
   original `frameworks/base/native/android` is not feasible here (libbinder,
   libgui, libinput, sensor and thermal services, a native Looper). The
   engine provides libandroid.so in both C library modes: the original
   `native/android/asset_manager.cpp` compiled into the resource module
   (AAssetManager_fromJava, _open, _openDir, AAssetDir_*, AAsset_read, _seek,
   _seek64, _close, _getBuffer, _getLength(64), _getRemainingLength(64),
   _isAllocated) behind System V forwarders, ALooper_forThread NULL (no native
   Looper on AndroDos threads), every other function the loud stub. The
   imports of the four apps are listed in art/windows/NDK-HOST.md
   ("libandroid.so"). FlorisBoard passes; Aves and Organic Maps now stop on
   libEGL.so, Element on EGL14's JNI. `libjnigraphics.so` the same way
   (AndroidBitmap_getInfo, _lockPixels, _unlockPixels, Librera's libraries).
4. **Permission and role requests, thermalservice, launcherapps and more
   services** (host services, measured in the matrix):
   - Permission and role requests (Fossify Gallery, Etar, Fossify Launcher,
     Read You): answered by the host with its policy, as the permission
     controller's own process answers (no activity runs in the app's
     process: Material Files requires its own base class for every
     activity); the result reaches onRequestPermissionsResult.
   - thermalservice (a PowerManager needs it with power: Conversations,
     K-9 Mail), launcherapps (KISS, Olauncher), user profiles,
     batterystats and batteryproperties (NewPipe), account (Wikipedia, Tasks),
     deviceidle (Etar), wallpaper (Read You), input method lists (HeliBoard),
     the media module's service manager (Auxio, Transistor, Just Player).
   - The package manager now reports a component without android:process in
     the application's process (the parser leaves it null). Before, no app
     ever installed its content providers: androidx.startup never ran
     (Notally and AntennaPod's WorkManager, Tasks' Compose resources).
   - libcore and framework natives: FileKey.init and FileChannel locks over
     LockFileEx (ConnectBot, WhatsApp), Linux.lstat (Termux),
     SystemSensorManager with no sensors (HeliBoard, Open Camera), SELinux
     disabled (Termux), IOUtil's descriptor natives (WhatsApp).
5. **Harness parse error** (Olauncher, windows-2022). The engine writes
   ANDRODOS_FRAME_STATS and ANDRODOS_FRAME_STAGES each with one WriteFile, so
   another thread's output cannot land inside them; a malformed report line
   is a named RuntimeError of the run's GPU checks (app-windows-run.py), not
   a harness exception, so the run is classified by its first failure.
   Olauncher is now crash-java (NoSuchElementException).

### Regression list

Filled by the three-run rule with real results: Editor, Fossify File
Manager, Simple Keyboard, Feeder, Aegis, Calculator++, Fossify Calculator,
Fossify Clock, Loop Habit Tracker, URLCheck (ten apps; each passed every pass
on both hosts in at least three matrix runs: 49151414925, 49181225572,
49233299806, 49236705704, 49243540840, 49247466544, 49257037738, and in the
app-regression job). KeePassDX met the rule but is not added: its
windows-2025 GPU pass read one frame back (`readback=1 fallback=1`, the
shared-frame check) in matrix run 49243540840 and in the regression job of
49257037738; it animates without pause in that pass (about 10,800 frames in
195 s on WARP, as in every run since the baseline). The check is unchanged.
MuPDF viewer (no x86_64 code) failed a pass in five of the six runs and is not added.

### What remains, by apps blocked (run 49278704350)

- **missing-ndk-library (8):** libEGL.so (VLC, Aves, Organic Maps), libstdc++.so
  in original-libc mode (OsmAnd, now past its asset descriptor; Shattered
  Pixel Dungeon, Unciv), libOpenSLES.so (Mindustry, Luanti).
- **missing-jni (5):** android.opengl.EGL14 (Delta Chat's WebRTC, Element's
  initializer), Linux.memfd_create (KISS), android.hardware.Camera (Open
  Camera), FileDispatcherImpl.pread0 (WhatsApp, now past FileKey and IOUtil).
- **crash-java (4):** Olauncher (NoSuchElementException), Just Player (the
  classifier names a handled FileNotFoundException; the app stops later),
  Read You ("Must provide Qz or Jz", its own check), Librera (null string in
  LibreraApp.onCreate).
- **missing-service (3):** media_session (Auxio, Transistor: MediaSessionManager
  now exists, its service does not), wifi (ConnectBot; WifiManager also needs
  FEATURE_WIFI, which the host does not report).
- **unsupported-feature (2):** WebView methods the provider does not implement
  (FOSS Browser, Privacy Browser). **timeout (2):** Termux, Binary Eye (no
  window in 150 s). **missing-syscall (1, partial):** Material Files
  (getxattr, statfs from its own Linux file provider). **blank-window (1):**
  Fossify Launcher (a launcher with no other app to show). **abi-arm-only
  (1):** SimpleX Chat (Meshtastic and MuPDF viewer start without loading
  native code; MuPDF viewer's GPU pass is not stable).

## M3 app matrix (merged 14 December 2026 at 42c4f92)

Added 13 December 2026 (branch `ccr-c55602af-jrd5ji-appmatrix`). The owner's
list: 50 apps from F-Droid, and WhatsApp, Waze and the Israeli bank apps.

### The 50 F-Droid apps and how they are pinned

`art/framework/app-matrix.lock.json` pins each app by package, version code,
F-Droid URL (with F-Droid's archive and one mirror for the same file), size,
SHA-256, signing certificate SHA-256 and packaged native ABIs. The pins come
from F-Droid's signed index: `entry.jar` verified against F-Droid's repository
certificate (`43238d51…ccab`), its signed manifest digest equal to
`entry.json`'s, and `entry.json` naming `index-v2.json` by SHA-256. Every APK
was then fetched and verified with apksig (v2 or v3 signature valid, signer
equal to the index's, `lib/` ABIs equal to the index's `nativecode`). Where
F-Droid builds one APK per ABI, the x86_64 build is pinned.

In CI, `scripts/app-matrix-fetch.py` fetches every APK from f-droid.org on
Linux and verifies it again with the Android SDK's apksigner against the
pinned signer; the Windows jobs fetch the same files and accept only the
SHA-256 the Linux job verified. No APK is committed, uploaded or shipped.

ABI classes: 34 apps ship x86_64 native code, 13 are Java only, and 3 cannot
run without binary translation and are kept in the matrix as that class:
Meshtastic and SimpleX Chat (arm only), MuPDF viewer (x86 and ARM, no x86_64).

| # | App | Package | Version (code) | ABI | Area |
|---|---|---|---|---|---|
| 1 | Editor | `org.billthefarmer.editor` | 1.98 (198) | java | text editor (files, SAF, preferences) |
| 2 | Notally \| Minimalist Notes | `com.omgodse.notally` | 6.2 (57) | java | notes (Room/SQLite, Material UI) |
| 3 | Wikipedia | `org.wikipedia` | r/50622-r-2026-12-02 (50622) | x86_64 | encyclopedia (WebView, network, SQLite, Compose) |
| 4 | Material Files | `me.zhanghai.android.files` | 1.7.5 (40) | x86_64 | file manager (storage, content providers, native libc++) |
| 5 | Fossify File Manager | `org.fossify.filemanager` | 1.6.5 (17) | x86_64 | file manager (storage permissions dialogs) |
| 6 | Meshtastic | `com.geeksville.mesh` | 2.8.3 (29322724) fdroid (29322724) | arm-only | mesh radio messenger (Bluetooth, services, notifications) |
| 7 | KISS Launcher | `fr.neamar.kiss` | 3.30.0 (230) | java | launcher (package queries, home intent, app search) |
| 8 | Olauncher | `app.olauncher` | v6.10.27 (114) | java | launcher (home screen, app list, gestures) |
| 9 | Fossify Launcher Beta | `org.fossify.home` | 1.10.0 (16) | x86_64 | launcher (home screen, widgets host) |
| 10 | HeliBoard | `helium314.keyboard` | 4.2 (4201) | x86_64 | keyboard IME (settings activity, native dictionary) |
| 11 | Simple Keyboard | `rkr.simplekeyboard.inputmethod` | 6.9 (150) | java | keyboard IME (settings activity, Java) |
| 12 | FlorisBoard | `dev.patrickgold.florisboard` | 0.5.2 (117) | x86_64 | keyboard IME (Compose settings, native) |
| 13 | VLC | `org.videolan.vlc` | 3.7.2 (13070208) | x86_64 | media player audio/video (libVLC native, media session) |
| 14 | Auxio | `org.oxycblt.auxio` | 4.1.5 (75) | x86_64 | music player (Media3, media session, content providers) |
| 15 | Just (Video) Player | `com.brouken.player` | 0.217 (2172) | x86_64 | video player (ExoPlayer/Media3, ffmpeg native) |
| 16 | NewPipe | `org.schabi.newpipe` | 0.29.3 (1017) | x86_64 | video client (network, ExoPlayer, services) |
| 17 | Transistor - Simple Radio App | `org.y20k.transistor` | 4.3.11 (118) | java | radio player (Media3 service, notifications, network) |
| 18 | Open Camera | `net.sourceforge.opencamera` | 1.57 (97) | java | camera (Camera2, permissions) |
| 19 | Fossify Gallery | `org.fossify.gallery` | 1.14.3 (50) | x86_64 | gallery (MediaStore, image decoding, native) |
| 20 | Aves Libre | `deckers.thibault.aves.libre` | 1.15.14 (18804) | x86_64 | gallery (Flutter engine, native) |
| 21 | Organic Maps・Offline Map & GPS | `app.organicmaps` | 2026.12.02-5-FDroid (26120205) | x86_64 | maps (native C++ engine, OpenGL ES, location) |
| 22 | OsmAnd~ | `net.osmand.plus` | 5.5.3 (550302) | x86_64 | maps (native rendering, OpenGL, location, services) |
| 23 | FOSS Browser | `de.baumann.browser` | 25.2 (162) | java | browser (WebView) |
| 24 | Privacy Browser | `com.stoutner.privacybrowser.standard` | 3.20.1 (81) | java | browser (WebView, settings-heavy) |
| 25 | Feeder | `com.nononsenseapps.feeder` | 2.25.0 (4191) | x86_64 | RSS reader (network, Room/SQLite, WorkManager) |
| 26 | Read You | `me.ash.reader` | 0.16.2 (47) | x86_64 | RSS reader (Compose, network, SQLite) |
| 27 | AntennaPod - Podcast Player | `de.danoeh.antennapod` | 3.13.0 (3130095) | x86_64 | podcast player (network, SQLite, Media3 service, alarms) |
| 28 | KeePassDX Passkey Vault | `com.kunzisoft.keepass.libre` | 4.6.0 (46001) | x86_64 | password manager (native crypto, autofill service, SAF) |
| 29 | Aegis Authenticator | `com.beemdevelopment.aegis` | 3.4.3 (82) | x86_64 | 2FA authenticator (AndroidKeyStore, biometrics, native) |
| 30 | Calculator++ | `org.solovyev.android.calculator` | 2.3.3 (161) | java | calculator (preferences, floating window) |
| 31 | Fossify Calculator Beta | `org.fossify.math` | 1.4.0 (10) | x86_64 | calculator and converter |
| 32 | Conversations | `eu.siacs.conversations` | 2.21.5+free (4218803) | x86_64 | XMPP chat (network, foreground service, notifications, WebRTC native) |
| 33 | Element Classic | `im.vector.app` | 1.6.62 (40106624) | x86_64 | Matrix chat Element (network, services, notifications, native olm/webrtc) |
| 34 | Delta Chat | `com.b44t.messenger` | 2.69.0 (7614) | x86_64 | email chat Delta Chat (Rust core native, services, notifications) |
| 35 | Shattered Pixel Dungeon | `com.shatteredpixel.shatteredpixeldungeon` | 4.0.3 (932) | x86_64 | game (libGDX native, OpenGL ES) |
| 36 | Mindustry | `io.anuke.mindustry` | 8-fdroid-160.8 (1116) | x86_64 | game (libGDX native, OpenGL ES) |
| 37 | Unciv | `com.unciv.app` | 5.0.6 (1291) | x86_64 | game (libGDX native, OpenGL ES) |
| 38 | Luanti | `net.minetest.minetest` | 5.18.1 (5180001) | x86_64 | game Luanti (C++ native, OpenGL ES, NativeActivity) |
| 39 | Librera Reader | `com.foobnix.pro.pdf.reader` | 10.2.31-fdroid (7827) | x86_64 | PDF/e-book reader (MuPDF native) |
| 40 | MuPDF viewer | `com.artifex.mupdf.viewer.app` | 1.28.5a (270) | no-x86_64 | PDF reader (MuPDF native) |
| 41 | Termux | `com.termux` | 0.119.0-beta.3 (1022) | x86_64 | terminal emulator (native, process spawning, services) |
| 42 | ConnectBot | `org.connectbot` | 1.11.3-oss (11103000) | x86_64 | SSH terminal (network, native, services) |
| 43 | Fossify Clock Beta | `org.fossify.clock` | 1.6.0 (10) | x86_64 | clock (alarms, timers, notifications, services) |
| 44 | Tasks.org: Open-source To-Do Lists & Reminders | `org.tasks` | 15.14.2 (151414) | x86_64 | tasks (alarms, notifications, WorkManager, content providers) |
| 45 | Etar - OpenSource Calendar | `ws.xsoh.etar` | 1.0.58 (58) | java | calendar (Calendar content provider, permissions) |
| 46 | Loop Habit Tracker | `org.isoron.uhabits` | 2.3.2 (20302) | java | habit tracker (alarms, notifications, widgets, SQLite) |
| 47 | Binary Eye | `de.markusfisch.android.binaryeye` | 1.76.1 (184) | x86_64 | barcode scanner (camera, native zxing-cpp, share intents) |
| 48 | URLCheck | `com.trianguloy.urlchecker` | 3.5 (47) | java | URL checker (share and view intents, settings) |
| 49 | K-9 Mail | `com.fsck.k9` | 26.0 (39048) | x86_64 | email (accounts, services, content providers, notifications) |
| 50 | SimpleX Chat | `chat.simplex.app` | 7.1.6 (402) | arm-only | SimpleX chat (Compose, Haskell native core) |

### Smoke scenario (`scripts/app-matrix-run.py`)

Every app, in a CPU-drawing pass and a GPU pass (HWUI over ANGLE WARP), on
windows-2022 and windows-2025, over a fresh AppContainer profile and data
directory, through run-app and the same `run()` and checks as the gate's real
apps (`scripts/app-windows-run.py`, unchanged):
- launch; the app's window within 150 s, its first frame
  (`ANDRODOS_FIRST_FRAME` after `ANDRODOS_CLOCKS`) within 60 s;
- the window drawn (more than two colours once the content settled);
- a click in the middle of the window and a key press (down arrow), each
  dispatched to the app's input channel;
- closed by its window (WM_CLOSE); the engine reports the activity ran and
  closed inside the AppContainer, exit 0, no native fault;
- the app's paths and environment are the guest's (`require_guest_paths`,
  `require_guest_environment_line`).
No network is granted (no `--internet`). An app whose WebView starts passes
only if its job widened for the Microsoft-signed WebView2 runtime alone.

Each failed pass is classified by its first failure
(`scripts/app-matrix-classify.py`): abi-arm-only, gms-required,
missing-service, missing-jni, missing-ndk-library, native-loader,
missing-syscall, crash-native, crash-java, no-launcher, timeout, blank-window,
input, guest-environment, gpu-path, jit, other, infrastructure.

How to run: the gate workflow `art-dex-windows.yml` with `app_matrix=true`
(with `app_probe` and `canvas_probe`). The matrix runs in its own jobs
(`.github/workflows/app-matrix-windows.yml`: five shards per host) beside the
gate's windows job and produces the `app-matrix-report` artifact
(`app-matrix.json`, `app-matrix.md`) and the job summary. It is a report, not
a gate. Apps that pass every pass on both hosts in three matrix runs join the
lock's `regression` list, which the `app-regression` job runs as a required
check whenever `app_probe` runs.

### Results

Two full matrix runs, both hosts, every app in a CPU pass and a GPU (WARP)
pass (all ten shards and the report job green; gate and compiler green in the
same run): the **baseline** 49151414925 at 5af5e62 (shortcut, clipboard and
textservices services already in), and **after the fixes** 49181225572 at
146cf45. No app is accepted for M3 by this matrix: it is a report.

**After the fixes (run 49181225572): 10 of 50 F-Droid apps pass every pass on
both hosts** (baseline: 6). Passing: Editor, Fossify File Manager, Simple
Keyboard, Feeder, KeePassDX, Aegis, Fossify Calculator, MuPDF viewer, Fossify
Clock, URLCheck. MuPDF viewer has no x86_64 library but loads none at start;
it failed the GPU pass on windows-2025 in the baseline, so it is not reliable
yet. Every pass of an app had the same result on both hosts in the final run.

| App | Version | ABI | win2022 CPU | win2022 GPU | win2025 CPU | win2025 GPU | Failure class | First failure |
|---|---|---|---|---|---|---|---|---|
| Editor (`org.billthefarmer.editor`) | 1.98 (198) | java | pass | pass | pass | pass | — |  |
| Notally \| Minimalist Notes (`com.omgodse.notally`) | 6.2 (57) | java | FAIL | FAIL | FAIL | FAIL | crash-java | java.lang.RuntimeException: Unable to create application com.omgodse.notally.NotallyApplication: java.lang.IllegalStateException: WorkManage |
| Wikipedia (`org.wikipedia`) | r/50622-r-2026-12-02 (50622) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-service | java.lang.RuntimeException: Unable to create application org.wikipedia.WikipediaApp: java.lang.NullPointerException: Attempt to invoke virtu |
| Material Files (`me.zhanghai.android.files`) | 1.7.5 (40) | x86_64 | FAIL | FAIL | FAIL | FAIL | crash-java | java.lang.ExceptionInInitializerError |
| Fossify File Manager (`org.fossify.filemanager`) | 1.6.5 (17) | x86_64 | pass | pass | pass | pass | — |  |
| Meshtastic (`com.geeksville.mesh`) | 2.8.3 (29322724) fdroid (29322724) | arm-only | FAIL | FAIL | FAIL | FAIL | abi-arm-only | the APK has native code only for arm64-v8a,armeabi-v7a; x86_64 needs a native build or binary translation |
| KISS Launcher (`fr.neamar.kiss`) | 3.30.0 (230) | java | FAIL | FAIL | FAIL | FAIL | crash-java | java.lang.RuntimeException: Unable to start activity ComponentInfo{fr.neamar.kiss/fr.neamar.kiss.MainActivity}: android.view.InflateExceptio |
| Olauncher (`app.olauncher`) | v6.10.27 (114) | java | FAIL | FAIL | FAIL | FAIL | other | harness: ValueError: not enough values to unpack (expected 2, got 1) |
| Fossify Launcher Beta (`org.fossify.home`) | 1.10.0 (16) | x86_64 | FAIL | FAIL | FAIL | FAIL | crash-java | java.lang.RuntimeException: Unable to start activity ComponentInfo{org.fossify.home/org.fossify.home.activities.MainActivity}: android.conte |
| HeliBoard (`helium314.keyboard`) | 4.2 (4201) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-jni | java.lang.UnsatisfiedLinkError: No implementation found for void android.hardware.SystemSensorManager.nativeClassInit() (tried Java_android_ |
| Simple Keyboard (`rkr.simplekeyboard.inputmethod`) | 6.9 (150) | java | pass | pass | pass | pass | — |  |
| FlorisBoard (`dev.patrickgold.florisboard`) | 0.5.2 (117) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-ndk-library | needs the Android system library libandroid.so (not provided yet) |
| VLC (`org.videolan.vlc`) | 3.7.2 (13070208) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-ndk-library | needs the Android system library libEGL.so (not provided yet) |
| Auxio (`org.oxycblt.auxio`) | 4.1.5 (75) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-service | java.lang.RuntimeException: Unable to create service org.oxycblt.auxio.AuxioService: java.lang.NullPointerException: Attempt to invoke virtu |
| Just (Video) Player (`com.brouken.player`) | 0.217 (2172) | x86_64 | FAIL | FAIL | FAIL | FAIL | crash-java | java.lang.RuntimeException: Unable to start activity ComponentInfo{com.brouken.player/com.brouken.player.PlayerActivity}: android.view.Infla |
| NewPipe (`org.schabi.newpipe`) | 0.29.3 (1017) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-service | java.lang.RuntimeException: Unable to start activity ComponentInfo{org.schabi.newpipe/org.schabi.newpipe.MainActivity}: java.lang.NullPointe |
| Transistor - Simple Radio App (`org.y20k.transistor`) | 4.3.11 (118) | java | FAIL | FAIL | FAIL | FAIL | missing-service | java.lang.RuntimeException: Unable to create service org.y20k.transistor.PlayerService: java.lang.NullPointerException: Attempt to invoke vi |
| Open Camera (`net.sourceforge.opencamera`) | 1.57 (97) | java | FAIL | FAIL | FAIL | FAIL | missing-jni | java.lang.UnsatisfiedLinkError: No implementation found for void android.hardware.SystemSensorManager.nativeClassInit() (tried Java_android_ |
| Fossify Gallery (`org.fossify.gallery`) | 1.14.3 (50) | x86_64 | FAIL | FAIL | FAIL | FAIL | crash-java | java.lang.RuntimeException: Unable to start activity ComponentInfo{org.fossify.gallery/org.fossify.gallery.activities.MainActivity}: android |
| Aves Libre (`deckers.thibault.aves.libre`) | 1.15.14 (18804) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-ndk-library | needs the Android system library libandroid.so (not provided yet) |
| Organic Maps・Offline Map & GPS (`app.organicmaps`) | 2026.12.02-5-FDroid (26120205) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-ndk-library | needs the Android system library libandroid.so (not provided yet) |
| OsmAnd~ (`net.osmand.plus`) | 5.5.3 (550302) | x86_64 | FAIL | FAIL | FAIL | FAIL | unsupported-feature | java.lang.RuntimeException: Unable to create application net.osmand.plus.OsmandApplication: java.lang.UnsupportedOperationException: Asset f |
| FOSS Browser (`de.baumann.browser`) | 25.2 (162) | java | FAIL | FAIL | FAIL | FAIL | unsupported-feature | java.lang.RuntimeException: Unable to resume activity {de.baumann.browser/de.baumann.browser.activity.BrowserActivity}: java.lang.Unsupporte |
| Privacy Browser (`com.stoutner.privacybrowser.standard`) | 3.20.1 (81) | java | FAIL | FAIL | FAIL | FAIL | blank-window | the window showed None colours |
| Feeder (`com.nononsenseapps.feeder`) | 2.25.0 (4191) | x86_64 | pass | pass | pass | pass | — |  |
| Read You (`me.ash.reader`) | 0.16.2 (47) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-service | java.lang.RuntimeException: Unable to create application me.ash.reader.infrastructure.android.AndroidApp: java.lang.NullPointerException: nu |
| AntennaPod - Podcast Player (`de.danoeh.antennapod`) | 3.13.0 (3130095) | x86_64 | FAIL | FAIL | FAIL | FAIL | crash-java | java.lang.RuntimeException: Unable to start activity ComponentInfo{de.danoeh.antennapod/de.danoeh.antennapod.activity.MainActivity}: java.la |
| KeePassDX Passkey Vault (`com.kunzisoft.keepass.libre`) | 4.6.0 (46001) | x86_64 | pass | pass | pass | pass | — |  |
| Aegis Authenticator (`com.beemdevelopment.aegis`) | 3.4.3 (82) | x86_64 | pass | pass | pass | pass | — |  |
| Calculator++ (`org.solovyev.android.calculator`) | 2.3.3 (161) | java | FAIL | FAIL | FAIL | FAIL | unsupported-feature | java.lang.RuntimeException: Unable to start activity ComponentInfo{org.solovyev.android.calculator/org.solovyev.android.calculator.Calculato |
| Fossify Calculator Beta (`org.fossify.math`) | 1.4.0 (10) | x86_64 | pass | pass | pass | pass | — |  |
| Conversations (`eu.siacs.conversations`) | 2.21.5+free (4218803) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-service | java.lang.RuntimeException: Unable to create service eu.siacs.conversations.services.XmppConnectionService: java.lang.NullPointerException:  |
| Element Classic (`im.vector.app`) | 1.6.62 (40106624) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-ndk-library | needs the Android system library libandroid.so (not provided yet) |
| Delta Chat (`com.b44t.messenger`) | 2.69.0 (7614) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-service | java.lang.RuntimeException: Unable to create application org.thoughtcrime.securesms.ApplicationContext: java.lang.NullPointerException: Atte |
| Shattered Pixel Dungeon (`com.shatteredpixel.shatteredpixeldungeon`) | 4.0.3 (932) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-ndk-library | needs the Android system library libstdc++.so (not provided yet) |
| Mindustry (`io.anuke.mindustry`) | 8-fdroid-160.8 (1116) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-ndk-library | needs the Android system library libOpenSLES.so (not provided yet) |
| Unciv (`com.unciv.app`) | 5.0.6 (1291) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-ndk-library | needs the Android system library libstdc++.so (not provided yet) |
| Luanti (`net.minetest.minetest`) | 5.18.1 (5180001) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-ndk-library | needs the Android system library libOpenSLES.so (not provided yet) |
| Librera Reader (`com.foobnix.pro.pdf.reader`) | 10.2.31-fdroid (7827) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-service | java.lang.RuntimeException: Unable to create application com.foobnix.LibreraApp: java.lang.NullPointerException: Attempt to invoke virtual m |
| MuPDF viewer (`com.artifex.mupdf.viewer.app`) | 1.28.5a (270) | no-x86_64 | pass | pass | pass | pass | — |  |
| Termux (`com.termux`) | 0.119.0-beta.3 (1022) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-jni | java.lang.UnsatisfiedLinkError: No implementation found for android.system.StructStat libcore.io.Linux.lstat(java.lang.String) (tried Java_l |
| ConnectBot (`org.connectbot`) | 1.11.3-oss (11103000) | x86_64 | FAIL | FAIL | FAIL | FAIL | unsupported-feature | Caused by: java.lang.UnsupportedOperationException: Asset file descriptors require the owned Windows libcore backend |
| Fossify Clock Beta (`org.fossify.clock`) | 1.6.0 (10) | x86_64 | pass | pass | pass | pass | — |  |
| Tasks.org: Open-source To-Do Lists & Reminders (`org.tasks`) | 15.14.2 (151414) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-service | java.lang.RuntimeException: Unable to create application org.tasks.TasksApplication: java.lang.NullPointerException: Attempt to invoke virtu |
| Etar - OpenSource Calendar (`ws.xsoh.etar`) | 1.0.58 (58) | java | FAIL | FAIL | FAIL | FAIL | crash-java | java.lang.RuntimeException: Unable to start activity ComponentInfo{ws.xsoh.etar/com.android.calendar.AllInOneActivity}: android.content.Acti |
| Loop Habit Tracker (`org.isoron.uhabits`) | 2.3.2 (20302) | java | FAIL | FAIL | FAIL | FAIL | unsupported-feature | java.lang.RuntimeException: Unable to start activity ComponentInfo{org.isoron.uhabits/org.isoron.uhabits.activities.habits.list.ListHabitsAc |
| Binary Eye (`de.markusfisch.android.binaryeye`) | 1.76.1 (184) | x86_64 | FAIL | FAIL | FAIL | FAIL | timeout | no app window within 150 s |
| URLCheck (`com.trianguloy.urlchecker`) | 3.5 (47) | java | pass | pass | pass | pass | — |  |
| K-9 Mail (`com.fsck.k9`) | 26.0 (39048) | x86_64 | FAIL | FAIL | FAIL | FAIL | crash-java | java.lang.RuntimeException: Unable to create application app.k9mail.K9App: io.ktor.http.URLDecodeException: Could not create instance for '[ |
| SimpleX Chat (`chat.simplex.app`) | 7.1.6 (402) | arm-only | FAIL | FAIL | FAIL | FAIL | abi-arm-only | the APK has native code only for arm64-v8a; x86_64 needs a native build or binary translation |
| WhatsApp (official APK, CI comparison only) (`com.whatsapp`) | 2.26.49.75 (264907516) | x86_64 | FAIL | FAIL | FAIL | FAIL | missing-jni | java.lang.UnsatisfiedLinkError: No implementation found for void sun.nio.ch.FileKey.init(java.io.FileDescriptor) (tried Java_sun_nio_ch_File |


#### Failure classes ranked by apps blocked

| Class | Baseline 49151414925 | After fixes 49181225572 |
|---|---|---|
| missing-service | 16 | 9 |
| missing-ndk-library | 9 | 9 |
| crash-java | 7 | 9 |
| unsupported-feature | 6 | 5 |
| missing-jni | 4 | 4 |
| abi-arm-only | 3 | 2 |
| blank-window / timeout / other | 0 | 3 |

Root causes behind the classes (from the logs' last `Caused by`, final run):
- **missing-service (9):** connectivity (Wikipedia, Read You, Delta Chat,
  Tasks, Librera; registering it makes the Framework load
  framework-connectivity-jni, which AndroDos does not have: see below);
  thermalservice behind PowerManager (Conversations, K-9 Mail);
  MediaServiceManager not initialised (Auxio, Transistor: MediaSessionManager);
  batterystats/BatteryManager (NewPipe).
- **missing-ndk-library (9):** libandroid.so (FlorisBoard, Aves, Organic
  Maps, Element), libEGL.so (VLC), libstdc++.so in original-libc mode
  (Shattered Pixel Dungeon, Unciv), libOpenSLES.so (Mindustry, Luanti).
- **crash-java (9):** the system permission dialog
  (`REQUEST_PERMISSIONS`: Fossify Gallery, Etar) and role dialog
  (`REQUEST_ROLE`: Fossify Launcher) have no activity; launcherapps (KISS,
  Olauncher); WorkManager not initialised (Notally, AntennaPod); Material
  Files' AppProvider never set its Application; a font resource could not be
  loaded (Just Player).
- **unsupported-feature (5):** asset file descriptors (OsmAnd, ConnectBot,
  Calculator++, Loop), a WebView method the provider does not implement
  (FOSS Browser).
- **missing-jni (4):** SystemSensorManager natives (HeliBoard, Open Camera),
  libcore `Linux.lstat` (Termux), `sun.nio.ch.FileKey.init` (WhatsApp).
- **abi-arm-only (2):** Meshtastic, SimpleX Chat (no x86_64 code; binary
  translation would be needed).
- Privacy Browser (blank window), Binary Eye (no window in 150 s), Olauncher
  (on windows-2022 the gate's frame-stage parser could not split the
  `ANDRODOS_FRAME_STAGES` line, which carried a NullPointerException after the
  app died before its first frame; on windows-2025 the launcherapps NPE).

#### Fixes made (host services, the original framework way) and their effect

Registered as AIDL services (`art/framework/host/java/com/androdos/host`):
shortcut (ShortcutService's limits, checks and default activity), clipboard,
textservices, jobscheduler (jobs kept pending then; they run since 23 December 2026), power,
appwidget, role, uimode, restrictions, device_policy; notification channels
kept and listed; `getAppTasks` returns an empty list. Effect: Simple
Keyboard, Aegis and URLCheck now pass on both hosts; Fossify Gallery, Etar,
Conversations, Fossify Launcher and Calculator++ get past their missing
service to the next failure. A connectivity service was tried (run
49169219781) and removed: with a non-null ConnectivityManager the Framework's
default-proxy lookup loads framework-connectivity-jni (NetworkUtils), and every
app failed at start. The gate's real apps (Markor, KeePassDroid, MetroVault,
Markor's GPU stress 5 of 5) pass on both hosts with the fixes.

Next fixes by apps unblocked: the permission and role dialogs (3), the
framework-connectivity JNI so connectivity can be published (5), libandroid.so
(4), thermalservice (2), MediaServiceManager initialisation (2), launcherapps
(2), libstdc++.so and libOpenSLES.so in original-libc mode (2 each), asset
file descriptors (4), sensor JNI (2).

#### Regression list

(Superseded: ten apps since the M3 app fixes above.) Empty. The rule (every pass on both hosts in three matrix runs) is not met
yet: Editor, Fossify File Manager, Feeder, KeePassDX, Fossify Calculator and
Fossify Clock passed everywhere in both matrix runs (two runs); Simple
Keyboard, Aegis and URLCheck in one. A third matrix run decides.


## Closed-source apps: WhatsApp, Waze, Israeli banks (merged 14 December 2026)

Sources: the official WhatsApp APK from whatsapp.com, analysed statically
(manifest, native libraries, strings in its dex files) on 13 December 2026 and
again by every matrix run (`app-matrix-fetch.py --whatsapp`); for Waze and the
banks, public information only. No APK was downloaded from an unofficial
mirror (APKMirror, APKPure and the like), and none is committed or shipped.
Waze and the bank apps are distributed only through Google Play, so CI cannot
fetch them lawfully; the owner can run the copy installed on his own phone with
`scripts/owner/owner-run-apk.ps1` (below), which reports the same facts for it.

The rules hold for every app here: AndroDos does not forge Play Integrity or
SafetyNet verdicts, does not spoof device attestation or another device's
identity, and does not hide what it is from root or emulator checks.

### WhatsApp (com.whatsapp 2.26.49.75, official APK, 174.6 MB)

| Area | What the APK shows | What AndroDos needs |
| --- | --- | --- |
| Signature | v1, v2 and v3 with v3.1 key rotation: lineage WhatsApp Inc. `3987d043…5d44` → WhatsApp LLC `fb920d38…a6c2` (pinned in the lock) | An installer that accepts a v3.1 rotation lineage (run-app takes the APK as is) |
| Native ABIs | `lib/{arm64-v8a,armeabi-v7a,x86,x86_64}`: `libs.so` (a superpack archive of the app's libraries, unpacked by `libsuperpack.so` at start), `libSecureComponent.so`, `libunwindstack_binary.so` | x86_64 is shipped: no binary translation needed. The unpacker and every unpacked library must load on the original libc.so (A4) |
| Push (FCM) | `com.google.firebase.messaging`, `com.google.android.c2dm.intent.RECEIVE`, `FirebaseInstanceIdReceiver` | Google Play services' FCM, or WhatsApp's own background connection, which it keeps on Android builds without Play services (more battery) |
| Google sign-in, Drive backup | `gms.auth.api.signin`, `backup.google.*` activities and services | Play services and a Google account; optional (local backup otherwise) |
| SMS Retriever | `gms.auth.api.phone` | Optional: the code can be typed by hand |
| Maps, location | `com.google.android.maps.v2.API_KEY`, `gms.location` (18 and 7 references) | Maps SDK and fused location from Play services for location sharing; optional for messaging |
| Play Integrity | `com/google/android/play/core/integrity` (27), `StandardIntegrityManager` (15) | A Play Integrity verdict comes only from Google Play services on a device Google certifies. AndroDos returns none and forges none |
| Key attestation | `setAttestationChallenge` (2), `KeyAttestation` (17) | AndroDos keys are software keys without an attestation chain (KEYSTORE-HOST.md); an app that requires attestation sees an unattested key |
| Root, emulator checks | strings `/system/xbin/su`, `Superuser.apk`, `test-keys`, `goldfish`, `Emulator` | Nothing to hide: AndroDos is not rooted; it does not pretend to be a phone |
| Other Google parts | ML Kit barcode and document scanner, Credential Manager (`credentials.playservices`), Play billing, install referrer, Wear, Android Auto, Nearby | Optional features; each needs Play services |
| Platform | 91 permissions: contacts, SMS, phone state, camera, microphone, Bluetooth, foreground services (location, microphone, phone call), accounts, 21 content providers | Contacts provider, telephony state, camera and microphone, AudioRecord, video MediaCodec, foreground services, notifications, network (`--internet`) |

What decides whether WhatsApp works on AndroDos: the platform services above
(our work), and WhatsApp's server accepting registration from a device without
a Play Integrity verdict. WhatsApp is widely used on Android builds without
Google Play services, so the second is plausible but is WhatsApp's decision
and can change; AndroDos must not forge a verdict to get it. The matrix runs
the official APK (offline) in CI: in both matrix runs it stopped before its
window on a missing libcore native (`sun.nio.ch.FileKey.init`, FileChannel
locking), on both hosts.

### Waze (com.waze; Google Play only)

Public information (not verified on the APK; the owner's script reports the
facts for the copy on his phone):
- Distributed as an app bundle: on a phone, `base.apk` plus split APKs per ABI
  and screen density. A phone holds the arm64 split; an x86_64 split exists
  only if Google Play serves one for x86_64 devices. Without x86_64 native code
  the app needs binary translation (class abi-arm-only).
- Waze's map and routing run in its own native code with OpenGL ES (A5 GPU
  path), location from GPS through Play services' fused location, sign-in
  with a Google account, push through FCM, Android Auto, speech for voice
  commands.
- What AndroDos needs: the x86_64 split (or translation), split APK install
  (available since 14 December 2026, see below), GLES through ANGLE, a location provider fed from Windows location, network,
  TextToSpeech, audio focus; Play services for sign-in, fused location and
  push (licensed only to Google-certified devices: a Google decision).
- Integrity: no public report of Waze requiring Play Integrity device
  verdicts; unknown until the owner's report.

### Israeli banks (Hapoalim, Leumi, Discount, Mizrahi-Tefahot, Pagi, and others)

Public information about this class of app (each bank differs; the owner's
script gives the facts per app):
- Google Play only, usually app bundles with split APKs.
- Commonly protected by runtime-protection SDKs that refuse rooted devices,
  emulators, hooking and debuggers; several check Play Integrity (or the
  retired SafetyNet) and bind the device with hardware-backed keys (key
  attestation) for biometric login and transaction signing; FCM for push and
  one-time codes; WebView for parts of the flows.
- What AndroDos needs: the x86_64 split or translation; Play services
  (a Google license); the bank's acceptance of the environment.

**Bank Hapoalim, 23 December 2026, owner's PC, beta 11:** it opens now (it ended by itself until beta 10: a missing
function of ours) and then shows its own screen, "Install the app again from the app store". Its button leads to Google
Play in the browser, after the engine's question, which cannot install into AndroDos. The likely reason, not proven: the
app asks where it was installed from. AndroDos answers what is so, that no store installed it
(`HostPackageManager.getInstallSourceInfo`). It will not name Google Play instead: that would get around the bank's
check. Other possible reasons: a changed copy of the APK, or no Play Integrity verdict. What can change it: Google's
licence for AndroDos, or the bank.

### Who decides

| App | Can work on AndroDos without a third party's decision? | Blocked by |
| --- | --- | --- |
| WhatsApp | Possibly, if WhatsApp keeps accepting devices without Play Integrity verdicts (as on Android builds without Play services); our platform work remains | WhatsApp's server policy; our services (contacts, media, calls) |
| Waze | Only partly: without Play services no Google sign-in, fused location or push | Google (Play services licence for certified devices); x86_64 split or translation |
| Bank apps that require a Play Integrity device verdict (MEETS_DEVICE_INTEGRITY) | No | Google: only a Google-certified device gets the verdict (the route Google used for Android on ChromeOS and Windows). Without certification, never |
| Bank apps that require MEETS_STRONG_INTEGRITY or hardware key attestation | No, not even with certification of a software environment | The verdict needs keys in secure hardware attested to Google's root; a Windows process has none. Only the bank can lift the requirement |
| Bank apps with emulator or root checks only | Depends on the SDK: AndroDos is neither rooted nor an emulator image, but it will not hide that it is not a phone | The bank (or its SDK vendor) |

### The owner's own APKs: `scripts/owner/owner-run-apk.ps1`

From the owner test bundle, under Windows PowerShell 5.1:

    powershell -ExecutionPolicy Bypass -File .\owner-run-apk.ps1 -Apk C:\path\base.apk
    powershell -ExecutionPolicy Bypass -File .\owner-run-apk.ps1 -Apk C:\path\folder-with-base-and-splits
    powershell -ExecutionPolicy Bypass -File .\owner-run-apk.ps1 -Apk C:\path\base.apk C:\path\split_config.x86_64.apk ...

It reads the package and version from the binary manifest, lists the native
ABIs (of `base.apk` and every split), the Google parts the manifest names and
the dex markers above (FCM, location, Maps, sign-in, SafetyNet, Play
Integrity, key attestation, root and emulator strings), runs the app with
run-app in its own AppContainer (no network unless `-Internet`): `base.apk`,
or `base.apk` with its split APKs installed together (below), and writes
`owner-apk-report.json`: the engine's proof, window and first frame times,
exception class names and code frames only (no message text: it can hold the
owner's data), services the app asked for that the host does not publish,
unimplemented system calls and native functions. It opens no network
connection and uploads nothing; the engine's full logs stay beside it. CI runs
it from the bundle on the pinned Markor APK, as the owner would, and checks
the report and that it holds no user name, computer name or path.

### Split APK install (merged at 7ec0839)

An app installed from Google Play is stored on the phone as `base.apk` plus
split APKs (density, language, ABI and feature splits). Since 14 December
2026 run-app installs such a set from a folder, or `base.apk` with `--split`
files, the way PackageManager does (art/framework/SPLIT-APK.md): the
original parsers check one package and versionCode, matching verified
signatures, unique split names and the splits the base requires; the splits'
resources (density and language), code (feature splits) and native
libraries (the ABI split) are the app's, and `ApplicationInfo.splitNames`,
`splitSourceDirs` and `splitPublicSourceDirs` are set. A set PackageManager
refuses is refused with its status and message, before any app code runs.
`owner-run-apk.ps1` passes the folder or the split files and reports the
splits installed (`installed_splits`) or the refusal (`install_refused`).
Evidence: the split APK gate (`windows-split-apk-results`, both hosts) and
the owner script on the split fixture (`owner-scripts`); run ids in
art/framework/SPLIT-APK.md and
[validation](validation/windows-split-apk-2026-12-14.json). For Waze and the
bank apps this removes the split install blocker; an x86_64 split (or
binary translation) and Play services remain.

## Earlier notes (3 December 2026)

> **Note (6 December 2026):** Markor 2026.10.0 from the table below has since been run by AndroDos and passes M2 on Windows 2022/2025 (runs 47676078972 and 47697993980, [evidence](validation/windows-markor-m2-requalified-2026-12-06.json)). Its APK is pinned in `art/framework/app-probes.lock.json`. No NewPipe or Nextcloud run is recorded. The owner's app priorities (banks, WhatsApp, Waze, Chrome; games last) are in [CODEX-HANDOFF.md](CODEX-HANDOFF.md). The rest of this document describes 3 December. Current state: [README](../README.en.md).

The product target is broad Android compatibility. A finite test matrix can
establish specific behaviors on specific builds; it cannot establish that every
APK works. The original signed Java fixture passed Windows qualification in
[47115983654](https://github.com/4pdara/androdos/actions/runs/47115983654).
Ordinary Activity/UI applications have not yet passed.

## Initial representative inputs

These are public upstream release assets inspected on 3 December 2026, pinned
in `docs/validation/compatibility-inputs.json`. They have **not** been installed
or executed by AndroDos, and this inspection has not authenticated their APK
signatures. Downloaded files are local research inputs, not release bundles.

| App | Version | Intended behavior | Packaged native ABI inspection |
| --- | --- | --- | --- |
| [Markor](https://github.com/gsantner/markor/releases/tag/v2026.10.0) | 2026.10.0 / 164 | Hebrew text/input, edit, save, reopen after process restart, document permissions | No native libraries under `lib/` |
| [NewPipe](https://github.com/TeamNewPipe/NewPipe/releases/tag/v0.29.3) | 0.29.3 | HTTPS, navigation, media decoding and playback | x86_64 variants for every packaged library name |
| [Nextcloud](https://github.com/nextcloud/android/releases/tag/35.1.0) | 35.1.0 generic | Account flow, HTTPS, file transfer, local persistence | x86_64 variants for every packaged library name |

The matrix also needs a signed Kotlin fixture, an ARM-only native APK, explicit
permission denial/revocation, app-to-app isolation, rotation/resize and repeated
launch/shutdown under memory pressure. Account tests need a controlled test
server/account. No private account or credential has been assumed.

All three inspected archives contain resource names differing only in case.
They must remain case-sensitive inside the APK; extracting all resources into
an ordinary Windows directory would lose information. The inspector reports
these pairs without extracting files. Runtime APK/resource access and any
native-library extraction must preserve Android naming and isolation.

## ARM-only native code on x64

`scripts/apk-abi-audit.py APK --output report.json` inspects ELF identification
and ABI directories with bounded ZIP reads. It reports incomplete x86_64
library-name coverage and ARM libraries without x86_64 variants. It never
claims execution, signature authenticity or application support. A missing
variant can be optional; a present variant still needs compatible dependencies,
JNI, TLS and OS services. Native payloads can also be loaded outside `lib/`.

Since 23 December 2026 the engine has an ARM translator
([ARM-TRANSLATION.md](ARM-TRANSLATION.md)): an app whose native code is
arm64-v8a only runs through it. 32-bit ARM code does not run. The matrix has
three kinds for it (`app-matrix-windows.yml`): `arm64`, the ARM-only apps that
must work (`art/framework/app-arm64.lock.json`); `arm64-all`, its other apps;
`arm64-compare`, the apps of the main list that have both ABIs, each by its
x86_64 and by its arm64 code. The results above are from before the translator.

## Google qualification

Required scenarios include account sign-in/sign-out and persistence, push
delivery with lifecycle/background transitions, Maps, authorized Play
installation/update and application-specific Play Integrity requirements.
None is currently implemented or qualified. The generic Nextcloud candidate
does not stand in for its Google Play flavor or prove Google services.

An authorized integration/distribution route for proprietary Google components
has not been established. Do not bundle them, impersonate a certified device
or report a fabricated Integrity result. Record the supported integration and
its actual behavior before making any Google compatibility claim. Framework,
UI, storage, networking and installer work can continue independently.

## Reported apps

`art/framework/app-reported.lock.json` pins the F-Droid apps the owner
reported as failing in beta 5 (22 December 2026): Webmini, Open Grind,
Match 3, Easter Eggs, Organic Maps, 2048 Open Fun Game and Mindustry. The
gate's `app_reported` input smoke-runs them with the matrix's scripts (CPU
and GPU passes, both hosts), as a report and not a gate; it never runs the
50 apps of the matrix. An app that still fails waits for the next report.

First run, 22 December 2026 (run 50963639760, the engine of `3f197e1` on the
build of `c374be5`; diagnostics, not release evidence):

| App | Windows Server 2022 | Windows Server 2025 | What the screenshots show |
| --- | --- | --- | --- |
| 2048 Open Fun Game | passed (CPU, GPU) | passed (CPU, GPU) | the board; a key moved it |
| Match 3 | passed | passed | the menu with its emoji; the click fell between buttons, so no game was played |
| Mindustry | passed | passed | the main menu; no level was played |
| Easter Eggs | passed | passed | the welcome dialog over the list |
| Organic Maps | passed | passed | the first download screen, in Hebrew; no map (no network in the run) |
| Webmini | ran, not usable | ran, not usable | its own "WebView is not supported" dialog |
| Open Grind | ended (callback got a Java null) | its own error page; CPU pass blank | no page |

The 2022 host has a WebView2 Runtime below the engine's minimum. Webmini and
Open Grind both ask AndroidX for DOCUMENT_START_SCRIPT, which the provider
lacked; it has it since `33b6e1c`, and since then the job updates the host's
runtime first and plays Match 3.

Later run, 22 December 2026 (run 50975080864, engine and build of `968a586`;
the report itself, both hosts, CPU and GPU passes): all seven apps pass the
smoke checks. What the screenshots show beyond the first run:

| App | Both hosts |
| --- | --- |
| Match 3 | level 1 opens, a tile is selected by a click; no match was played |
| Webmini | its WebView opens gemini.google.com; the job has no network, so the page itself was not seen |
| Open Grind | starts and shows its own page "Unexpected error"; not usable yet |

Run 50987100665 (full gate of `d68594c`, 22 December 2026): all seven pass on
both hosts, CPU and GPU. Open Grind now opens its own welcome page with "Get
started" (its Content-Security-Policy had blocked the provider's JavaScript
interface calls); signing in and anything after it were not tried.
