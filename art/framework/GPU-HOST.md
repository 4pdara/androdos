# A5: the GPU path (ANGLE on Direct3D 11), CPU stays the default

Status: milestone 2 qualified for the fixture. Run
[47999920685](https://github.com/4pdara/androdos/actions/runs/47999920685) at
2294e8f passed on Windows 2022 and 2025 with all nine probes
(`docs/validation/windows-gpu-hwui-pipeline-2026-12-08.json`): with
`ANDRODOS_GPU=warp` the fixture's window is drawn by HWUI's own GL pipeline
(original `ThreadedRenderer`, RenderThread, `SkiaOpenGLPipeline`,
`EglManager`) over ANGLE D3D11 WARP; every committed frame comes from the
RenderThread (`software=0`), the whole window gate passes (first frame,
click, Hebrew text, keys, resize with a new EGL surface, hover/wheel, close,
UI verified), the saved state survives the GPU process's end, and the first
frame matches the CPU run's under the region gate below. Default runs print
no GPU line. Milestone 1 (below) stays as it was.

Status: milestone 1 partly qualified. Run
[47841096888](https://github.com/4pdara/androdos/actions/runs/47841096888) at
b1f6fb2 passed on Windows 2022 and 2025 with every probe input
(`docs/validation/windows-gpu-angle-2026-12-07.json`):

- ANGLE built from the pinned Chromium source (run 47813481821, cached since).
- Inside the AppContainer, EGL on ANGLE's D3D11 backend on WARP
  (`GL_RENDERER` `ANGLE (Microsoft, Microsoft Basic Render Driver
  (0x0000008C) Direct3D11 vs_5_0 ps_5_0, D3D11-10.0.20348.5756)` on 2022,
  `...D3D11-10.0.26100.33648` on 2025; DXGI adapter vendor 0x1414 device
  0x008c), and original Skia Ganesh GL drawing into an EGL pbuffer: 64353 of
  65536 pixels identical to Skia's CPU raster, 64428 within two levels, 913
  (anti-aliased edges) more than eight apart, every interior exact.
- The whole A2 window gate with the GPU switch on: every frame of the
  fixture's window presented through an EGLSurface over its HWND (ANGLE's
  D3D11 swap chain, presenter thread); first frame, click, Hebrew text, keys,
  resize, hover/wheel and close pass, and every readback equals the layer's
  frame pixel for pixel (the 1016x737 part on the desktop as composed, all of
  it as drawn into the swap chain). The first frame is identical to the CPU
  run's.
- Every existing gate (default CPU path) stays green, including RenderNode
  recording, the product run and the real-APK app probes; the default runs
  print no GPU line.

Milestone 1 left the frames drawn on the CPU by `ViewRootImpl.drawSoftware`;
milestone 2 (below) draws them with HWUI's own GL pipeline. The CPU path
stays the default.

## The switch

`ANDRODOS_GPU` in the controller's environment. The engine forwards only the
exact values `1` (the default D3D11 adapter, WARP if it cannot start) and
`warp` (D3D11 WARP, the software rasterizer every Windows has; hosted CI
runners have no GPU), and only to a worker that has the resource JNI
(`engine/src/sandbox.cpp`, `environment`). Any other value is dropped; the
worker then stays on the CPU path. The engine stages `libEGL.dll` and
`libGLESv2.dll` beside `AndroDosFrameworkResources.dll` when the runtime bundle
has them (`stage_art_runtime`, read-only for the AppContainer SID, like every
other runtime file).

## ANGLE

- Source: Chromium's ANGLE, branch `chromium/8127` (Chrome M158 stable) at
  `97d92c69a27325911546aa5be1a307fed90d1674`, built with Chromium's own build:
  depot_tools `d18cd705fdb3541d6ff3dd5202c1e0b30f7383fc`, `gclient sync` of the
  pinned DEPS (Chromium clang, GN, ninja, libc++), on a hosted `windows-2022`
  runner. Lock: `art/framework/angle-inputs.lock.json`; builder:
  `scripts/angle-windows-build.py`; workflow: `.github/workflows/angle-windows.yml`
  (cached by the hash of the lock and the builder; `art-dex-windows.yml` calls
  it when `canvas_probe` is set).
- Configuration (GN args in the lock): release, static CRT and libc++,
  `angle_enable_d3d11=true`, every other backend off (GL, Vulkan, null,
  WebGPU, SwiftShader), no tests. Outputs: `libEGL.dll`, `libGLESv2.dll` and
  their import libraries, the EGL/GLES/KHR headers and `LICENSE`, each hashed
  in the build report; the Windows tests check the DLLs against it and the
  report against the lock before staging them.
- Build-configuration replacements (recorded in the report, no ANGLE source
  change): the pinned Chromium `//build` requires Windows SDK 10.0.28000.0,
  which hosted runners do not install; the builder substitutes the newest
  installed SDK (10.0.22621 or newer; 10.0.26100.0 on windows-2022) in
  `build/vs_toolchain.py` and `build/toolchain/win/setup_toolchain.py`, and
  replaces `NTDDI_VERSION=NTDDI_WIN11_BR` in `build/config/win/BUILD.gn`
  (a name that SDK does not define, so `NTDDI_VERSION` tested as 0 and
  `FILE_INFO_BY_HANDLE_CLASS` vanished) with the newest `NTDDI_WIN*` the SDK
  defines (`NTDDI_WIN11_GE`). It would make the `dbghelp.dll` copy optional if
  the SDK's debugging tools were absent (they are present). The `gclient sync`
  is serial: parallel GCS downloads lost depot_tools' gsutil lock race. Text files are checked out
  with LF (ANGLE's `.gitattributes` is `text=auto`) so the pinned license hash
  holds.
- Built in run 47813481821 (Chromium clang `llvmorg-24-init-14453-ge063be79-1`,
  Visual Studio 17.14.45, image win22 20261129.381.1): `libEGL.dll`
  `b364e9799bb3cc4ca977604f60bffa6e6736de294f554262fb8798b6f35f1145`,
  `libGLESv2.dll`
  `a7478ca97112504ca6a0e4a314a8848834d8bb693554e1973de3b47033d8525b`. Its
  ctypes check (outside the AppContainer) cleared and read back a pbuffer on
  `GL_RENDERER` = `ANGLE (Microsoft, Microsoft Basic Render Driver
  (0x0000008C) Direct3D11 vs_5_0 ps_5_0, D3D11-10.0.20348.5756)`, `EGL_VERSION`
  `1.5 (ANGLE 2.1.1 git hash: 97d92c69a273)`, OpenGL ES 3.0. Later runs restore
  the same bytes from the cache.
- License: BSD-3-Clause (`LICENSE`, sha256
  `bf4da21bd20bcfb5b60b7ecc67fa864a79be049e21d6178076887f178dd6c71a`), shipped
  next to the DLLs in the artifact.
- ANGLE loads `d3d11.dll`, `dxgi.dll` and `d3dcompiler_47.dll` from System32.
  The worker loads ANGLE with `LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
  LOAD_LIBRARY_SEARCH_SYSTEM32` from its own staged copy only. The
  AppContainer needs no capability for Direct3D 11 (WARP or hardware); the
  worker has no process mitigation policy that blocks these images, and its
  job object allows one process (D3D11 and WARP run in-process).

## Skia Ganesh GL

`scripts/framework-skia-gpu-windows-build.py` compiles Skia's own Android GPU
unit list (`Android.bp`, `libskia` target `android`: Ganesh, its GL backend,
GPU text, the SkSL code generators) from the same pinned Skia snapshot, without
the Android platform units (AHardwareBuffer, Android codecs and ports, the
Vulkan backend, the EGL interface factory) and with Skia's own
`GrGLMakeNativeInterface_none.cpp`: the GL interface is assembled at run time
from ANGLE's `eglGetProcAddress` (`GrGLMakeAssembledInterface`). The 271 units
are compiled with `SK_GANESH` and `SK_GL` into a separate archive; the
qualified CPU archive is not rebuilt or changed. In the public Skia headers
these defines change no class layout (only `SkTypes.h` and the static
`SkAndroidFrameworkUtils` helpers test them), and every GPU-only unit, including
`src/text/gpu`, is outside the CPU archive, so both link into one module.
The resource JNI builder (`--skia-gpu`) links the archive and compiles the two
GPU units with `SK_GANESH`/`SK_GL`:

- `art/framework/windows/gpu_check.cpp`: with `ANDRODOS_GPU`, inside the
  AppContainer, an EGL display on D3D11 (WARP in CI), a 256x256 pbuffer and an
  ES 3 context; Skia Ganesh wraps the pbuffer's default framebuffer (FBO 0, as
  HWUI's `SkiaOpenGLPipeline` wraps a window surface) and draws a picture with
  opaque and translucent fills, a linear gradient, an anti-aliased circle and
  rotated rounded rectangle and a stroked path. The same picture is drawn by
  Skia's CPU raster. Required: opaque interiors and the clear identical,
  translucent blends within one level, a raw `glReadPixels` of the EGL surface
  equal to the expected colour, at least 97% of all pixels within two levels
  and at most 2% more than eight levels apart (anti-aliased edges: the GPU's
  analytic coverage and the CPU's scan conversion differ there by design).
  It prints the identity it ran on (`ANDRODOS_GPU_EGL`, `ANDRODOS_GPU_RENDERER`
  = `GL_RENDERER`, `ANDRODOS_GPU_ADAPTER` = the DXGI adapter behind the EGL
  device) and the comparison counts.
- `art/framework/windows/gpu_present.cpp`: the window presenter below.

## The window path: an EGLSurface per window

The compositor (`art/windows/java/framework_surface.cpp`) creates every
window on its window thread. With `ANDRODOS_GPU`, the worker hands the
compositor the resource module's presenter (`framework_gpu.h`,
`install_gpu_bridge` in `framework_probe.cpp`), and each new HWND gets an
`EGLSurface` over it (`eglCreateWindowSurface`, ANGLE's DXGI swap chain on that
HWND). Threads and handoff:

- One presenter thread owns EGL (display, one ES 3 context, every window
  surface) and Skia's `GrDirectContext`, as HWUI's RenderThread owns its
  `EglManager` and context. The window thread owns the HWNDs and their
  messages.
- The window thread never waits for the presenter except when a window is
  destroyed: surface creation and presents are queued (frames are copied when
  queued). `WM_DESTROY` queues the surface's destruction and waits until the
  presenter has released it, before the HWND goes; while it waits it handles
  messages sent to the window thread (`MsgWaitForMultipleObjects` with
  `QS_SENDMESSAGE`), so a DXGI message sent to the window cannot deadlock the
  two threads. The presenter never sends a message to a window.
- `WM_PAINT` presents the window's current frame (children such as dialogs
  composited as in the GDI path) through the presenter: Skia draws it 1:1 into
  the window surface's default framebuffer and `eglSwapBuffers` presents it.
  GDI paints nothing in a GPU window, and its print path (`WM_PRINTCLIENT`)
  paints nothing either, so the readback (`HostCompositor.readWindow`, now
  `PrintWindow` with `PW_RENDERFULLCONTENT` for GPU windows) can only match if
  the desktop composed the swap chain's pixels.
- Before each present the presenter compares the window's client rectangle
  (`GetClientRect`, which sends no message) with its surface and makes a new
  surface if they differ: ANGLE's swap chain otherwise keeps the size the
  window had when the surface was made (1028x749 on the hosted desktop before
  the window takes the display size) and stretches until a swap notices.
- `readWindow` for a GPU window reads only after the presenter has swapped
  every present queued for the window (the last of them is of the window's
  current frame) and the desktop had about 50 ms to compose it, and keeps the
  reading only if the window's frame did not change meanwhile. Printing with
  `PW_RENDERFULLCONTENT` can itself cause a paint, which presents the same
  frame again; a changed frame (the cursor blinks) discards the reading. The
  required result is unchanged: every pixel equal to the layer's frame. The
  desktop composes only the part of the client area that is on the screen
  (windows-2025's hosted desktop is smaller than the 1280x800 window: 1016x737
  of it is visible); that part is compared from the desktop's composition, the
  rest from what the GPU drew into the swap chain's back buffer for that
  present (read with `glReadPixels` before the swap). Each reading is logged
  as `all/total desktop=equal/visible swapchain=equal/total`, and the gate
  requires all three complete and a non-empty visible part.
- The presenter ends after the window thread (`AndroDosShutdownFrameworkWindows`).
- If EGL cannot start, the window keeps the GDI presentation
  (`ANDRODOS_GPU_WINDOW=cpu-fallback`).

This is GPU presentation (what SurfaceFlinger's Skia/GL RenderEngine does with
a layer's buffer). The app's frame itself is still drawn on the CPU by
`ViewRootImpl.drawSoftware`.

## Windows CI checks (`scripts/framework-windows-tests.py --angle`)

1. The default component and window runs must show no GPU line at all (the
   CPU path is untouched).
2. `gpu-check`: the component run with `ANDRODOS_GPU=warp` must print
   `ANDRODOS_FRAMEWORK_GPU=ANGLE-EGL-D3D11-pbuffer-Skia-Ganesh-GL-pixels-match-CPU`,
   on `d3d11-warp` with the adapter `Microsoft Basic Render Driver`, inside the
   AppContainer.
3. `gpu-window-host`: the whole A2 window gate with `ANDRODOS_GPU=warp`: first
   frame, click, Hebrew text, keys, resize, hover/wheel and close, the
   presenter on WARP, an EGL window surface created and presented, every
   `readWindow` equal to the layer's frame pixel for pixel through the
   desktop's composition of the swap chain, and the first frame identical to
   the CPU run's.

## Milestone 2: HWUI's own GL pipeline (ThreadedRenderer)

With `ANDRODOS_GPU` and the window presenter installed, the activity host
enables the original `ThreadedRenderer`: every window of the app is drawn by
HWUI's RenderThread through `SkiaOpenGLPipeline` over ANGLE (D3D11), not by
`ViewRootImpl.drawSoftware`. Without it, or when its EGL check fails, nothing
changes: windows are drawn in software (`ANDRODOS_GPU_HWUI=cpu-fallback`).

### HWUI GPU build profile (`framework-hwui-windows-build.py --gpu`)

The CPU host profile (81 units) plus the device GL units of libhwui's
`android` sources: `renderthread/EglManager.cpp`,
`pipeline/skia/SkiaGpuPipeline.cpp`, `pipeline/skia/SkiaOpenGLPipeline.cpp`,
`pipeline/skia/SkiaProfileRenderer.cpp`, `utils/GLUtils.cpp` (86 units),
compiled with `SK_GANESH`/`SK_GL` against the device pipeline headers
(`platform/android/pipeline/skia`, staged ahead of the host stubs; the host
thread base without Looper stays). `art/framework/windows-hwui-gpu.patch`:

- `CanvasContext.cpp`: no Vulkan pipeline on Windows (GL only).
- `CacheManager.h` / host `CacheManager.cpp`: the GrContext members and the
  device code for them (cache limits, `configureContext` without the
  persistent shader cache, trims).
- host `RenderThread.cpp`: the GL parts of the device RenderThread
  (`requireGlContext` with the GL interface from `eglGetProcAddress`, as
  Skia's EGL interface does; `setGrContext`; frame callbacks) with the
  device's `DummyVsyncSource` (the isolated-process vsync, 16 ms) instead of
  AChoreographer.
- `EglManager.cpp`: no GPU-stats telemetry attribute and no sync file
  descriptors on Windows; one cast for `ANativeWindow_setBuffersDataSpace`.
- `SkiaGpuPipeline.cpp`: no AHardwareBuffer target; `SkiaOpenGLPipeline.cpp`:
  no SurfaceTexture (TextureView) layers yet, and the GL_RGBA8 framebuffer
  wrapped as RGBA_8888 (kN32 is BGRA in the Windows Skia build).

The media NDK image headers the JNI includes are pinned in
`hwui-inputs.lock.json` (frameworks/av at android-16.0.0_r1).

### JNI

The original `android_graphics_HardwareRenderer.cpp` (73 natives) and
`android_graphics_HardwareRendererObserver.cpp` (2), registered through
`MAKE_JNI_NATIVE_METHOD` (`windows-hardware-renderer-jni.patch`: the table, and
`ANativeWindow_fromSurface` linked in instead of a shared-library lookup) and
checked by the Canvas JNI audit against the pinned classes (785 natives with
them). They are registered only by `AndroDosHwuiGpuInstall`, under
`ANDRODOS_GPU`; default runs keep the host's renderer stubs.

### Windows platform (`art/framework/windows/hwui_*.cpp`)

- `hwui_window.cpp`: `ANativeWindow_fromSurface` gives an `ANativeWindow`
  over the compositor's buffer queue behind the `Surface`
  (`framework_surface.cpp`, through `AndroDosNativeWindowBridge`): its size,
  frame numbers and producer settings.
- `hwui_egl.cpp`: the EGL/GLES entry points HWUI calls, over ANGLE, the part
  of Android's libEGL that hands the driver the app's windows. Its own D3D11
  display (WARP for `warp`); a window surface is an ANGLE pbuffer of the
  window's buffer size; its swap reads the frame back and queues it to the
  window's queue as the BLASTBufferQueue producer would, so the compositor's
  sync and pending-transaction rules (first frame, `finishDrawing`, frame
  commit callbacks) are the ones software frames follow, and the presenter
  shows it through the window's swap chain. An ES 2 context request gets ES 3.
  The display turns on ANGLE's `useSystemMemoryForConstantBuffers` workaround
  (`EGL_FEATURE_OVERRIDES_ENABLED_ANGLE`): ANGLE's D3D11 `Buffer11` otherwise
  frees an idle system-memory copy of a buffer and rebuilds it from storage
  the CPU cannot map, and its index paths then copied from address 0 (Skia's
  indexed glyph draws faulted on the second frame). After the swap's raw GL
  readback the active GrDirectContext's render-target and pixel-store state
  is reset, as HWUI does after WebView functors.
- Process end: HWUI's RenderThread and CommonPool workers never end (the
  device RenderThread's destructor aborts; Android kills app processes). After
  DestroyJavaVM the RenderThread releases its GL as for TRIM_MEMORY_COMPLETE
  (`AndroDosHwuiGpuShutdown`), and the probe reports `renderer_threads=1`
  (framework probe ABI 3): the engine ends the child right after its report,
  as for run-app with threads left. Default runs report 0 and are required to.

### Windows CI (`framework-windows-tests.py`, GPU window gate)

Besides milestone 1's checks, the `ANDRODOS_GPU=warp` window gate requires
`ANDRODOS_GPU_HWUI=installed`, the HWUI EGL display on WARP, the decor view
hardware-accelerated through `ViewRootImpl`'s renderer, every swap on the
RenderThread, every committed window frame from HWUI (`software=0`),
`renderer_threads=1`, a GPU persistence run (state saved, the process ended,
state restored), and the first frame compared with the CPU run's (full
frames, 32-bit). The app reports, from its own view tree at the first frame,
the regions Android itself draws differently under the hardware renderer
(`ANDRODOS_GPU_HWUI_REGION`): each raised view's shadow (bounds plus the
outset from its Z and the theme's light: ambient Z/2, spot
lightRadius·Z/(lightZ−Z) and the light offset), each EditText, each vertical
scrollbar track, clipped to the window. Required: (a) every pixel more than
12 px from an edge of the CPU frame identical; (b) outside the regions none
more than 8 levels apart and at least 99.9% identical; (c) none more than 8
apart in EditTexts; (d) larger differences only in shadow and scrollbar
regions, every region inside the window, shadow plus scrollbar at most 10% of
it; (e) regions reported. Measured on both hosts (identical): 1,024,000
pixels, 15,668 differing, none away from edges; outside the regions 893,200
pixels, 99 differing, none over 8 (99.989% identical); EditText 1,778
differing, none over 8; button shadow (0,14)-(1280,72) 5,347 over 8 (the
software Canvas draws no elevation shadows); scrollbar track 109 over 8, its
state 1 (shown, fade not started) on both hosts, so drawing, not fade
timing; shadow plus scrollbar 77,208 pixels (7.5%).

## What remains

- WebView: `GLFunctorDrawable`/`WebViewFunctorManager` (the host functor
  manager is a stub), and TextureView/SurfaceTexture layers
  (`DeferredLayerUpdater`, AHardwareBuffer import): both want texture
  sharing between ANGLE contexts, i.e. D3D11 shared textures
  (`EGL_ANGLE_d3d_texture_client_buffer`).
- Zero-copy presentation: frames go GPU → CPU (readback) → GPU (presenter);
  rendering into a D3D11 texture the presenter samples removes both copies.
- Partial updates (buffer age, swap with damage regions), the persistent
  shader cache, HardwareBitmapUploader, a hardware GPU run on a real adapter.
- Real third-party APKs under `ANDRODOS_GPU` (the app probes run on the CPU
  path), dialogs and popups drawn by HWUI in an app, and GPU resource trims
  while running.
