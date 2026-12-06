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
