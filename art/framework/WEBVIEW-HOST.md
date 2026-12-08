# WebView on Windows (A7): architecture decision, milestone 0

Goal: `android.webkit.WebView` works for ordinary apps (bank sign-in pages,
help pages, hybrid apps) inside the app's AppContainer, with Android's
behaviour: `WebViewClient`/`WebChromeClient` callbacks,
`addJavascriptInterface`, `evaluateJavascript`, `CookieManager`,
`WebSettings`, `file:///android_asset`, `content://` through
`shouldInterceptRequest`, several WebViews per app, and web data kept per app.

Status: milestone 0 (this document and a spike). The decision between the
options below belongs to the owner where it departs from the rule
"everything in original Android code"; this document recommends and gives the
evidence. Nothing here changes the engine.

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
  | `onReceivedError`, `onReceivedHttpError`, `onReceivedSslError`, `onReceivedHttpAuthRequest`, `onReceivedClientCertRequest` | `WebErrorStatus`, `WebResourceResponseReceived`, `ServerCertificateErrorDetected`, `BasicAuthenticationRequested`, `ClientCertificateRequested` | |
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
  Compensating control proposed for milestone 2 (not yet built): the engine
  listens to the job's new-process notifications and terminates any process
  whose image is not `msedgewebview2.exe` from the runtime folder (signed by
  Microsoft), and keeps the limit small (e.g. 16).
- No new capability is added to the app AppContainer profile. The runtime
  folder's ACL is Windows' own.
- WebView2 writes crash reports under the app's data folder
  (`EBWebView\Crashpad`); they stay in the app's data.

## Milestone 1

Shared by (b) and (a') (all original framework code, host services only):

1. `HostPackageManager` reports `FEATURE_WEBVIEW` and knows one provider
   package (`com.androdos.webview` for (b); the built WebView APK for (a'))
   with the meta-data `com.android.webview.WebViewLibrary`.
2. A host `webviewupdate` service (`IWebViewUpdateService.Default`;
   `waitForAndGetProvider` returns `LIBLOAD_SUCCESS` and that package),
   registered in `HostServiceManager`; `addPackageDependency` accepted.
3. `createApplicationContext(providerInfo, CONTEXT_INCLUDE_CODE |
   CONTEXT_IGNORE_SECURITY)` working for a second package: its dex on the
   app's class loader, its resources added as a shared library
   (`addAssetPathAsSharedLibrary` / `registerResourcePaths`).
4. `WebViewLibraryLoader`'s natives (`nativeLoadWithRelroFile`,
   `nativeReserveAddressSpace`) through `MAKE_JNI_*`, loading the provider's
   library (an ELF for (a'), our JNI bridge for (b)).
5. Acceptance: a fixture app creates `new WebView(context)`; the original
   `WebViewFactory.getProvider()` runs steps 1-5 and calls the provider's
   `create(WebViewDelegate)`; the gate requires the call log (no reflection
   shortcut, no framework patch).

Then, for (b) only (milestone 2): the provider's `WebViewProvider` over one
WebView2 environment per app (user data folder under the app's data
directory, `setDataDirectorySuffix` honoured), a windowed controller parented
to the activity's window at the WebView's position (the engine's window
thread), `loadUrl`/`loadData`, `evaluateJavascript`, `WebViewClient`
navigation callbacks, `shouldInterceptRequest` for `file:///android_asset`
and `content://`, `CookieManager`, the Android user agent ("; wv") and
`X-Requested-With` header, the job change with the image check, and a
fixture page drawn and clicked in the window gate on both hosts. Known gaps
to measure then: views drawn over the WebView, transforms/alpha, `View.draw`
into a bitmap, IME and accessibility through the child window.

Not started here: the decision above is the owner's, and milestone 1 is
worth doing only once the provider shape is chosen.
