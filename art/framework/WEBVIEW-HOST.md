# WebView on Windows (A7): the WebView2 provider (milestones 0-2)

Goal: `android.webkit.WebView` works for ordinary apps (bank sign-in pages,
help pages, hybrid apps) inside the app's AppContainer, with Android's
behaviour: `WebViewClient`/`WebChromeClient` callbacks,
`addJavascriptInterface`, `evaluateJavascript`, `CookieManager`,
`WebSettings`, `file:///android_asset`, `content://` through
`shouldInterceptRequest`, several WebViews per app, and web data kept per app.

Status: milestone 0 (design and spike) merged; the owner chose provider (b)
on 8 December 2026. Milestones 1 and 2 are implemented on branch
`ccr-c55602af-jrd5ji-webview2`: see "Milestone 1", "Milestone 2", "The job
and the image check", "Minimum runtime version", "Evidence" and "Known gaps"
below. The options, the spike and the security discussion of milestone 0
are kept as they were written.

Spike result (runs 48039918719 and 48041285406, windows-2022 and windows-2025):
WebView2, the runtime already on both images, initializes, runs script and
renders a page from a process inside an AppContainer set up like the
engine's, with no added capability; all its processes stay in that
AppContainer with the app's SID. It cannot start under the engine's present
one-process job (`0x80070718`). Details in "The spike" below.

## What Android does (the part we keep in every option)

`android.webkit` in `framework.jar` is a thin API. `WebView`'s constructor
calls `WebViewFactory.getProvider()`, which (Android 16 sources, pinned
`frameworks/base` android-16.0.0_r1):

1. refuses privileged UIDs and requires `PackageManager.FEATURE_WEBVIEW`;
2. asks the `webviewupdate` system service (`IWebViewUpdateService`,
   `waitForAndGetProvider`) which provider package is current;
3. fetches that package's `PackageInfo` from the package manager (signatures,
   meta-data `com.android.webview.WebViewLibrary`), checks it, and builds a
   context with `createApplicationContext(..., CONTEXT_INCLUDE_CODE)` so the
   provider's dex is loaded into the app's class loader and its resources are
   added as a shared library;
4. loads the provider's native library through `WebViewLibraryLoader`
   (`nativeLoadWithRelroFile`, a JNI native of
   `frameworks/base/native/webview/loader`);
5. loads the fixed class
   `com.android.webview.chromium.WebViewChromiumFactoryProviderForB` (name from
   `WebViewFactoryProvider.getWebViewFactoryClassName()`) and calls its static
   `create(WebViewDelegate)`.

The provider then implements `WebViewProvider` for each `WebView`, plus
`CookieManager`, `WebStorage`, `GeolocationPermissions`, `ServiceWorker`,
tracing and statics. On a phone the provider is Chromium's `android_webview`
(the "Android System WebView" APK, BSD-3-Clause), drawn into HWUI through a
draw functor (`RecordingCanvas.drawWebViewFunctor`, HWUI's
`WebViewFunctorManager`), renderers in a separate isolated process
(`WebViewDelegate.isMultiProcessEnabled()` returns true in Android 16).

Every option below keeps steps 1-5 original: the host adds the
`webviewupdate` service and a provider package to `HostPackageManager`,
reports `FEATURE_WEBVIEW`, and registers the loader natives through
`MAKE_JNI_*`. The options differ only in what the provider package contains.
Today none of this exists in the engine. From reading the host code (not
run): `HostPackageManager` does not answer `hasSystemFeature`, so
`isWebViewSupported()` is false and `new WebView(...)` throws
`UnsupportedOperationException` at step 1.

## Options

Sizes below were measured on 8 December 2026 against Chromium `main` at
`6a1180164cb542d147ea48ac86f4ef55efb6cd03` (blobless clone, sparse checkout
of `android_webview/`), the CEF build index and the WebView2 SDK package.

### (a) Chromium's `android_webview` built for a Windows host

What it is: compile `android_webview` (AwContents, AwBrowserContext, the
`glue` that implements `WebViewProvider`) with Chromium's content layer for
`target_os = "win"`, keep its Java half running on ART.

- Size of the WebView layer itself: 1,767 files; 59,116 lines of C++
  (`*.cc`, `*.h`, tests excluded) and 80,253 lines of Java (tests excluded);
  per directory (C++ and Java together): `browser/` 51,554, `glue/` 13,263,
  `support_library/` 10,950, `nonembedded/` 8,168, `java/` 38,619. It
  depends on `content/` (17,015 files), `components/` (42,551 files), Blink
  (219,260 files), V8, `net`, `cc`, `gpu`, `ui` (523,405 files in the whole
  tree).
- What would have to be ported: `android_webview/BUILD.gn` imports
  `//build/config/android/*`, `//chrome/android/*` and `jni_zero`; its
  browser target depends on `components/embedder_support/android`,
  `components/safe_browsing/android`, `components/payments/content/android`
  and friends. The Android halves of `content/` (`content/browser/android`,
  `ui/android`, `base/android`), the JNI generator glue, the GPU path
  (`android_webview/browser/gfx`: `AwDrawFn`, `HardwareRenderer`,
  `gpu_service_webview` running viz/the command buffer on HWUI's RenderThread
  through the app's EGL context), and the process model (Android isolated
  renderer services spawned through the app zygote or `WebViewZygote`)
  all assume Android. Chromium has no `is_android && is_win` configuration:
  this is a new Chromium platform port, kept up to date with Chromium's
  release train (a new stable every 4 weeks).
- Estimate: the port of the platform glue is in the order of the WebView
  layer itself (tens of thousands of lines touched across `base`, `content`,
  `ui`, `gpu`, `android_webview`) plus a permanent rebase cost. This is the
  most expensive option and it is not "original code" either: it is
  original code made to do something upstream never did.

### (a') the original Android WebView provider on the engine (same source, built for Android x86_64)

What it is: build Chromium's `system_webview_apk` (or Trichrome) from
Chromium source for `target_os = "android"`, `target_cpu = "x64"`, unchanged,
and load it exactly as a phone does: the APK is the provider package,
`libwebviewchromium.so` is an x86_64 ELF loaded by the engine's ELF loader
(`art/windows/java/app_native.cpp`), its Java runs on ART.

- Fidelity: highest. It is the provider every Android phone runs; every
  `WebViewClient`/`WebChromeClient` callback, `addJavascriptInterface`'s
  threading, `CookieManager`, `WebSettings` defaults, `file:///android_asset`,
  `shouldInterceptRequest`, AndroidX `webkit` features (the support library
  boundary) behave as on Android because they are that code.
- Size: AOSP's `platform/external/chromium-webview` at android-16.0.0_r1
  carries Google's prebuilt `x86_64/webview.apk` of 134.0.6998.39:
  273,986,143 bytes. (Google prebuilts are for CI comparison only, never
  shipped; we would ship our own build of the same source.)
- What the engine needs that it does not have: the full bionic and a Linux
  syscall layer (the original-bionic research track of A4,
  `art/windows/NDK-HOST.md`; about 237 syscalls) because Chromium's base uses
  epoll, eventfd, futex, `memfd`/ashmem, `clone`, `prctl`, seccomp in the
  renderer; Android libraries it links (`libandroid` with `ANativeWindow`
  and `AHardwareBuffer`, `libEGL`/`libGLESv2`/`libvulkan`, `liblog`,
  `libjnigraphics`); the HWUI WebView functor (`WebViewFunctorManager`, the
  recording-canvas JNI for `nDrawWebViewFunctor` is already registered;
  the GL path runs over our ANGLE build); and a process model: either
  single-process WebView (renderer in the app process, at a security cost:
  web content then runs in the app's process; Chromium's glue reads
  `WebViewDelegate.isMultiProcessEnabled()`, which Android 16 hard-codes to
  true, so this needs that one framework method changed) or engine-launched
  isolated renderer processes (a second AppContainer process per renderer,
  Binder between them; the engine has in-process Binder only).
- Build cost: Chromium's own instructions require a Linux host for Android
  builds, at least 100 GB free disk, 8 GB RAM minimum ("more than 16 GB
  highly recommended"), and say "the more cores the better (20+ is not
  excessive) and lots of RAM ... (64 GB is not excessive)". A standard
  GitHub-hosted runner (see the spike's measured host facts below) has 4
  CPUs and 16 GB (its D: drive, 147-220 GB free, would hold the checkout),
  and a 6-hour job limit; a full WebView build does not fit. It needs a larger runner or a
  self-hosted builder (a cost the owner decides), with the outputs cached
  and pinned as ANGLE's are (`angle-windows.yml`).
- Updates: we rebuild from Chromium's stable branch every 4 weeks (security
  fixes ship in Chromium stable); our cadence would be the owner's build
  capacity.
- Isolation: as the engine's app process; with isolated renderers, as on
  Android.

### (b) A host `WebViewFactoryProvider` backed by Microsoft Edge WebView2

What it is: a provider package of our own (Java, plus a small JNI library)
whose `WebViewChromiumFactoryProviderForB` implements `WebViewProvider` on
top of the WebView2 runtime (the Evergreen runtime, Chromium-based,
serviced by Microsoft; Microsoft distributes it with Windows 11 and to
Windows 10 through updates, not checked on a client here; both Server
runner images have it). We never ship the runtime.

- Fidelity map (WebView2 Win32 API, SDK 1.0.4370.26):

  | Android | WebView2 | Notes |
  |---|---|---|
  | `loadUrl`, `loadData`, `loadDataWithBaseURL` | `Navigate`, `NavigateToString`, `NavigateWithWebResourceRequest` | base-URL semantics emulated through `WebResourceRequested` |
  | `evaluateJavascript` | `ExecuteScript` | both return the result JSON-encoded |
  | `addJavascriptInterface` (`@JavascriptInterface`, synchronous) | `AddHostObjectToScript` (COM `IDispatch`, sync proxies) + `AddScriptToExecuteOnDocumentCreated` shim for `window.<name>` | sync calls arrive on the host's STA thread, Android calls them on a background "JavaBridge" thread: the provider must hop to a Java thread; behaviour on frames/origins differs |
  | `postWebMessage`, `WebMessagePort` | `PostWebMessageAsJson/String`, `WebMessageReceived` | ports are emulated |
  | `shouldOverrideUrlLoading`, `onPageStarted/Finished` | `NavigationStarting` (cancel), `ContentLoading`, `NavigationCompleted`, `DOMContentLoaded` | redirect and same-document distinctions to map |
  | `shouldInterceptRequest` (`file:///android_asset`, `content://`) | `WebResourceRequested` with deferral; custom schemes through `CoreWebView2CustomSchemeRegistration` | `file://` interception to be verified in milestone 1 |
  | `onReceivedError`, `onReceivedHttpError`, `onReceivedSslError`, `onReceivedHttpAuthRequest`, `onReceivedClientCertRequest` | `WebErrorStatus`, `WebResourceResponseReceived`, `ServerCertificateErrorDetected`, `BasicAuthenticationRequested`, `ClientCertificateRequested` | the app answers for a bad certificate as on Android; without its answer the load stops |
  | `onJsAlert/Confirm/Prompt`, `onPermissionRequest`, `onCreateWindow`, `onConsoleMessage` | `ScriptDialogOpening`, `PermissionRequested`, `NewWindowRequested`, DevTools protocol events | `onShowFileChooser`, `onProgressChanged`: no direct event found |
  | `CookieManager` | `ICoreWebView2CookieManager` (per profile) | `setCookie(url, String)` needs header parsing |
  | `WebSettings` | `ICoreWebView2Settings*` (script, user agent, zoom, dialogs, status bar, password autosave, SmartScreen) | DOM storage, mixed content, cache mode, `allowFileAccess` have no direct switch |
  | multiple `WebView`s, `setDataDirectorySuffix` | several controllers per environment; one environment per user data folder | |
  | drawing in the view tree (transforms, alpha, clipping, overlap, `View.draw(Canvas)`) | windowed (child HWND) or composition (DirectComposition visual) hosting; no off-screen rendering into a texture in the stable API; `CapturePreview` is asynchronous PNG | the largest fidelity gap: a child HWND or a DComp visual is composed above/below the app's window frame, not inside HWUI's display list |

- Isolation and the AppContainer: this is what the spike answers (below).
- Size: nothing to ship but our provider (Java + JNI, small). The SDK's
  static loader links into it (BSD-style licence, `LICENSE.txt` of the SDK).
- Build cost: minutes (the spike builds in CI on both hosts).
- Updates and security fixes: Microsoft's Evergreen servicing (Edge's
  cadence, security fixes with Edge's), independent of us. The reverse side:
  the engine below `android.webkit` is not Android's and not under our
  control; behaviour can change under an app with a runtime update.
- The rule: this departs from "everything in original Android code" for the
  web engine below `android.webkit` (the framework above stays original). The
  web engine is still Chromium, but Edge's build, with Edge's features
  (SmartScreen, Edge user agent token) rather than Android WebView's.

### (c) CEF (Chromium Embedded Framework) built from source

What it is: a provider over CEF's C API. CEF is BSD-3-Clause
(Marshall A. Greenblatt; portions Google). Latest Windows stable in the
CEF build index: 156.0.34 (Chromium 156.0.8078.129), `windows64_minimal`
142,979,580 bytes compressed (standard distribution 290,248,800).

- Fidelity: like (b) for the API mapping (it is a desktop embedding API, not
  Android's), but CEF has off-screen rendering with D3D11 shared textures
  (`CefWindowInfo::shared_texture_enabled`, `OnAcceleratedPaint` handing a
  `HANDLE` for `OpenSharedResource1`), which fits a draw-into-our-surface
  model better than WebView2's hosting.
- Build cost: CEF from source is a full Chromium build plus CEF's patches
  (same machine requirements as (a'), on Windows). Not feasible on hosted
  runners; prebuilt CEF binaries are third-party builds we would ship.
- Updates: we rebuild and ship every Chromium stable (security fixes are
  ours to deliver).
- Sandbox: CEF's Windows sandbox expects to own its process tree (it links
  `cef_sandbox.lib` into the host executable); inside our AppContainer it
  meets the same nested-sandbox question as (b).
- The rule: departs from it like (b), and adds the shipping and patching
  burden of a browser.

### (d) Other candidates checked

- WebKit (WinCairo port) or GeckoView: different engines from Android's
  WebView; banking sites test against Chromium/Safari, not WinCairo; GeckoView
  is an Android embedding API of its own, not `android.webkit`. Same build and
  shipping burden as (c) with lower fidelity. Not recommended.
- Single-process mode of (a') as a first step: possible within (a') (see
  above), not a separate option.

## Owner decision (8 December 2026)

The owner approved all recommendations below: provider (b) over WebView2;
the job change with the image check; ask the user to install the runtime
when missing; a minimum runtime version (below it, ask to update). See
docs/CODEX-HANDOFF.md.

## Recommendation

Summary of the comparison:

| | (a) android_webview ported to Windows | (a') original Android WebView on the engine | (b) WebView2 provider | (c) CEF from source |
|---|---|---|---|---|
| Fidelity to Android WebView | high once done | exact (same code) | good API mapping, gaps (drawing in the view tree, `addJavascriptInterface` threading, some settings) | like (b), better drawing (off-screen textures) |
| Runs inside the app's AppContainer | to be built | to be built (process model open) | yes, proven by the spike (windowed hosting) | not tested; nested sandbox like (b) |
| What we ship | a Chromium build | a Chromium build (x86_64 APK about 274 MB) | our provider only | a Chromium build (about 143 MB compressed) |
| Build in CI | not on hosted runners | not on hosted runners | minutes | not on hosted runners |
| Security patches | ours, every 4 weeks | ours, every 4 weeks | Microsoft's Evergreen servicing | ours, every 4 weeks |
| Blocked on | a Chromium platform port | original bionic + syscall layer, Chromium build machine | owner's approval of the departure; job change | build machine; same departure |
| "Original Android code" rule | no (modified upstream) | yes | no, below `android.webkit` | no |

Recommendation: **(b), a host `WebViewFactoryProvider` over WebView2,
loaded by the original `WebViewFactory`**, for the product now; keep (a')
as the long-term faithful target. Reasons: it is the only option that runs
today inside the app's AppContainer with the app's SID and capabilities, per-
app data and the app's network permission, with no capability added and no
browser for us to build, ship or patch; banking sign-in pages, help pages and
hybrid apps need a current, patched Chromium more than they need Android
WebView's exact internals. (a') is the right end state and every step of
milestone 1 below except the provider itself is shared with it, so the work
is not lost if the owner later moves to (a').

What belongs to the owner (not decided here):

1. **The departure from "everything in original Android code"** for the
   web engine below `android.webkit` (WebView2's Chromium, Edge's build and
   features, Microsoft's servicing, behaviour changing with runtime updates).
   The framework above it stays original.
2. **The job change** the spike shows is required: apps that use WebView get
   a job that allows child processes (with the image check proposed above),
   instead of one process.
3. **Machines without the runtime** (Windows Server images that lag behind,
   LTSC/N editions, the runtime removed): ask the user to install
   Microsoft's Evergreen runtime, or report WebView as unavailable. We do
   not ship it.
4. **Whether to fund a Chromium build machine** (Linux, 20+ cores, 64 GB,
   ~100 GB disk) for (a'), and when; and whether a single-process WebView
   is acceptable there.
5. Whether a stale runtime is acceptable (2022 image: runtime a year behind
   Edge) or the product refuses WebView below a minimum runtime version.

If the owner rejects (b), the plan is (a') after the bionic/syscall layer
(A4 research track) and a build machine, with milestone 1 unchanged.

## The spike (milestone 0 evidence)

The most decision-relevant unknown was whether WebView2 can run from a
process inside an AppContainer like the engine's, or must be hosted by the
broker outside it (which would put each app's web content, cookies and
storage outside the app's SID). For (a') and (c) the unknown is build
capacity, which the spike measures as host facts rather than by building
Chromium.

Probe: `art/framework/webview/spike/webview2_spike.cpp` (public WebView2 API
only, SDK `Microsoft.Web.WebView2` 1.0.4370.26 pinned by hash in
`art/framework/webview2-spike.lock.json`, static loader, so no DLL to stage),
driven by `scripts/webview2-windows-spike.py` in its own workflow
`.github/workflows/webview2-spike-windows.yml` (no existing gate changed).
The launcher reproduces the attributes of the engine's app launch
(`engine/src/sandbox.cpp`) that matter here: a named AppContainer profile,
the `internetClient` capability or none, the engine's file ACL (protected
DACL, the app SID read/execute on the binaries, full control plus a low
mandatory label on the data folder), the engine's job flags
(`KILL_ON_JOB_CLOSE | ACTIVE_PROCESS | PROCESS_MEMORY(2 GiB) |
DIE_ON_UNHANDLED_EXCEPTION`) and the engine's six-variable environment. The
probe itself is not the engine: it shows what WebView2 does under those
conditions. Each WebView2 process is inspected from outside while the page
is up (token, AppContainer SID, integrity level, restricted token,
capabilities, job membership, command line).

What one probe run does, in order: runtime version; environment with an
explicit user data folder; a windowed controller in a visible window;
navigate to `https://appassets.androdos.test/index.html`, served entirely by
`WebResourceRequested` (no network; the role of `shouldInterceptRequest`);
the page posts a message (`chrome.webview.postMessage`); `ExecuteScript`
(`6*7` = `42`, `document.title`); a `fetch()` of a second intercepted
resource; `CapturePreview` decoded with WIC (red square and blue background
checked by pixel); `CookieManager` add and list; `localStorage` and a
`document.cookie` write (or, in a read run, both read back in a new process);
a second WebView in the same environment; a composition (DirectComposition)
controller; `https://example.com/` over the network; inspection; shutdown.

Results, run 48039918719 at affce34 and run 48041285406 at e381aa4, both on
windows-2022 and windows-2025 (`docs/validation/windows-webview2-appcontainer-spike-2026-12-08.json`):

| Variant | 2022 | 2025 |
|---|---|---|
| Outside any AppContainer (control) | renders, all steps | renders, all steps |
| AppContainer, no capability | renders; script, messages, interception, cookies, storage, 2nd WebView pass; `example.com` fails `HOST_NAME_NOT_RESOLVED` | same |
| AppContainer + `internetClient` | renders, all windowed steps; `example.com` loads ("Example Domain") | same |
| Same profile and data folder, new process (read) | `localStorage` and both cookies (`androdos_js`, `androdos_host`) read back | same |
| Engine's job (`ActiveProcessLimit` = 1) | environment object created, controller fails `0x80070718` (`ERROR_NOT_ENOUGH_QUOTA`): the browser process cannot start | same |
| Engine's job flags with `ActiveProcessLimit` = 64 | renders, all windowed steps; 9 processes ever in the job (the probe and 8 WebView2 processes), every WebView2 process in it | same |
| AppContainer + `internetClient`, full environment | renders (the engine's small environment is enough) | same |
| Another app's profile on app b's data folder (not ACL'd for it) | controller never completes (60 s), no data read; in run 48041285406 (in a job) the job ended its browser process and the profile was deleted | same |
| Shutdown (run 48041285406) | controllers closed, `BrowserProcessExited` with normal exit in 0.2-6.4 s, no WebView2 process left | same (0.2-0.3 s) |
| Composition controller inside an AppContainer | `CreateCoreWebView2CompositionController` returns `0x8000FFFF` (`E_UNEXPECTED`); outside it works (green pixel read back) | same |

Facts read from the artifacts:

- Runtime present on both images without installing anything: 2022 has
  WebView2 131.0.2903.86 (Edge browser 158.0.4370.45 beside it, so the
  image's runtime is a year behind the browser), 2025 has 158.0.4370.45 and a
  `System32\Microsoft-Edge-WebView` folder. The runtime folder grants
  `ALL APPLICATION PACKAGES` read/execute (and two capability SIDs), which is
  what lets an AppContainer process start it.
- Inside the AppContainer every WebView2 process runs in the app's own
  AppContainer, with the app's SID and exactly the app's capabilities (none,
  or `internetClient`): the browser process and the network service utility
  (`--service-sandbox-type=none`) at low integrity; Chromium's own sandbox
  still applies within it: renderers and the storage service utility have a
  restricted token at untrusted integrity, the GPU process a restricted
  token at low integrity. Seven WebView2 processes per app with one page
  (browser, GPU, network, storage, two renderers, crashpad). No less
  privileged (LPAC) tokens were used.
- No capability beyond what the app already has was needed to start, run
  script and render. The web engine's network follows the app's
  `internetClient` exactly like the Java network gate (A7): without it DNS
  fails.
- Web data is per app: the data folder carries only the engine's ACL after
  the runs (WebView2 added no ACE of its own), another app's SID cannot use
  it, and data survives the process. The failure mode for a foreign profile
  is a hang, not an error code, so the provider needs its own timeout.
- The engine's present job forbids it: with one active process WebView2
  cannot start its browser process. Allowing more processes is required.
- Windowed hosting (a child HWND of the app's window) works inside the
  AppContainer; visual hosting does not (unpackaged AppContainer process,
  both hosts). Pixels: the red square is exactly (255,0,0) and the
  background (0,128,255) on both hosts, Hebrew text drawn.
- Runner capacity for building Chromium/CEF/(a'): 4 logical CPUs and 16 GB
  RAM on both images in all four jobs; free disk varied by VM: 26.9-79.6 GB
  on C: and 147-219.9 GB on D:; the hosted job limit is 6 hours.
  Disk would suffice on D:, CPU does not (Chromium asks for 20+ cores to be
  practical).
- Not proven: a real (non-Server) Windows 10/11 client, a hardware GPU, the
  engine itself hosting WebView2 (the probe reproduces its sandbox, it is not
  the engine), input/IME/accessibility through the child window, behaviour
  when the Evergreen runtime updates while an app runs.

### Security cost of running WebView2 in the app's AppContainer

- The app's job must allow child processes (the engine sets one today). With
  more than one, code in the app (including native code) could start other
  executables readable by AppContainers (System32 tools), still confined to
  the same AppContainer, capabilities, job memory limit and kill-on-close.
  Compensating control (built in milestone 2, "The job and the image check"
  below): the engine listens to the job's new-process notifications and
  terminates any process whose image is not the verified
  `msedgewebview2.exe` of the admitted runtime folder (signed by Microsoft),
  and keeps the limit at 16; only apps that ask for WebView get more than one
  process.
- No new capability is added to the app AppContainer profile. The runtime
  folder's ACL is Windows' own.
- WebView2 writes crash reports under the app's data folder
  (`EBWebView\Crashpad`); they stay in the app's data.

## Milestone 1 (implemented): the original WebViewFactory path

Shared by (b) and (a'): all original framework code, host services only. No
framework patch and no reflection shortcut: the app's `new WebView(context)`
goes through the original `WebView.ensureProviderCreated` ->
`WebViewFactory.getProvider()`.

1. **The zygote step.** `HostActivityLauncher.prepare` calls the original
   `WebViewFactory.prepareWebViewInZygote()`, as `ZygoteInit.preload` does.
   It runs `System.loadLibrary("webviewchromium_loader")` (bound to the
   engine module by the Windows loader, `art/windows/vm/loader_platform.cpp`,
   as `libstats_jni.so` is) and `nativeReserveAddressSpace(1 GiB)`, which
   answers true and reserves nothing: there is no RELRO sharing between apps
   (one app per process).
2. **`FEATURE_WEBVIEW` and the provider package.** `HostPackageManager`
   answers `hasSystemFeature("android.software.webview")` with true when the
   runtime carries the provider, and knows a second package,
   `com.androdos.webview` (`HostWebViewProvider`): a system app in the
   runtime's read-only `/system` (`system/app/AndroDosWebView/AndroDosWebView.apk`
   beside the app's `app.apk`, its library in
   `/system/app/AndroDosWebView/lib/x86_64`), its own UID, read by the
   original `PackageParser` (its meta-data
   `com.android.webview.WebViewLibrary` = `AndroDosWebView2.dll`) with its
   signing certificates collected as the package manager does for system
   APKs (`collectCertificates(pkg, true)`; the APK's v2 signature is verified
   by the official apksigner when it is built and its SHA-256 is checked
   before it is staged).
3. **`webviewupdate`.** `HostWebViewUpdateService` (an
   `IWebViewUpdateService.Default`, registered in `HostServiceManager`):
   `waitForAndGetProvider` answers `STATUS_SUCCESS` with that package (or
   `STATUS_FAILED_LISTING_WEBVIEW_PACKAGES` without a staged provider);
   `addPackageDependency` is accepted and recorded. The pinned framework has
   `update_service_ipc_wrapper` off, so the original
   `WebViewFactory.getUpdateService()` path is the one taken.
4. **A second package with code and resources.** The original
   `getWebViewContextAndSetProvider` fetches the package with signatures and
   meta-data, verifies it against the service's answer and calls
   `createApplicationContext(ai, CONTEXT_INCLUDE_CODE |
   CONTEXT_IGNORE_SECURITY)`; the original `LoadedApk` makes the provider's
   class loader. Its resources are a shared library
   (`aapt2 link --shared-lib`, as Android's WebView APK) and the pinned
   framework has `register_resource_paths` on: the original
   `Resources.registerResourcePaths` adds them to every `Resources` of the
   app. The provider proves it by finding its package id in the app's
   AssetManager (`WebViewDelegate.getPackageId`) and reading its own string
   through it.
5. **`WebViewLibraryLoader`'s natives** (`art/windows/java/framework_webview.cpp`,
   all three through `MAKE_JNI_NATIVE_METHOD`): `nativeLoadWithRelroFile`
   finds the library named by the meta-data in the provider class loader's
   library directories (`BaseDexClassLoader.getLdLibraryPath()`, its linker
   namespace on Android), loads it, and binds the provider's own natives
   (`com.androdos.webview.WebView2Native`, three, through `MAKE_JNI_*`) on
   the provider's class, as Chromium binds its natives when its library loads
   into that namespace. `nativeCreateRelroFile` (the system server's RELRO
   creator) answers false.
6. **The provider's factory.** The pinned framework has `use_b_entry_point`
   off: `WebViewFactory` loads
   `com.android.webview.chromium.WebViewChromiumFactoryProviderForT` (the
   name is the framework's contract; the class is ours) and calls
   `create(WebViewDelegate)` by reflection, as on a phone.

Acceptance (in `scripts/webview-windows-tests.py`, both hosts): the host
call log contains, in order, `package.hasSystemFeature android.software.webview -> true`,
`webviewupdate.waitForAndGetProvider -> com.androdos.webview status=success`,
`activity.addPackageDependency com.androdos.webview`,
`package.getPackageInfo com.androdos.webview flags=...`; the engine reports
`nativeReserveAddressSpace` and `nativeLoadWithRelroFile lib=AndroDosWebView2.dll
path=/system/app/AndroDosWebView/lib/x86_64/AndroDosWebView2.dll ... natives=3
result=0`; the provider's `create` runs exactly once, with an
`android.webkit.WebViewDelegate`, the loaded package
`com.androdos.webview@1`, its resources found in the app's AssetManager, and
a call stack that contains, in order,
`WebViewChromiumFactoryProviderForT.create` <- `Method.invoke` <-
`WebViewFactory.getProvider` <- `WebView.getFactory` <-
`WebView.ensureProviderCreated` <- `WebView.<init>`.

Natives added: 6, all through `MAKE_JNI_NATIVE_METHOD` (3 of
`android.webkit.WebViewLibraryLoader`, 3 of `com.androdos.webview.WebView2Native`);
none is `@CriticalNative`.

## Milestone 2 (implemented): the provider over WebView2

Pieces:

- **Provider package** (`art/framework/webview/provider`, built by
  `scripts/webview-provider-build.py` against the source-built boot jars and
  the audited framework class jar, converted with the pinned D8): Java only.
  `Provider` (`WebViewFactoryProvider`, statics, `CookieManager`, the other
  singletons), `View2` (one per `WebView`: `WebViewProvider`, its
  `ViewDelegate` and `ScrollDelegate`), `Settings` (`WebSettings` with
  Android WebView's defaults), `Engine` (process-wide state, threads).
- **Its library** `AndroDosWebView2.dll` (`art/framework/webview/bridge`,
  MSVC on the Windows runner, `scripts/webview-bridge-windows-build.py`):
  the public WebView2 API with the SDK's static loader
  (`art/framework/webview2-sdk.lock.json`, the spike's package and hash; the
  SDK's licence is shipped beside the library as `NOTICE.WebView2-SDK.txt`).
  It talks to the engine only through a C interface
  (`androdos_webview2_abi.h`): JNI on Windows ART uses the System V
  convention and every native must go through `MAKE_JNI_*`, which only the
  engine's clang build has, so the JNI side lives in
  `framework_webview.cpp` and the WebView2 side in the DLL.
- **The engine's part** outside the AppContainer: `engine/src/webview_job.cpp`
  ("The job and the image check").

How it works:

- **One environment per app**, created when a `WebView` first has a place in
  an attached window (or on the first `CookieManager` call), not when it is
  constructed: an app that only constructs a WebView (Markor does, in
  `Application.onCreate`) never loads WebView2 into its process and keeps
  its one-process job. The runtime folder the engine admitted (passed as
  `ANDRODOS_WEBVIEW_RUNTIME`, used as WebView2's browser executable folder,
  so the process the app starts is the one the engine checks; draft for
  merge, 9 December: that variable is in the process's Windows environment
  only, never in the app's `System.getenv`; the provider asks
  `com.androdos.host.HostWebViewRuntime.admitted()`, an engine native that
  gives the decision and version without the folder, and the engine starts
  WebView2 from the folder it admitted), the user data
  folder `<dataDir>/app_webview` (`app_webview_<suffix>` with
  `WebView.setDataDirectorySuffix`), the app's locale as WebView2's language,
  the custom scheme `content` (secure, any origin) for `content://` URLs.
- **One windowed controller per `WebView`**, created on the engine's window
  thread (an STA with a message loop that owns the activity windows) as a
  child of the activity's Win32 window: a host child window placed on the
  view's visible part (its `getGlobalVisibleRect`, so scrolling containers
  clip it) with the controller at the view's position in it (its
  `getLocationInWindow`; for a dialog, the dialog's position in its
  activity's window). A pre-draw, scroll and layout listener moves, resizes,
  shows and hides it with the view; the activity's window gets
  `WS_CLIPCHILDREN` so its own GDI frame does not paint over the page.
- **Threads, as Android documents them:** every `WebView` call and every
  `WebViewClient`/`WebChromeClient` callback on the `WebView`'s thread; the
  methods of `addJavascriptInterface` objects on one "JavaBridge" thread
  while the page waits for their result; `shouldInterceptRequest` on a
  "WebViewIO" thread. WebView2 events arrive on the window thread, which
  only hands them to these threads (it never waits for a Java thread, so the
  UI thread can wait for it, as `CookieManager.getCookie` does).
- **The app's files** (`file:///android_asset`, `file:///android_res`,
  `file://` when `setAllowFileAccess`) are served under
  `https://appassets.androdos.test/` (WebView2 offers no `file://` hook,
  the spike served this origin with no network): `loadUrl` maps the Android
  URL to it and every URL the app sees (`onPageStarted`, `onPageFinished`,
  `getUrl`, `shouldInterceptRequest`, `shouldOverrideUrlLoading`, console
  sources) is mapped back. Every request to that origin and every
  `content://` request asks the app's `shouldInterceptRequest` first (with
  the Android URL), then the provider serves the asset, resource, file or
  `ContentResolver` stream itself. A page of another origin cannot load
  them (Referer/Origin check), as Android's WebView refuses `file://` and
  `content://` to web pages. When the app's client overrides
  `shouldInterceptRequest`, every request asks it (WebView2 defers the
  request until the app answers).
- **Navigation:** `loadUrl` (with extra headers through
  `NavigateWithWebResourceRequest`), `postUrl`, `loadData` (Chromium's
  `data:` URL form), `loadDataWithBaseURL` (the document is answered with the
  data under the base URL, so it gets the base URL's origin), `javascript:`
  URLs, `reload`, `stopLoading`, `goBack`, `goForward`. When the app's client
  overrides `shouldOverrideUrlLoading`, a navigation the page starts (and a
  redirect) is stopped in WebView2's `NavigationStarting`, the app decides
  on its thread, and the provider starts it again if the app lets it go, but
  only once WebView2 has reported the stopped one's end: asked for before that,
  the load was lost and the page stayed empty (a page that redirects). The
  app's own loads and history navigations are never asked, as on Android.
- **Callbacks:** `onPageStarted` (content loading), `onPageFinished`,
  `onReceivedError` (WebView2's error status mapped to `ERROR_*` codes and
  Chromium's `net::ERR_*` descriptions), `onReceivedHttpError`,
  `onReceivedTitle`, `onProgressChanged` (10/40/80/100 from the navigation
  events), `onConsoleMessage` (DevTools `Runtime.consoleAPICalled` and
  `exceptionThrown`; when the client does not take it, it is logged as
  Chromium's "chromium" lines), `DownloadListener` (the download is
  cancelled in WebView2 and handed to the app).
- **JavaScript:** `evaluateJavascript` (`ExecuteScript`, the JSON result on
  the app's thread). `addJavascriptInterface`: from the next page load, a
  script in every frame defines `window.<name>` with the object's
  `@JavascriptInterface` methods (all public methods below API 17); each
  call is a synchronous request the provider answers after running the
  method on the JavaBridge thread (arguments converted to the parameter
  types, results as JavaScript values, a Java exception becomes a
  JavaScript `Error`). `removeJavascriptInterface` takes the script away.
  A page's Content-Security-Policy governs these requests, which it does not
  on Android: a page that allows only its own address (Tauri, Cordova and
  others write `connect-src 'self'`) is called at its own address instead
  (`/__androdos_bridge__/`, answered by the provider, never sent). Where the
  policy allows not even that (`connect-src 'none'`), or a service worker
  would get the request, the call goes as a `prompt()` whose message starts
  with a random key of the view: the provider answers it itself on the
  JavaBridge thread and nobody sees it ("Script dialogs"). It opens nothing
  new: every frame has the object anyway, and a page that learns the key can
  make only the same calls. Not covered: a frame that may not show dialogs
  either (a sandbox without `allow-modals`; Chromium also lets no frame of
  another site than its page show one).
- **Script dialogs** (22 December 2026): `alert`, `confirm`, `prompt` and the
  question before a page is left (WebView2's `ScriptDialogOpening`; its own
  dialogs are off) go to the app's `WebChromeClient` (`onJsAlert`,
  `onJsConfirm`, `onJsPrompt`, `onJsBeforeUnload`) on the `WebView`'s thread
  while the page waits. When the client returns false, Android's own dialog
  shows (`JsDialogHelper`); without a client, or outside an activity, the
  answer is cancel, as on a phone.
  Gate: `assets/dialogs.html` of the fixture, with pixels of the page under
  Android's dialog. Passes on both servers ([51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)); the page and the interface's
  script ran in Chrome 158 on Linux, with DevTools answering the dialogs.
- **The app's dialogs and popups over the page:** they are drawn in the
  activity's window, so the page's child window gets holes where they are
  (`SetWindowRgn`), and takes no mouse while one of them takes every touch.
  The view looks when its window loses or gets the focus and ten times a
  second while something is over it.
- **Input:** a click or a touch the window's input path gives the
  `WebView` (the engine's Android `MotionEvent`s) reaches the page as
  trusted mouse input through the DevTools protocol
  (`Input.dispatchMouseEvent`); the wheel as `mouseWheel`. The view is
  focusable (also in touch mode) and is a text editor: the host input
  method binds its `InputConnection`, and committed text (Hebrew from the
  Windows keyboard layout included) goes to the focused element as an IME
  commit (`Input.insertText`, composing text as `Input.imeSetComposition`);
  Backspace, Delete, Enter, Tab, arrows, Home, End and page keys as DOM key
  events. While the view has focus the page behaves as focused
  (`Emulation.setFocusEmulationEnabled`) without taking Windows' focus from
  the app's window. A real mouse and keyboard on the WebView2 child window
  reach Chromium directly, with Windows' own IME.
- **Back and Forward:** the wheel over a page goes to Edge's own window, and
  after a click in the page so does the keyboard, so the app's window sees
  neither a swipe on the touchpad nor Escape there (in beta 9 neither did
  anything). The bridge watches in the page (`swipe_script.h`): a script in a
  JavaScript world of its own (`Page.addScriptToEvaluateOnNewDocument` with a
  `worldName`), which reports through a binding that exists only in that world
  (`Runtime.addBinding` with `executionContextName`). The page sees neither,
  `IsWebMessageEnabled` stays off, and only the user's own events count
  (`isTrusted`): a page cannot press Back. The rules are the window's
  (WINDOW-HOST.md, "Back"); an element or page that can scroll that way, and a
  page that takes the wheel (`preventDefault`), keep the swipe. It works with
  JavaScript off too. Escape, Alt with an arrow, a keyboard's Back and Forward
  keys (`AcceleratorKeyPressed`) and the mouse's side buttons go the same way.
  Back is always the app's Back key: it goes a page back if the app does so.
  Forward is the app's `KEYCODE_FORWARD`; when the app does not take it, the
  page goes forward if it can. Edge's own swipe through its history
  (`IsSwipeNavigationEnabled`) is off: it would be a second step the app does
  not know of. The page no longer gets Escape, as on a phone, where Back is
  never the page's. Known gap: a frame of another site (its own process) has
  no such script, so a swipe that starts over one does nothing.
- **`WebSettings`:** JavaScript on/off, the user agent, DOM storage (without
  it `window.localStorage` and `sessionStorage` are null, Android's default),
  zoom controls, file and content access; the others are kept and reported
  back. **User agent:** Android WebView's form,
  `Mozilla/5.0 (Linux; Android 16; <model> Build/<id>; wv) AppleWebKit/537.36 (KHTML, like Gecko) Version/4.0 Chrome/<major>.0.0.0 [Mobile ]Safari/537.36`,
  with the runtime's Chromium major version and "Mobile" below a 600 dp
  smallest width, for `WebSettings.getDefaultUserAgent`,
  `getUserAgentString`, `navigator.userAgent` and the HTTP header.
- **`X-Requested-With`:** the app's package name on the app's main
  documents (document requests to the network), as Android's WebView sent it
  before Chromium's 2023 deprecation; today's Android WebView sends it only
  to origins an app allow-lists through AndroidX, which this provider does
  not offer, so this is a deliberate choice for sites that look for it.
- **`CookieManager`:** the WebView2 profile's cookie manager
  (`setCookie` with Set-Cookie syntax, `getCookie` synchronous, removals,
  `hasCookies`); before the app's first `WebView` it is reached through a
  never-shown controller.
- **Pop-ups and permissions:** `target=_blank` and `window.open` load in
  the same view (Android without `setSupportMultipleWindows`); camera,
  microphone, location and notification requests are denied (Android's
  default `WebChromeClient`).
- **The end of the app:** after its activities ended and before the VM
  goes, the engine closes every controller and waits (at most 20 s) until
  WebView2's browser process has exited, so cookies and web storage are on
  disk (`ANDRODOS_WEBVIEW_SHUTDOWN`). An app that started WebView2 without
  ever asking for a controller (only `CookieManager`, say) holds nothing in
  a page: no wait (`browser_exited=2`), and the engine ends the browser with
  the app's job.

### A WebView outside any window

An app may load a page in a WebView it never puts on screen, only to run the
page's script (BookLibrary decodes DjVu pages this way). Such a view has no
place in a window, so its controller used to wait for ever. Now a page (or a
script) that is still waiting half a second after it was asked for gets a
controller whose host is a hidden top-level window of its own
(`View2.detachedStart`, `create_view` with no window). The page counts as
visible, so its timers run at their pace. When the view is attached after all,
the bridge moves the host window into the activity's (`attach`, `SetParent`);
the same call moves a view to another activity's window. Drawing a detached
WebView into the app's own canvas is still not supported.

## The job and the image check

Owner decision 2 of 8 December 2026, in `engine/src/webview_job.cpp` with a
few lines in `run_child` (`engine/src/sandbox.cpp`):

- Every `run-app` process starts in its job with **one** active process, as
  before. The engine gives it two events (inherited handles: one it may only
  signal, one it may only wait on; `ANDRODOS_WEBVIEW_JOB`).
- The provider signals the first when the app starts its WebView2
  environment (a WebView shown, or CookieManager used). Only then, and only if the engine admitted a runtime, the
  engine raises the job's limit to **16** active processes (the app and
  WebView2's browser, GPU, network, storage, crashpad and renderer processes;
  the spike saw 8 WebView2 processes for one page) and answers. An app that
  never uses WebView keeps one process for its whole run; the run's proof
  says so (`webview.requested=false`, `widened=false`,
  `job_process_limit=1`), and the existing gates require it for the resource
  fixture and all three real apps (`require_one_process_job`). Markor
  constructs a `WebView` and never shows it, so it reaches the provider but
  not WebView2; KeePassDroid and MetroVault never reach `WebViewFactory`.
- From the start, the engine reads the job's completion port. Every process
  that joins the job other than the app itself (`JOB_OBJECT_MSG_NEW_PROCESS`)
  is inspected: its image must be the very `msedgewebview2.exe` the engine
  verified (same volume, file id, size and last-write time), and the job must
  have been widened. Any other process is terminated (exit code
  `0x4144574B`); a process the engine cannot open is fought for (as its
  owner the engine resets its DACL) and, if it still cannot be ended or
  inspected, the whole job ends (fail closed). Each admitted process's token
  is checked to be in the app's AppContainer (`allowed_in_app_container`).
  Every process created by a process of the job starts in the job (no
  breakaway), so nested jobs (Chromium's sandbox makes them) cannot hide one.
- The runtime is verified once per launch: found through EdgeUpdate's
  registration (`pv`, `location`, machine-wide and per user) and the
  standard folders, `msedgewebview2.exe`'s file version equal to its version
  folder, a valid Authenticode signature (`WinVerifyTrust`, no network),
  signer organisation "Microsoft Corporation" and a chain ending in a
  Microsoft root.
- Limits of the check: a process runs until the engine has seen its
  notification (milliseconds), still inside the app's AppContainer, job and
  capabilities. `msedgewebview2.exe` started by app code with its own command
  line runs Microsoft's code with the app's rights only (anything it would
  start is checked in turn).
- After the app ends, whatever remains of its job is ended before its
  output streams are drained.

**Language (owner decision of 8 December 2026).** This component is C++ in
the existing engine, not new Rust, because it parses nothing an app
supplies: its inputs are kernel job notifications (a process id), the
kernel's image path for that process, file identities and Authenticode
results computed by Windows, registry values written by Microsoft's
installer, and one event signal. The app decides which executable it starts,
but the engine only compares that file's identity with the verified one; it
never reads the file's content or any data the app wrote. The data path of
the WebView itself (pages, requests, cookies) stays inside the AppContainer.

## Minimum runtime version

**156.0.0.0** (`kWebViewMinimumVersion`; also the environment's
`TargetCompatibleBrowserVersion`). Reason: security. WebView2 is Microsoft's
Chromium build and is patched only in current releases: on 8 December 2026
stable is 158 (both runner images' Edge and the 2025 image's runtime are
158.0.4370.45) and the oldest major still receiving Microsoft's security
fixes is the previous Extended Stable, 156. A runtime below it has known,
unpatched Chromium vulnerabilities, so the engine refuses it rather than put
an app's sign-in pages on it. The APIs the provider uses exist in every
runtime from 101 on, so the floor is set by security, not features. The
floor has to follow Edge's releases: it is to be raised with every Extended
Stable (every 8 weeks), in `webview_job.cpp` and in the lock's note.

Below it, and without a runtime, the app keeps running and never crashes
(on a phone without WebView, `new WebView` would throw): the provider still
loads (milestone 1 is independent of the runtime), each `WebView` draws a
message in the app's language (Hebrew,
English, French) asking to install or update Microsoft Edge WebView2
Runtime, `loadUrl` and friends report `onPageStarted`, `onReceivedError`
(`ERROR_UNKNOWN`, "net::ERR_FAILED (AndroDos WebView unavailable: <reason>)")
and `onPageFinished`, `evaluateJavascript` answers `null` (the JSON text, as
WebView always does: Open Grind parses it without a check), `CookieManager`
answers nothing, and the engine never widens the job. The user gets one line
on the engine's error stream (for the manager to show):

```
ANDRODOS_WEBVIEW=unavailable reason=no-runtime install=https://go.microsoft.com/fwlink/p/?LinkId=2124703
ANDRODOS_WEBVIEW=unavailable reason=runtime-too-old version=131.0.2903.86 install=https://go.microsoft.com/fwlink/p/?LinkId=2124703
```

**CI and the windows-2022 image.** That image carries runtime 131.0.2903.86,
about two years older than 156. The gate first runs the fixture on it as
shipped (the `runtime-too-old` path above, required), then updates the
runtime as a user's Windows would: Microsoft's Evergreen bootstrapper (and,
if that leaves it old, the Evergreen standalone installer), each checked to
carry a valid Microsoft Authenticode signature before it runs, then records
the version before and after. The windows-2025 image already carries 158.
The `no-runtime` path is run on both hosts with a test-only fault of the
engine's detection (`ANDRODOS_WEBVIEW_TEST=no-runtime`, exact value only).

## Evidence (milestones 1 and 2)

Run 48151475757 (all nine probes, commit 5a0c69f: the WebView branch with
main bbfe682 merged) passed on windows-2022 (Windows Server 2022 20348,
image 20261129.381.1) and windows-2025 (Windows Server 2025 26100, image
20261129.326.1); the compiler and dex2oat run on that commit is 48151482846
(its first attempt stopped in the build on an HTTP 503 from the AOSP source
server and was re-run). Before the merge and the late start of WebView2,
run 48111831395 (f1b0213) had passed on both hosts with the same WebView
results. Every number below was read from the two hosts'
`windows-webview-results/report.json` and run logs and
`windows-app-results/report.json`;
`docs/validation/windows-webview-provider-2026-12-08.json` keeps them.
The gate is `scripts/webview-windows-tests.py`, run by the workflow step
"Run the WebView fixture with run-app inside AppContainer"; the fixture is
`samples/art-webview` (a real signed APK whose activity calls
`new WebView(this)`).

**Runtime.** windows-2025 carries 158.0.4370.45. windows-2022 carries
131.0.2903.86: the gate runs the fixture on it first (required:
`ANDRODOS_WEBVIEW=unavailable reason=runtime-too-old version=131.0.2903.86`,
the placeholder drawn, `onReceivedError`, the job at one process), then
updates it with Microsoft's Evergreen bootstrapper (SHA-256 10fd2720...,
Authenticode `Valid`, signer Microsoft Corporation; 58 s) to
158.0.4370.61. On both hosts a test-only fault of the engine's detection
gives `reason=no-runtime` with the same required behaviour.

**Milestone 1 (both hosts).** The call log of the original path:
`package.hasSystemFeature android.software.webview -> true`,
`webviewupdate.waitForAndGetProvider -> com.androdos.webview status=success`,
`activity.addPackageDependency com.androdos.webview`,
`package.getPackageInfo com.androdos.webview flags=0x...`;
`nativeReserveAddressSpace bytes=1073741824` (zygote step);
`nativeLoadWithRelroFile lib=AndroDosWebView2.dll path=/system/app/AndroDosWebView/lib/x86_64/AndroDosWebView2.dll ... natives=3 result=0`;
`create(WebViewDelegate)` once, entry
`WebViewChromiumFactoryProviderForT`, the provider package's resources in
the app's AssetManager (`package_id=0x2 name=AndroDos WebView`), and its
callers, required in this order:
`WebViewChromiumFactoryProviderForT.create <- Method.invoke <- WebViewFactory.getProvider <- WebView.getFactory <- WebView.ensureProviderCreated <- WebView.setOverScrollMode <- View.<init> ... WebView.<init> <- com.androdos.webviewfixture.WebViewActivity.onCreate <- Activity.performCreate <- ...`.

**Milestone 2 (both hosts, runs 1 and 2; run 1 without internetClient,
run 2 with it).**

| Required by the gate | windows-2022 | windows-2025 |
|---|---|---|
| Job widened to 16 on the app's request; WebView2 processes admitted, all in the app's AppContainer | 11 / 10 | 11 / 10 |
| Foreign child (cmd.exe, run 1): killed by the engine before CreateProcessW returned (error 5), one kill, no other | pid 1040 | pid 3084 |
| Hebrew asset page (`file:///android_asset/index.html` served at `https://appassets.androdos.test/android_asset/`), title, progress 100 | yes | yes |
| Pixels of the page (red, blue, green and white points) in the window as composed and as on screen | yes | yes |
| JS -> Java (`AndroDos.*` on the JavaBridge thread), Java -> JS (`evaluateJavascript` result with Hebrew, on the main thread) | yes | yes |
| Click on a page button reported by the page (trusted) | yes | yes |
| Hebrew typed into the page's `<input>` (שלום, reported per letter) | yes | yes |
| `shouldInterceptRequest` for the asset (WebViewIO thread) and `content://` (an image 3x2) | yes | yes |
| `shouldOverrideUrlLoading` (main thread), `onPageStarted`/`onPageFinished`, `onReceivedTitle`, console message | yes | yes |
| Network: run 1 `net::ERR_NAME_NOT_RESOLVED` for example.com; run 2 "Example Domain" | yes | yes |
| Cookie set in run 1, read in run 2 (`androdos_cm=persist-1`); `localStorage` empty in run 1 (fresh profile), which stores `persist-1`; run 2 reads it and stores `persist-2` | yes | yes |
| User agent `...; wv) ... Chrome/158.0.0.0 ...` (page and header), `X-Requested-With: com.androdos.webviewfixture` | yes | yes |
| Back after the network page: back on the asset page, `canGoForward` | yes | yes |
| WebView2 closed before the app ended (`browser_exited=1`), no process of the job left | yes | yes |

**The real apps keep one process.** Every other `run-app` process of the
run kept one process (`requested=false`, `widened=false`,
`job_process_limit=1`, required): the framework probe's resource fixture
and Markor, KeePassDroid (3 CPU + 3 GPU runs each) and MetroVault (1 CPU +
1 GPU) on both hosts. Markor's `ApplicationObject.onCreate` constructs a
`WebView` (seen in the provider's caller chain): it reaches the provider
(`create(WebViewDelegate)` once, `ANDRODOS_WEBVIEW=available`) but never
shows the view, so WebView2 never starts in its process.

**Why WebView2 starts late (runs 48090949714 to 48128340945).** While the
provider still started WebView2 when a `WebView` was constructed, four of
about 60 GPU app runs ended in Skia's GL backend on HWUI's RenderThread:
48090949714 windows-2025 Markor GPU run 1 (heap corruption detected in
`GrProcessor::operator delete` during `GrDrawingManager::flush`);
48102494396 windows-2025 Markor GPU run 2 (a call to 0x100000000 in
`GrGLSLProgramBuilder::emitAndInstallXferProc`) and KeePassDroid GPU run 3
(a call to 0 in `gen_key` under `GrGLGpu::ProgramCache::findOrCreateProgram`);
48128340945 windows-2022 Markor GPU run 1 (the second signature again).
Three were Markor, whose process then held a WebView2 environment it never
used; five green runs of the main and libc branches ran the same apps
without one. Since 878b237 WebView2 starts only for a shown WebView (or
CookieManager), Markor's process no longer loads it, and 48151475757 ran
all 14 GPU app runs on both hosts without a crash. The mechanism is not
known: the KeePassDroid crash (no WebView in its process) is not explained,
and a WebView shown on the GPU path is not gated (the WebView fixture runs
on the CPU path). A full page heap run (48111895732) could not reach the
apps: under page heap the framework probe's GPU window host exhausts its
512 MiB job memory (`std::bad_alloc` in its presenter thread). Also seen
once (48120633950, windows-2025): the existing resource fixture's product
run 2 counted its click (`clicks=2`) but its capture after the click
equalled the one before ("Click not shown"); CPU path, one-process job, no
WebView; not seen since.

## AndroidX WebKit glue (M3 round 4, merged at f78fc61)

AndroidX WebKit (androidx.webkit) reaches a WebView provider through the
"support library glue" Chromium's WebView APK carries: it loads
`org.chromium.support_lib_glue.SupportLibReflectionUtil` from the
provider's class loader and calls `createWebViewProviderFactory()`, then
talks to the provider through InvocationHandlers named by its own boundary
interfaces (`org.chromium.support_lib_boundary`). Without the class AndroidX
treats every feature as unsupported and throws UnsupportedOperationException
from calls an app makes without checking (FOSS Browser and Privacy Browser
at start, matrix run 49369399500). The provider now carries the class
(`provider/java/org/chromium/support_lib_glue`, the boundary in
`com.androdos.webview.SupportLib`) and lists two features.
DOCUMENT_START_SCRIPT (AndroidX looks it up as `DOCUMENT_START_SCRIPT:1`): WebViewCompat.addDocumentStartJavaScript is WebView2's
AddScriptToExecuteOnDocumentCreated, with the origin rules tested in the page
(Webmini refuses a WebView without it). ALGORITHMIC_DARKENING: WebSettingsCompat.setAlgorithmicDarkeningAllowed and
isAlgorithmicDarkeningAllowed are kept on the provider's WebSettings
(WebView2 has no switch for it; pages keep their own colour schemes). Any
other boundary call throws UnsupportedOperationException, as from a WebView
that lacks the feature.

AndroidX also requires the WebView's Chromium major version to be at least
105 for this feature (it reads the leading number of the WebView package's
version name). The provider's version name is now `156.0.0.0-webview2`: the
minimum WebView2 runtime version the engine enforces ("Minimum runtime
version" above), so the number is a true lower bound of the Chromium that
renders the pages.

## Known gaps (milestone 2)

Honest limits of the provider as gated; none is hidden by a check.

- **Drawing order.** The page is a Win32 child window over the activity's
  window. What the app draws over it is seen through holes in that window
  ("Views over the page"), so a see-through view (a dialog's dim layer, a
  gradient, a shadow) is either all there without the page, or not there.
  Dialogs and popups are over the page, but one that never takes the focus
  only once something else redraws the activity. View transforms
  (`setTranslationX`, scale, rotation), `setAlpha` and clipping by a
  scrolling parent are not applied to the page; the child follows the view's
  position, size and visibility only.
- **`View.draw(canvas)` into a bitmap** (screenshots, shared-element
  transitions) draws the placeholder, not the page.
- **GPU path.** The child is parented to the window HWUI presents into; the
  gate's pixel checks run on the CPU path, and no gate shows a WebView on
  the GPU path (see "Why WebView2 starts late"). With a hardware GPU and ANGLE's
  swap chain the child still sits above it (Win32 child windows over a
  D3D swap chain are composed by DWM), but it is not proven on a GPU.
- **An activity that another one covers** is stopped and its window destroyed; its WebView stays, as
  on Android. The engine tells each page's host window first (`release_web_views` in
  framework_surface.cpp), the bridge takes it out of the window (`park`), and `attach` puts it into the
  new one when the activity is back. Before beta 11 the page's window went with its parent and the
  browser ended: Wikipedia showed a grey page for ever. The fixture's `covered_page` checks it.
- **Dialogs.** A WebView in a dialog is placed by the dialog's offset in its
  activity's window; a dialog outside that window's area clips it.
- **The app's own loads** are counted one by one (`own_navigations` in the
  bridge): two `loadDataWithBaseURL` in a row (AntennaPod's show notes) are both
  the app's, and only what the page starts reaches `shouldOverrideUrlLoading`
  (`own_loads` and `own_link` of the fixture).
- **`loadDataWithBaseURL`**: the data waits under the address as the browser
  writes it (`View2.canonical`: "https://127.0.0.1" is requested as
  "https://127.0.0.1/"; before, such a page came from the network and stayed
  empty), and stays until its page is there, so that a second load of the same
  address gets its data too.
- **`shouldOverrideUrlLoading`** is asked for main-frame navigations only;
  iframe navigations are not offered to the app (Android offers them).
- **Not implemented:** `clearHistory`, `findAllAsync`, printing
  (`createPrintDocumentAdapter`), web messages and `WebMessagePort`,
  `WebViewCompat`/AndroidX features, Safe Browsing APIs, `saveWebArchive`,
  downloads (WebView2's download is cancelled and the app's
  `DownloadListener.onDownloadStart` is called, as on Android; the app has
  no `DownloadManager` to hand it to), file choosers (`onShowFileChooser`),
  full-screen video (`onShowCustomView`), geolocation prompts (denied).
- **Identity.** `navigator.userAgent` and the User-Agent header are
  Android WebView's, but User-Agent Client Hints (`Sec-CH-UA*`,
  `navigator.userAgentData`) still name Microsoft Edge and Windows.
  `Accept-Language` follows the app's locale at environment creation only.
- **Accessibility.** UI Automation reaches the page through WebView2's own
  provider on the child window; Android's accessibility tree does not
  include the page.
- **Input.** A real mouse and keyboard reach Chromium directly with Windows'
  IME; touch is translated to mouse events (no multi-touch, no pinch). The
  gate's click and Hebrew text are posted to the activity's window (WM_
  messages, as the other gates do) and travel through Android's input, the
  view's `InputConnection` and DevTools input to the page; a Windows IME
  composing inside the WebView2 child window (TSF) was not exercised: the
  runners have no Hebrew IME. The IME composition path
  (`setComposingText` -> `Input.imeSetComposition`) is implemented but not
  gated.
- **One profile per app.** WebView2 user data lives in the app's data
  directory (`app_webview`, or `app_webview_<suffix>` after
  `WebView.setDataDirectorySuffix`), as Android's. AndroDos runs one process
  per app, so the profile is never shared.
- **Runtime updates while an app runs** are not tested: WebView2 keeps the
  running version until the app's last environment closes.
- **Provider signatures.** `PackageParser.collectCertificates` for the
  provider APK fails (`IncrementalManager.nativeUnsafeGetFileSignature` has
  no native in the engine): `getPackageInfo(GET_SIGNATURES)` answers no
  signatures, so `WebViewFactory.verifyPackageInfo` compares no signatures
  with no signatures (null and null, both from the host's package manager, which also
  serves the update service's answer). The provider is trusted because it is
  part of the runtime's read-only `/system`, not by its signature. Recorded
  in each run (`signatures=unavailable`).
- **Windows client editions, ARM64 and a hardware GPU** are not proven
  (runners: Windows Server 2022 and 2025 x64, WARP).

## Views over the page

Written 24 December 2026 for two faults the owner saw: Wikipedia's lead picture and search bar were missing, and the show
notes of AntennaPod covered the player. The checks pass on both servers ([51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)); the two apps themselves are for their user to look at.

- **Holes for the app's views** (`Overlays.java`). On a phone the page is a view like others, and the app draws over it:
  Wikipedia's lead picture lies over the page's empty top. The page's window gets a hole (`SetWindowRgn`) where a view that is
  drawn after the `WebView` shows something: a picture, a text, a background. A view that draws by its own code (Compose, an
  app's own class) is drawn small into memory after the frame, at most five times a second, and gives a hole where it left
  something. A see-through thing over most of the page makes no hole: the page would vanish behind a dim layer. At most 60
  rectangles.
- **The page's scrolling is the view's.** The page says where it is (`scroll,...` of the page script, `EVENT_SCROLL`), the
  `WebView` scrolls to it, so `onScrollChanged`, `getScrollY` and `canScrollVertically` are true, and a picture over the page moves
  with it. `scrollTo` of the app moves the page.
- **Thin scroll bars** over the page (`ICoreWebView2EnvironmentOptions8`, fluent overlay) in place of Windows' wide ones,
  which also took width from the page and gave it a horizontal bar. An older Edge runtime keeps the old ones.
- **A page that moved while the browser was starting** (AntennaPod): WebView2 needs a second or more. The view's place at
  the start was kept and what followed was lost, so the page appeared where the view had been, over the player.
  The request that waits now takes every later place, and a page closed meanwhile is not made at all.

Check: the start of `WebViewActivity` (it slides while the browser starts) and `transparentPage` (`over_*`, `app_scroll`,
`page_scroll`) with `scripts/webview-windows-tests.py`.

## A page with a transparent background

The page is a child window of WebView2 and cannot be blended with the app's picture below it: Windows left old pixels
there (AntennaPod's notes). `View2.updateBackground` mixes a background colour that is not opaque with what is behind the
view's middle (the backgrounds of the view's parents and of the window) and gives the result to the page and to its host window,
which paints it before the first frame. **Limit:** only a colour comes through, not a picture or a view behind the page.
Check: `transparent_composed` in `scripts/webview-windows-tests.py`.
