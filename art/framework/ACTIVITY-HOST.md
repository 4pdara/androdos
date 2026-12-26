# A1: in-process Activity host on Windows (design)

Status: step 1 (local Binder natives, `art/windows/java/framework_binder.cpp`)
and step 2 (host service manager, `art/framework/host/java`) passed on Windows
2022 and 2025 in run 47572906171 at 72147a7
(`docs/validation/windows-activity-host-binder-2026-12-05.json`). Steps 3-4 are implemented as a diagnostic
(`HostActivityLauncher`, `art/windows/java/framework_activity.cpp`): the
Windows tests run it with `ANDRODOS_ACTIVITY_HOST=1` and record its stages,
host-service calls and observed callbacks without requiring them. Step 5 is
design only.

A1 is qualified: steps 3-5 are a required gate in
`scripts/framework-windows-tests.py`, passed on Windows 2022 and 2025 in run
47616003163 at 8a93abb (`docs/validation/windows-activity-lifecycle-2026-12-06.json`).
Run 47615285447 at c5711a3 first observed, on Windows 2022 and 2025, the original
`onCreate`, `onStart`, `onResume`, `onPause`, `onStop`, `onSaveInstanceState`,
`onDestroy` of the signed `ResourceActivity`, with its window added, measured
and laid out by the original `ViewRootImpl` (vsync from `HostVsync`). The gate
also requires one Application and the activity context (package, APK, the
he-IL resource string, files directory). Earlier diagnostic progress: run 47598806935 at 1dc73c9
reached the original `onCreate`, `onStart` and `onResume` of the signed
`ResourceActivity` on Windows 2022 and 2025, observed through the original
`ActivityLifecycleCallbacks`; the app built its views with the original
RenderNode and View/Drawable graphics JNI. Host services now include
`permissionmgr`, `package`, `activity_task`, `display`, `user`, `window`, `audio` (A2: sound effects off),
`input_method` and the `settings` provider. The window is added through
`IWindowSession` (step 5) but not drawn: no vsync is delivered until A2.

Note for every native: Framework methods annotated `@CriticalNative` are called
by ART with no `JNIEnv*` or `jclass` (twelve `android.os.Binder` identity and
work-source natives are). Register them with `MAKE_JNI_CRITICAL_NATIVE_METHOD`
so the signature is checked at compile time; they cannot call Java or throw.
Run 47568887873 crashed (0xC0000005) because `getCallingUid` read an `env`
argument that does not exist.

Second rule: register every native through the nativehelper `MAKE_JNI_*`
macros, never a raw function pointer. On Windows ART calls JNI functions with
the SysV ABI and the macros wrap each function in `HostedNativeMethod`, the
SysV-to-Win64 adapter. Run 47571357530 showed `BinderInternal.getContextObject`
receiving `env` in the wrong register (fault at `host_context+0x40`, resolved
from the build's symbols).

Goal (RELEASE-X64.md, A1): a signed APK Activity reaches `onCreate`,
`onStart`, `onResume`, `onPause`, `onStop` and `onDestroy` through the
**original** app-side Framework code (`ActivityThread`, `Instrumentation`,
`LoadedApk`, `ContextImpl`, `Activity.attach`) inside the engine's AppContainer.

## Why not call `Activity.onCreate` directly

Calling lifecycle methods from the probe would skip `Activity.attach`,
`ContextImpl`, `LoadedApk`, `Application`, the `ClientTransaction` executor and
the main-thread `H` handler. Real apps depend on all of them. The design keeps
the app side original and replaces only what runs in `system_server` on a
phone.

## Shape

On a phone the app process talks to `system_server` over Binder:

```
app: ActivityThread.attach() ──IActivityManager.attachApplication──▶ system_server
system_server ──IApplicationThread.bindApplication / scheduleTransaction──▶ app
```

AndroDos runs the `system_server` side as **AndroDos host services written in
Java inside the same VM** (managed host sources, like
`AndroDosFileSystemProvider`). AIDL `asInterface` returns the local object when
`queryLocalInterface` finds the descriptor, so these calls never marshal a
Parcel and never need a Binder driver:

```java
Binder binder = new Binder();
binder.attachInterface(hostActivityManager, IActivityManager.DESCRIPTOR);
// IActivityManager.Stub.asInterface(binder) == hostActivityManager
```

Host implementations extend the AIDL-generated `I*.Default` classes, so only the
methods the app process actually calls are written; every other call keeps the
generated default result and is logged as unsupported.

## Steps

1. **Local Binder natives.** Register a Windows JNI implementation of the
   `android.os.Binder` natives used without a driver: `getNativeBBinderHolder`,
   `getNativeFinalizer`, calling identity (`getCallingUid/Pid`,
   `clear/restoreCallingIdentity` returning the app's own identity),
   StrictMode policy and work-source thread-locals, `flushPendingCommands`
   (no-op). `transact` to a non-local binder fails closed. No `/dev/binder`.
   Acceptance: `new Binder()`, `attachInterface`, `asInterface` round trip,
   finalizer runs after GC, cross-process transact rejected.
2. **Service registry.** The device `servicemanager` (handle 0) is the Java
   `com.androdos.host.HostServiceManager`, an `IServiceManager.Stub` in the
   host jar `boot/androdos-host.jar`. The engine implements
   `BinderInternal.getContextObject` and
   `ServiceManagerProxy.getNativeServiceManager` by returning it, so the
   original `ServiceManager.getService` -> `rawGetService` ->
   `ServiceManagerProxy` -> `IServiceManager.Stub.asInterface` path resolves
   it locally (no `initServiceCache` shortcut). Unknown names return null, an
   app's `addService` is refused with `SecurityException`, and every call is
   recorded. `HostServices.install()` registers `activity`
   (`HostActivityManager`, an `IActivityManager.Default` with its own
   binder); `activity_task`, `package`, `window`, `display` and
   `input_method` follow in step 3. Acceptance: `ActivityManager.getService()`
   returns the host object through the original singleton, the call log shows
   `checkService2` (the original `ServiceManagerProxy.getService2` delegates to it), absent names and refused `addService`. The jar is built by
   `scripts/framework-host-build.py` (javac against the source-built boot
   class jars and the audited Framework class jar, pinned D8) and its hash is
   checked before staging.
3. **Host services (Java).** `HostActivityManager` / `HostActivityTaskManager`:
   accept `attachApplication`, then call `IApplicationThread.bindApplication`
   with an `ApplicationInfo` built from the APK's original binary manifest
   (already parsed in the resource gate), and schedule a `ClientTransaction`
   with `LaunchActivityItem` + `ResumeActivityItem`. `HostPackageManager`
   answers `getApplicationInfo`/`getActivityInfo`/`getPackageInfo` for the one
   installed APK. Pause/stop/destroy are later transactions from the host.
4. **Process start.** The probe prepares the main Looper (already done), calls
   the original `ActivityThread` constructor and `attach(false, seq)` through
   JNI, then runs `Looper.loop()` until the host posts a quit after
   `onDestroy`.
5. **Window boundary.** `Activity.makeVisible` reaches
   `WindowManagerGlobal.addView` → `IWindowSession`. A1 accepts the session
   calls and reports the window as not drawn. Real drawing is A2.

## Acceptance (Windows, both hosts)

- The signed `ProbeActivity` (and a second Activity that records callbacks)
  report the exact callback order `onCreate`, `onStart`, `onResume`,
  `onPause`, `onStop`, `onDestroy`, plus `Application.onCreate` once.
- `getPackageName`, `getApplicationInfo().sourceDir`, `getResources()` string
  lookup and `getFilesDir()` (A3 prepares the real directory) work from the
  Activity context.
- Every host-service call is logged; an unexpected call fails the gate unless
  it is on a reviewed list.
- No Robolectric/test-runner classes, no skipped initializers, VM shutdown.
- `lifecycle_called=1` in the probe stats only after the full order is seen.
  `ui_verified` stays 0 until A2.

## Open questions

- `ContextImpl` needs a `Display`; `DisplayManagerGlobal` asks the `display`
  service for display info. The host returns one logical display sized from
  the Windows window (A2) or a fixed size in A1.
- `ActivityThread` starts `ResourcesManager` and `ConfigurationController`;
  configuration (locale he-IL/en-US, density) comes from the host.
- Multi-process apps (`android:process`) and cross-app Binder are out of scope
  for A1; they need either several engine processes with a real IPC channel or
  a refusal.

## Product run (A3: `run-app`)

The qualification modes (1-3) drive the signed fixture through fixed steps.
The product run lets the user run an APK in a window:

```
AndroDos.Engine.exe run-app RUNTIME APK FRAMEWORK.jar FRAMEWORK_SHA256 DATA_ROOT APP_ID
```

- **Profile.** Each app gets its own AppContainer profile,
  `AndroDos.App.<APP_ID>`. It is created on the first run and kept. The SID is
  derived from the name (`DeriveAppContainerSidFromAppContainerName`), so it
  is the same in every run, after a Windows restart, and even if the profile
  registration is deleted and created again.
- **Data.** `DATA_ROOT/<APP_ID>/first` is the app's data directory
  (`ANDROID_DATA`; the app's `dataDir` is `/data/user/0/<APP_ID>`, kept in
  `first/user/0/<APP_ID>`; see "Guest paths"). It is created once and
  writable only by the user and the app's SID. Files, SharedPreferences and
  SQLite databases there survive the app's exit, later runs and restarts.
- **Runtime.** The ART runtime, `framework.jar`, the host services and the APK
  (`app.apk`) are staged read-only for the run and removed after it. The
  Framework is checked against its audited SHA-256.
- **Process.** The child runs in the profile with a job object (memory
  limit: half of the PC's RAM, 2 to 8 GB; one process, killed with the controller). It has no time limit. Diagnostics
  stream to the controller's stderr.
- **Inside.** `AndroDosArtVmRunApp` prepares the process the way the zygote
  prepares an app: Framework natives, main Looper, Binder, host services,
  system assets and the preinstalled font map. It runs no fixture checks. The
  activity host's mode 4 runs the launcher Activity with its windows and no
  test steps or timeout, until the user closes the window. That finishes the
  Activity through the original pause/stop/destroy.
  An exception the app throws on its main thread during that is in the log
  (`FATAL EXCEPTION: main`, `ANDRODOS_CLOSE_EXCEPTION=1`) and ends the run as
  closed (`HostTask.endAfterFailure`): Android shows no message for an app
  that is not seen either. Before the window is closed it is a crash
  (`faults_run`); the tests of real apps fail on it in both cases.
- **Result.** One JSON line on stdout: `passed`, the profile and SID, whether
  the profile and data already existed, isolation (`host_read` of a user file
  next to the data must be access denied), and `app_ran_and_closed`.

- **Compat changes** (M3 round 10). `bindApplication` gets the app's
  disabled and loggable compat changes as ActivityManagerService asks
  PlatformCompat for them: `HostPlatformCompat` reads the build's per-class
  `*_compat_config.xml` files from `framework.jar` in the device form
  `process-compat-config` installs in `/system/etc/compatconfig` (each
  `compat-change` with its attributes), through the original `XmlParser`,
  `CompatChange` and `CompatConfig` (no overrides). A change gated by target
  SDK is off for an older target, a `@Disabled` change is off
  (`ANDRODOS_APP_COMPAT_CONFIG files= changes= target_sdk= disabled=
  loggable=`; the product run's test requires it for the fixture, target 35).
  Before, every change was on for every app.
  Code that asks about its caller (`CompatChanges` with a UID or a package) gets
  the same list from the service `platform_compat` (CALENDAR-HOST.md).
- **The app ends its own process.** Native `exit_group` (round 6) and, since
  round 10, Java's `System.exit`/`Runtime.exit` (ART's exit hook, the
  runtime's `exit` option, which `JVM_Exit` calls after the shutdown hooks)
  complete the run's report from the host's lifecycle state
  (`ANDRODOS_APP_PROCESS_END=exit-group|system-exit status= ran-and-closed=`)
  before the process ends: Mindustry (libGDX) calls `System.exit(0)` when its
  window closes. Since beta 6 `Process.killProcess(Process.myPid())` and
  `Os.kill` of itself end the run the same way (`ANDRODOS_APP_KILLED_ITSELF
  signal=`), and an app that was shown and then ended itself with status 0
  counts as closed, not crashed: that is what an app's Exit button does.
- **An app with its own main loop**: SimpleX calls `Looper.loop()` inside a
  main-thread message, to catch every exception there, so the engine's loop
  never sees that the task ended. When the last activity is destroyed under
  such a loop, the host ends the process (`ANDRODOS_MAIN_LOOP=app`, then the
  `system-exit` line above).

Not yet: APK signature verification before a run (M6 installer), external
storage, several Activities or processes, and an app's own `finish()` or
back key ending the run.

Acceptance (CI, both Windows versions): three separate `run-app` processes for
the fixture are driven from outside, as a user would. A medium-integrity
process finds the window, clicks it with window messages, reads it back with
`PrintWindow` and closes it. Each click saves count N to SharedPreferences, a
private file and an SQLite row. Run 2 must start showing the restored count
and save 2. Run 3 starts after the profile registration was deleted and must
save 3 with the same SID. Python's own SQLite then reads the database. A real
reboot is not possible on a hosted runner; what survives is only what a
reboot leaves (files with their ACLs and the name the SID is derived from).

## Real apps in the product run (M2, Markor)

Status: qualified on Windows 2022 and 2025. M2 with Markor passed in run
47676078972 at 8cc4e0e (`docs/validation/windows-markor-m2-acceptance-2026-12-06.json`)
and was re-qualified with the whole gate green in run 47697993980 at a09a97a
(`docs/validation/windows-markor-m2-requalified-2026-12-06.json`). Before
those runs this section read "implemented, not yet qualified on Windows".

- **Main thread.** The engine's first thread, with 8 MB of stack as on Android (`/STACK` in `engine/CMakeLists.txt`);
  with Windows' 1 MB the nested screens of Waze ended in `StackOverflowError` (check `main_stack`).
- **Task.** `HostTask` keeps the app's back stack, as ActivityTaskManagerService
  does for one task. `startActivity` resolves only the app's own activities
  through the host package manager (intent filters, aliases). A start by the
  name of an alias runs its target, and the intent keeps the alias's name, as
  on a device (the fixture opens its second screen that way). Other intents
  are unresolved, so the app gets `ActivityNotFoundException`. The order
  follows a device: the top activity pauses, then the next one launches or
  resumes, then covered activities stop (not under translucent or floating
  ones) and finished ones are destroyed. Results go back through
  `ActivityResultItem` before the caller resumes. Closing the desktop window
  finishes the whole task, and the run ends when the last activity is
  destroyed. A window the app hides leaves the desktop.
- **Package manager.** Every answer is generated by the original
  `PackageParser` with the caller's flags. Activities, receivers, services and
  providers can be looked up, intents resolve, and providers resolve by
  authority. `bindApplication` receives the providers of the app's process,
  so `ActivityThread` installs them (for example androidx `InitializationProvider`
  and `FileProvider`), the highest `android:initOrder` first, else in the manifest's
  order, as Android's package manager sorts them. Libraries rely on it: with another
  order a real app waited for itself for ever at its start.
- **Permissions.** `HostPermissions` is the only policy. It answers
  `IActivityManager`, `IPackageManager`, `IPermissionManager` and `appops`
  (the AIDL defaults would grant everything). Every permission the platform
  defines as normal (framework-res's manifest) is granted when the app requests
  it, as at an installation, whether the thing behind it exists here or not;
  so are the storage and media ones, behind which is only the app's own
  storage. Other dangerous ones (contacts, phone, SMS) are denied; the microphone, location and
  camera are the Windows user's decision (DEVICE-ACCESS.md). An app for API 22
  or older holds the normal and dangerous permissions it requests from the
  start, as on Android. URI permissions hold only for the app's own
  providers.
- **Storage.** `mount` reports one primary emulated volume at
  `/storage/emulated/0`. That path is a guest mount of `ANDROID_DATA/media/0`
  (the role of `/data/media/0`), inside the app's AppContainer data. So
  "external storage" is private to the app, and the app sees Android's path,
  not the host's.
- **`/data`.** It is a guest mount like `/system`, mapped to `ANDROID_DATA`
  with the same lexical rules. `Os.statvfs` reads the file system of a path
  from its handle. SQLite needs both (`StatFs("/data")`).
- **Guest paths (2026-12-08).** Until then the app's `sourceDir` was
  `app.apk` and its `dataDir` `../first/app`, relative to the runtime
  directory, so every absolute form (`PackageParser`'s archive path,
  `getFilesDir().getAbsolutePath()`, `getCanonicalPath()`) was the host path,
  with the Windows user's name in it (Markor's log on the owner's PC showed
  it). Now the app sees only guest paths: `sourceDir` and `publicSourceDir`
  are `/data/app/<APP_ID>/base.apk` (the engine stages the APK as
  `first/app/<APP_ID>/base.apk`, read-only for the app; the runtime directory is
  one for all apps, `engine/SHARED-RUNTIME.md`), `dataDir` is
  `/data/user/0/<APP_ID>` and `nativeLibraryDir` `/data/user/0/<APP_ID>/lib`;
  the shared storage stays `/storage/emulated/0` (`/data/media/0`). The
  engine passes the checked app id as `ANDRODOS_APP_ID`. Data an earlier
  engine kept in `first/app` moves to `first/user/0/<APP_ID>` on the next run
  (`ANDRODOS_APP_DATA_MOVED`). Every layer that opens a file by name resolves
  the guest mounts: libcore's natives (before), libbase's
  `UTF8PathToWindowsLongPath` (ART's dex and oat files, libziparchive for
  `ApkAssets` and class loaders; `scripts/art-dex-windows-build.py`), SQLite
  (a VFS over Windows' that translates in `xFullPathname`,
  `sqlite_runtime.cpp`), app native code and its loader (before); and a
  canonical path below `ANDROID_DATA` is named back as `/data/...` or
  `/storage/emulated/0/...` (`guest_system_mount.hpp` `restore`). Each product
  run prints `ANDRODOS_APP_PATHS` once (ApplicationInfo's directories and the
  context's files, cache, code cache and data directories, absolute and
  canonical); CI requires exactly the guest paths, for the fixture and every
  real app on both hosts, and no stderr line with the user's name, profile
  or the host data root in any spelling (long, 8.3, with or without the
  drive). Still host-shaped then: `user.dir` (the runtime directory), the
  relative `ANDROID_DATA`/`ANDROID_ROOT` behind `Environment`'s directories,
  and the `USERPROFILE`/`LOCALAPPDATA`/`APPDATA`/`TEMP` variables the engine
  passes to the app process; closed by the next item.
- One APK on the disk, as on a phone: when the APK is the library's own file
  (`ROOT\apks\<sha256>.apk` with `ROOT\data` as the data root), `base.apk` and
  each split are hard links to it, and the app gets read access to that file
  (`place_library_apk`, sandbox.cpp). Any other APK is copied. The run log has
  `ANDRODOS_APP_APKS_SHARED=<linked> of <all>`.
- **Host environment (2026-12-09, merged at a0216a3).** The fixture's first
  run of `HostEnvProbe` on the old engine (run 48275594864) showed what an
  app could learn: `System.getenv()` held `USERPROFILE`, `APPDATA`,
  `LOCALAPPDATA`/`TEMP` (the AppContainer's folder under the user's
  profile), `SystemRoot` and the engine's `ANDROID_*=.`/`../first` and
  `ANDRODOS_*` values; `user.dir` and the canonical path of `..` named the
  runtime directory under the user's profile; `Os.uname()` gave the
  computer's name and Windows version; and `new File("/PROGRA~1")` existed
  (canonical `/Program Files`, 53 entries): an 8.3 short name reached the
  drive's root. Now:
  - The app's environment is an Android 16 app process's, from Java
    (`System.getenv`, `ProcessEnvironment`, `Os.getenv/setenv/unsetenv`)
    and from native code (the original libc.so's `environ` and `getenv`,
    the subset's `getenv` and `environ`): `init.environ.rc.in` at
    android-16.0.0_r1 (`ANDROID_BOOTLOGO`, `ANDROID_ROOT=/system`,
    `ANDROID_ASSETS`, `ANDROID_DATA=/data`, `ANDROID_STORAGE`,
    `ANDROID_ART_ROOT=/apex/com.android.art`,
    `ANDROID_I18N_ROOT=/apex/com.android.i18n`,
    `ANDROID_TZDATA_ROOT=/apex/com.android.tzdata`, `EXTERNAL_STORAGE`,
    `ASEC_MOUNTPOINT`), init's `PATH` (bionic's `_PATH_DEFPATH`), init.rc's
    `DOWNLOAD_CACHE`, and `BOOTCLASSPATH`/`DEX2OATBOOTCLASSPATH` naming the
    boot jars this engine runs where a device has them
    (`art/windows/java/guest_environment.cpp`; no `SYSTEMSERVERCLASSPATH`:
    there is no system server); the original `ActivityThread` then sets
    `TMPDIR` to the cache directory, as on a device. The Windows environment block of the app
    process keeps the engine's own host values (ART's `ANDROID_ROOT=.`,
    `ANDROID_DATA=../first`, `ICU_DATA`, the profile and temporary
    directories Windows and WebView2 use, the `ANDRODOS_*` switches); no
    Android API reads it (the WebView provider asks the engine's
    `HostWebViewRuntime.admitted()` for its decision).
    Evidence: full gate 48325115896 at 33e613d, both hosts
    (`docs/validation/windows-host-environment-2026-12-09.json`).
  - `user.dir` is `/` and native `getcwd` gives `/`; `user.name` is `u0_a0`
    (`Os.getpwuid`, as bionic's `app_id_to_passwd`); `Os.uname()` and the C
    library's `uname` both give `Linux`, `localhost`; `user.home` stays
    empty and `java.io.tmpdir` is the app's cache directory.
  - The guest's `/` is the runtime directory, with the mounts over it
    (`/system`, `/data`, `/storage/emulated/0`, and
    `/apex/com.android.i18n` and `/apex/com.android.tzdata` for ICU and tz
    data). Every name an app gives, absolute or relative to `/`, resolves
    in it (`guest_system_path.hpp` `translate_guest`): a name outside every
    mount (`/PROGRA~1`, `/Users`, `../../..`) resolves below the runtime
    directory, never on the drive, so an 8.3 short name is only looked up
    inside the guest; drive letters, streams, UNC/device prefixes, DOS
    device names and Windows aliases of a mount name are refused.
    Canonical paths (`File.getCanonicalPath`, ART's `CanonicalPath`) are
    guest names, or an error in the app's process, never a host path.
  - Conscrypt's CA store is staged at `system/etc/security/cacerts` (the
    app's `ANDROID_ROOT/etc/security/cacerts`).
  - The probe-mode data directory is `/data/app` (it was `../first/app`).
  `HostEnvProbe.java` and `jni/fixtureenv.c` dump the whole Java
  environment, every system property, native `environ`/`getenv`, `getcwd`,
  uname, `Environment`'s directories, canonical paths, `realpath` and
  `readlink(/proc/self/fd/N)` and short-name probes in every product run;
  `require_host_environment` (framework-windows-tests.py) requires no value
  with the runner's user, the computer, a drive path, `\Users\` or a host
  directory, and the Android values above. Every product run, the real
  apps' included, prints `ANDRODOS_APP_ENV` (environment, `user.dir`,
  `user.home`, `user.name`, `java.io.tmpdir`, `java.home`, `os.name`,
  nodename), required to be an Android app process's
  (`require_guest_environment_line`).
- **Conscrypt.** `libjavacrypto.so` is built from the pinned original
  BoringSSL and Conscrypt JNI (`conscrypt-inputs.lock.json`,
  `scripts/conscrypt-windows-build.py`, `windows-conscrypt-jni.patch`). All
  310 natives go through `MAKE_JNI_NATIVE_METHOD`. The compile-time check found
  four functions whose C++ type did not match Java; the patch fixes them. The
  engine stages the DLL beside itself, so `System.loadLibrary("javacrypto")`
  finds it. `HostSecurity` restores Android's provider order (AndroidOpenSSL
  first) once Conscrypt's providers construct. AndroidX fragments need
  SecureRandom (`UUID.randomUUID`).
- **Child windows.** A dialog or popup (an application window with its
  activity's token, or a sub-window) is laid out as the window manager does:
  its requested size, placed by its gravity in the parent (`Gravity.apply`).
  It has no desktop window of its own. The compositor (`framework_surface.cpp`)
  composites it into its activity's window: dim behind, then premultiplied
  alpha. Touches go to the topmost modal child, or the child under the
  pointer. Keys go to the focused window.
- **One focused window.** As the input dispatcher has one focused window, the
  window thread keeps the window the window manager focused (the top window,
  focused when it first draws) as the only one with input focus. Windows'
  focus between the app's own desktop windows never moves it (a covered
  activity whose dialog closes must not take it back); leaving the app and
  returning is reported for the focused window, and when the focused window
  goes, the app's topmost visible window gets focus.
- **Touch mode.** The host window manager keeps the display's touch mode as
  the window manager does: it starts from `config_defaultInTouchMode`,
  follows `setInTouchMode` from windows (touch, keys), and new windows start
  in it (`ADD_FLAG_IN_TOUCH_MODE`), so they get no default focus in touch mode.
- **Network (A7).** Sockets, DNS and HTTPS from Java (`owned_sockets.cpp`
  over Winsock; Conscrypt engine sockets for TLS; Android's CA certificates
  under `runtime/etc/security/cacerts`). The app reaches the network only when
  `run-app --internet` gives its AppContainer the `privateNetworkClientServer` (WIFI-HOST.md) and `internetClient`
  capability. PlainSocketImpl closes a socket by `dup2`-ing a shut-down
  `socketpair` end over it: both are in-process. Qualified in run 47689106264.
- **Local sockets.** `LocalSocket` and `LocalServerSocket` between parts of
  one app: abstract names and files in the app's data, peer credentials (the
  app itself), timeouts, shutdown, a close that ends a waiting `accept`, and
  file descriptors sent along. They are the native code's AF_UNIX sockets
  (`art/windows/NDK-HOST.md`), wholly inside the app's process. Datagram
  sockets work only as pairs. Fixture: `samples/art-apps/LocalSockets.java`
  (`local_socket` in `scripts/apps-windows-tests.py`).
- **Activities in native code.** An app without classes.dex whose activity is
  `android.app.NativeActivity`, as games written wholly in C or C++ are: the
  life cycle, the window (`Window.takeSurface`), touches and keys
  (`InputQueue`), the saved state, the configuration and the app's Looper reach
  its library as on Android (`art/windows/NDK-HOST.md`, "Activities in native
  code"). There are no sensors. Letters reach any app that edits no text as key
  events (`WINDOW-HOST.md`), so a game can be steered with them. Fixture:
  `samples/art-native-activity`, `scripts/native-activity-windows-tests.py`.
- **PDF documents.** `PdfRenderer` opens and draws them with PDFium, built
  from AOSP's sources (PDF-HOST.md).
- **`Activity.recreate()`**, which apps call after a change of theme or
  language, makes the activity again with its saved state, in the same window.
  It did nothing before: ActivityThread ignores it for an activity whose token
  is a local Binder, and now the token is not one (`HostActivityToken`).
- **Duplicated descriptors.** `fcntl(F_DUPFD, F_DUPFD_CLOEXEC)`, and so
  `Os.dup` and `ParcelFileDescriptor.dup`, give a file, a socket or the end of
  a pipe another number. A file's numbers share one position; a socket closes
  with the last of its numbers. `Os.read` and `Os.write`, and so the file
  streams of `ParcelFileDescriptor.createPipe`, read and write sockets and
  pipes too.
- **Other services real apps needed:** `FileObserver` (ReadDirectoryChangesW),
  `trust` (no Android lock screen) and `notification` (see "Notifications"
  below), the PathParser and AnimatedVectorDrawable JNI, BinderInternal
  housekeeping, `HardwareRenderer.setupShadersDiskCache`, and `statvfs`.
- **Markor so far:** it runs, and the intro is driven by clicks (run
  47660520600 onward). It reaches the main screen (run 47663111007) and the
  new-note dialog with a Hebrew name typed into its editor (runs
  47667503506, 47670243695). All on Windows 2022 and 2025, from outside the
  engine (`scripts/app-windows-run.py`, the scenario in
  `app-probes.lock.json`).
- **Test.** `scripts/app-windows-run.py` downloads each app in
  `art/framework/app-probes.lock.json` and checks its pinned size and SHA-256.
  It runs the app with `run-app`, captures the window from outside, and closes
  it.

## Documents, alarms and broadcasts (7 December 2026)

- **Documents (SAF).** `HostDocumentsProvider` is the original framework
  `FileSystemProvider` over the app's shared storage
  (`/storage/emulated/0`), under ExternalStorageProvider's authority and
  document IDs (`primary:<path>`), so apps' `EXTRA_INITIAL_URI` values work;
  an ID never resolves outside the root. `HostDocumentPicker` answers
  `CREATE_DOCUMENT`, `OPEN_DOCUMENT` and `GET_CONTENT` when the app has no
  activity for them (DocumentsUI's role), in the app's process, in Hebrew,
  English or French. `HostUriGrants` grants the picked documents and serves
  `uri_grants`; persisted grants survive restarts. `media` answers scans with
  no index. Run 47734697229 (KeePassDroid creates its database file).
  Picking the Windows user's own files: see "Files of the Windows user" below.
- **Alarms, pending intents, broadcasts.** `HostAlarmManager` (`alarm`)
  delivers exactly on the main thread through the listener or the pending
  intent; `HostBroadcasts` keeps pending intents with Android's key and flags
  and delivers broadcasts to run-time receivers and explicit ones to manifest
  receivers. See "What every phone answers" below for the sticky ones.
  The fixture requires `alarm=true main=true same=true creator=true`
  (run 47739414800, both hosts).
  Alarms live as long as the app's process: they end with its window, or go on
  in the background when its user chose that (BACKGROUND-HOST.md).
- **AndroidKeyStore.** `HostKeystore` serves keystore2
  (`android.system.keystore2.IKeystoreService/default`) to the original
  AndroidKeyStore provider: per-app software keys (AES, HMAC, EC, RSA) with
  KeyMint's checks, stored under `/data/misc/keystore` sealed with a DPAPI
  protected master key; `gatekeeper` and `auth` say nothing can authenticate
  the user. Details, limits and the test: `KEYSTORE-HOST.md`.
- **Process end.** Android kills a finished app's process; run-app does the
  same when non-daemon threads are still running after the app closed
  (`threads_left` in the proof), and when none is (`process_ended`): a
  daemon thread in native code would return into a destroyed VM. Before that
  the app gets up to 20 seconds to finish what it is doing; when all threads that are
  left rest in the same place for one second, as the idle threads of a pool do,
  it ends then. The
  fixture's runs require no thread left and, with
  `ANDRODOS_APP_DESTROY_VM=1`, the VM destroyed.

## Files of the Windows user (21 December 2026)

An app that asks for a document (`ACTION_OPEN_DOCUMENT`, `ACTION_GET_CONTENT`)
and has no picker of its own gets Windows' own Open dialog, so the user can
choose any of their files, as on a PC (the owner's BookLibrary "בחירת קובץ
ספר" showed only the app's empty shared storage before).

- **Engine, outside the AppContainer** (`engine/src/file_pick.cpp`, C++ by the
  owner's decision of 21 December 2026: it reads no data from the app). Before
  the app starts, run-app makes `first\picked` (whatever was there is removed
  without following links), checks it is a plain folder, gives it a protected
  ACL (the user and SYSTEM: full; the app's SID: read and traverse, inherited)
  and holds it open without `FILE_SHARE_DELETE` for the whole run, so the app,
  which can write everywhere else under `first\`, can neither replace it nor
  write in it. The app inherits two events: the request (`EVENT_MODIFY_STATE`
  only) and the answer (`SYNCHRONIZE` only), named in
  `ANDRODOS_FILE_PICK=<request>,<done>,<engine pid>`. On a request a thread of
  the engine (COM STA, per-monitor DPI aware) shows `IFileOpenDialog` (file
  system files that exist; not added to Recent), copies the chosen file to
  `first\picked\<n>\<name>` and writes `first\picked\result.txt`
  (`androdos-file-pick 1`, `sequence`, `status=picked|cancelled|failed`,
  `file`, `size`), then signals the answer. The log line
  `ANDRODOS_FILE_PICK sequence=<n> status=<status> size=<bytes>` never names
  the file. When the app ends with the dialog open, the engine closes it.
  Copies stay until the app's next run, which removes them.
- **App, inside the AppContainer.** `HostWindowsFiles` (natives in
  `art/windows/java/framework_file_pick.cpp`: `available()`, `pick()` signals
  and waits; `AllowSetForegroundWindow` lets the dialog come in front of the
  app's window) reads the answer from `/data/picked/result.txt` (a newer
  sequence only, the file inside `/data/picked`). `HostDocumentPicker` opens
  the dialog at once for opening (off the main thread); the chosen copy is
  returned as `content://com.android.externalstorage.documents/document/windows:<n>/<name>`
  of `HostDocumentsProvider` with read and persistable grants (no write: the
  app may only read the copy). When the user cancels, the shared-storage
  picker stays, with "קובץ מהמחשב…" to open the dialog again; with nothing
  there it closes with `RESULT_CANCELED`. Saving (`ACTION_CREATE_DOCUMENT`)
  is in "The Windows user's desktop" below.
- **Test** (`scripts/file-pick-windows-tests.py`, art-dex-windows "file pick
  gate"; fixture `samples/art-picker`, built by `scripts/picker-fixture.py`):
  the dialog is a `#32770` window of the run-app process; a file with a Hebrew
  name and random bytes is opened through it, and the app must read the same
  name, size and SHA-256 through the ContentResolver, be refused writing, and
  persist the grant; the engine's copy and log are checked and the user's file
  must be unchanged. A second run presses Cancel and the app must get
  `RESULT_CANCELED`.

## The Windows user's desktop (22 December 2026)

What other apps of a phone do for an app. In beta 5 a web link, a share or a
chooser ended the app with `ActivityNotFoundException` (Organic Maps), and
saving reached only the app's own storage (AntiSplit-M).

- **Engine, outside the AppContainer** (`engine/src/desktop_request.cpp`,
  checks of the text in `desktop_text.cpp`, both C++). The app writes one line
  and reads one line, in turn: `link <url>`, `save <name>`, `open <n> r|w|rw`.
  Every byte comes from the app and is not trusted: UTF-8 of at most 8 KiB;
  only `http` and `https`; the user sees the address and must agree before
  the browser opens; a name is only a suggestion for Windows' Save dialog. The
  app never learns a folder of the user: it gets a handle to the contents of
  the file the user chose, by number. A saved file carries the mark of a file
  from the internet, as a browser's download does. The log says
  `ANDRODOS_DESKTOP request=<kind> answer=<answer>`, never a name or address.
- **App** (`HostDesktop`, natives in `art/windows/java/framework_desktop.cpp`).
  `HostTask.startActivity` asks it only when no activity of the app answers:
  a link goes to the browser; a chooser goes straight to what can be done; a
  shared file is saved, shared text goes to the clipboard, each with a toast.
  `ACTION_CREATE_DOCUMENT` starts with Windows' Save dialog
  (`HostDocumentPicker`, documents `saved:<n>/<name>` of
  `HostDocumentsProvider`); Cancel leaves the app's own storage to choose.
  `android.settings.*` screens do not exist: a toast says so and the app goes
  on.
  The text to speech settings are Windows' own page, after a question
  ([SPEECH-HOST.md](SPEECH-HOST.md)).
- **Files an app saves** (the owner's decision after beta 7's test, 22 December
  2026): whatever an app writes to Android's shared Download, Documents,
  Pictures, Movies, Music and similar folders, or through MediaStore, is also
  copied to `Downloads\AndroDos\<app name>\` of the Windows user, without a
  dialog (`HostPublicFiles`; request `keep <file>`, a copy the engine makes and
  marks as a file from the internet). The engine keeps `saved-files.txt` in the
  app's folder so that a file is not copied twice. The app cannot read that
  folder. Removing the app leaves the copies.
- **Toasts** (`HostToast`): text and custom toasts are drawn over the app's
  window for their time and never take its focus.
- **One desktop window**: a dialog shown before its activity's window, a popup
  in a dialog and a see-through activity are drawn in the app's one window.
- **Test** (`scripts/apps-windows-tests.py`, the "app patterns gate"; fixture
  `samples/art-apps`, built by `scripts/apps-fixture.py`): the app checks what
  needs no user; from outside, the script counts the app's desktop windows,
  goes back with Escape, saves a file with a Hebrew name through the Save
  dialog, refuses a link and starts the app again right after closing it.

## Notifications (22 December 2026)

An app's notifications are Windows notifications.

- **App** (`HostNotifications`, `HostNotificationManager`). The list of what is
  posted (at most 50, as on Android), by tag and id; a thread of its own tells
  the engine, so `notify` never waits, and one that changes often is shown again
  once a second, in its last state. The channel decides: none, or importance
  NONE, is not posted; LOW and MIN are quiet; DEFAULT and HIGH show a popup,
  with a sound if the channel has one. One that goes on (ongoing, a foreground
  service's, a progress bar) shows a popup only when it comes and only from a
  HIGH channel; if the user closes it, its updates do not bring it back. A
  group's summary is left out while its children are shown. Up to three action
  buttons are shown and send their intents; the notification stays, as on a
  phone, unless the app takes it away. Not shown: pictures, inline replies (nor
  the button that opens one), custom views (their title and text are).
- **Screens of a call or an alarm** (`fullScreenIntent`, HIGH channel, the
  permission held or an app for API 28 or older). On the screen, or minimised
  and shown again, the app's screen opens. Otherwise the notification stays in
  the corner until it is answered (Windows' `reminder`, `alarm` for
  `CATEGORY_ALARM`), with a button "Open" if the app gave none; when the user
  opens the app any way, the screen opens too, if the notification is still
  there. Nothing opens a hidden window by itself.
- **Who plays the sound.** Windows, when the channel has the default sound and
  the user chose no other; its notification is silent in every other case, and
  the host plays the channel's own sound, once (`FLAG_INSISTENT`: until it is
  answered), only when the engine showed a popup, and gives its player back when it is over. A channel without a sound is
  silent (SOUNDS-HOST.md).
- **Click and dismissal.** The engine brings the window forward and the host
  sends `contentIntent` as SystemUI does (then `FLAG_AUTO_CANCEL`), or
  `deleteIntent`. `HostTask` delivers `onNewIntent` to a running activity by
  launch mode and flags; the app's own launch intent only brings it forward.
  The app gets notifications only while it runs (with a window, or in the
  background: BACKGROUND-HOST.md), and at its end they are gone: nothing would
  answer a click. A click on one of an app in the background brings its window
  back.
- **Permission.** As on Android: an app for API 32 or older may show them until
  its user says no; one for API 33 or newer asks (`POST_NOTIFICATIONS`), in the
  message box of DEVICE-ACCESS.md. The answer is kept in
  `DATA_ROOT\APP_ID\notifications.txt` (`notifications=allowed` or
  `notifications=denied`), which the app cannot write; anything else in it is
  a no. The manager (app's details; `AndroDos.Cli notifications ID
  [allowed|denied|ask]`) writes the same file and a running app is held to it.
  `areNotificationsEnabled` and the permission also follow Windows' own switch
  for the app and for all notifications.
- **Engine, outside the AppContainer** (`engine/src/notifications.cpp`,
  `notification_text.cpp`; C++/WinRT of the Windows SDK). The app asks once on
  the desktop pipe (`notifications open`) and gets two pipes of its own
  (`app_channel.cpp`): requests, and events. A toast needs an app identity. An
  unpackaged program can get one from a Start menu shortcut or from
  `HKCU\Software\Classes\AppUserModelId\<id>`; the engine uses the registry
  key: no administrator, no shortcut per app, and the name and icon are data.
  The id is the one the app's window has, `AndroDos.App.<app id>`, so each app
  has its own switch in Windows' settings. The name is the one in the user's
  library. The key goes at the end of the run, when the app is removed and at
  uninstall. No program is registered to be started by a click.
- **Not trusted.** Every byte comes from the app. Title and text are cut (200
  and 1000 characters), cleaned of what XML does not allow and escaped; the XML
  is the engine's. The toast says "AndroDos" below the text, so an app cannot
  pass for Windows. At most 20 changes at once and 5 a second, of them 3 popups
  at once and one every 4 seconds; the rest are shown quietly or later. The log
  has numbers only (`ANDRODOS_NOTIFICATIONS show key= popup= sound= stays= buttons=`), never a
  title or text, so a problem report has none either.
- **Tests.** `engine/tests/notification_tests.cpp` (escaping, limits, the
  decision's file, the icon's PNG; every host), `tests/AndroDos.Tests` and
  `scripts/windows-smoke.py` (the manager), and the fourth run of
  `scripts/apps-windows-tests.py` (fixture `samples/art-apps/Notices.java`).
  Nobody clicks on a hosted runner and a server may have notifications off, so
  with `ANDRODOS_NOTIFICATIONS_TEST=<folder>` in the engine's environment it
  also writes each toast's XML there, takes a file `click-<number>`,
  `click-<number>-<button>` or `dismiss-<number>` for Windows' event, and goes on when Windows refuses. The
  report says whether Windows took them (`windows_took_them`) and what its own
  list had (`windows_list`). That a popup is seen, its look, and a real click
  need a PC. Passes on both servers (full gate [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)).

## The clipboard (22 December 2026)

Plain text goes both ways between an app's clipboard and Windows'.

- **Who touches Windows' clipboard**: the engine, outside the AppContainer
  (`engine/src/clipboard.cpp`), not the app's process. An AppContainer process
  with a window can open the clipboard itself while it has the focus, but then
  the app's own native code would decide what is read and how it is marked. The
  app's process asks on pipes of its own (`clipboard open` on the desktop pipe,
  `app_channel.cpp`), so the rules hold whatever the app does.
- **Windows to app**: only when the app asks (`ClipboardManager`) and the window
  in front is the app's; never in the background, and the app's change
  listeners do not hear of it. If nothing was copied in Windows since the app's
  own clip, the app gets its own clip with all it had. If something without text
  was copied there, there is no clip. Windows' text is not kept by the host.
- **App to Windows**: when the app sets a clip with text while its window is in
  front, or in place of what this app itself put there. In the background, and
  for a picture, a file or an intent, the clip stays the app's own.
  `clearPrimaryClip` clears Windows' clipboard only if the text there is the
  app's.
- **Sensitive text.** `EXTRA_IS_SENSITIVE` becomes the formats
  `ExcludeClipboardContentFromMonitorProcessing`, `CanIncludeInClipboardHistory`
  (0) and `CanUploadToCloudClipboard` (0), set before the text; if one cannot be
  set, the text is not. A text of another program with one of them (a password
  manager's) reaches the app the user pastes it into with `EXTRA_IS_SENSITIVE`.
- **Limits.** A million UTF-16 units each way; a longer text is not exchanged.
  LF in the app, CRLF in Windows. HTML and styles are left out: another
  program's HTML can be large and carries addresses the user did not see.
  Texts are never logged.
- **Test**: the fifth run of `scripts/apps-windows-tests.py`
  (`samples/art-apps/Clips.java`), with the script as the other program, reads
  Windows' clipboard and its formats after each step. That the history (Win+V)
  leaves a marked text out is Windows' part and is not tested.
- **The right mouse button** reaches the app as a mouse's secondary button
  (`framework_surface.cpp`, `send_secondary`), so a text field opens its own
  context menu with Cut, Copy and Paste. The step "menu" of the same run
  presses it on a selected text, copies from the menu and reads Windows'
  clipboard. (Locally under Wine: passed, 22 December 2026.)

## What a process has before the app's first line (beta 11)

`HostProcessStart.apply()` does what `RuntimeInit.commonInit` does on a device, before any class of
the app runs: the full table of file types (`MimeMap`), the time zone supplier (NDK-HOST.md, "As on
a device"), `http.agent`, java.util.logging into the log, and the uncaught exception handlers.

- **An uncaught exception is always in the log** as "FATAL EXCEPTION: <thread>", also when the app
  put its own default handler in place. Crash reporters (Firebase Crashlytics) do that, and end the
  process with `System.exit(1)` when there was no handler before theirs; Bank Hapoalim ended so
  with nothing in the log. The report dialog reads that reason (`CrashSummary`).
- A default handler is there, as on a device. **Difference kept on purpose:** the original one ends
  the process, this one lets the thread end and the app stay.
- `ApplicationInfo.primaryCpuAbi` is the ABI whose libraries were extracted.

## What every phone answers (23 December 2026)

Apps ask these without a check, because no device fails them. An answer is
what a phone without the thing says, never a value of another maker's device;
nothing here answers for attestation or certification.

- **Packages.** `android` is a package (its permissions, groups, uid 1000), and
  Home resolves to it: the intent succeeds and the app stays in its window.
  Installation times are those of the app's files. The app's own installer
  sessions are an empty list and a new one is a `SecurityException`
  (`HostInstallSessions`). The installed lists have the app, `android`, the
  WebView, text to speech and the system apps.
- **Process and task** (`HostProcessInfo`, `HostTask`): running processes,
  memory from `/proc`, app tasks, running services; `finishAffinity`,
  `finishActivity(request)`, `finishAndRemoveTask`, `navigateUpTo`, `noHistory`
  and `FLAG_ACTIVITY_REORDER_TO_FRONT`. `moveTaskToBack` minimises the app's
  window; the task pauses and stops, and resumes when the window is shown again,
  as when the user minimises it (WINDOW-HOST.md, "Minimising"). It is false for
  an activity that is not the root when `nonRoot` is false, as on a device.
- **Services.** A service is bound once for each different intent, with
  `onRebind` when it asked for it.
- **Jobs** (`HostJobScheduler`): run by latency, deadline, network, period and
  backoff, with work items, `cancel` and `onStopJob`. They live as long as the
  process, in the background too (BACKGROUND-HOST.md), also persisted ones (WorkManager schedules its own again at start).
  Jobs for a content change or an idle device stay pending.
- **Downloads** (`HostDownloadProvider`, authority `downloads`): the original
  `DownloadManager` over a list in the app's own data (`.androdos/downloads.db`),
  HTTP and HTTPS in the app's process, redirects, retries, waiting for a
  network. The end is `ACTION_DOWNLOAD_COMPLETE`. A file in the shared Download
  folder also goes to the Windows user's (`HostPublicFiles`). No progress
  notification; a download stops with the app.
- **State broadcasts** (sticky): battery, connectivity, Wi-Fi, ringer mode, SCO.
  The battery is the PC's (GetSystemPowerStatus, asked every five seconds); a PC
  without one is a device on mains, 100 %.
- **Telephony and SIM listeners** are accepted and told "no service, idle".
  Device identifiers are a `SecurityException`, as since Android 10.
- **Settings and properties** (`HostSettingsProvider.defaults`,
  `system_properties.hpp`): the values of AOSP's SettingsProvider for the keys
  apps read; developer options and adb are off. `Build.MANUFACTURER`, `BRAND`
  and `MODEL` are AndroDos; there is no fingerprint or security patch.
- **Not there**: `android.settings.*` does not resolve in `resolveActivity`
  (starting it works), `mailto:` and `tel:` need the engine's desktop requests,
  Health Connect, AppSearch and BlobStore have no service.
- **Test**: `samples/art-apps/DeviceAnswers.java`, in the first run of
  `scripts/apps-windows-tests.py`. Passes on both servers (full gate [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)).
