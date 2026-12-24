# A5: the GPU path (ANGLE on Direct3D 11), selected automatically, CPU as fallback

Status (A6, merged at 9909d00): GPU frame time. The same frame stages are
measured for GPU and CPU drawing; HWUI's frames reach the window as shared
Direct3D 11 textures (no GPU-to-CPU readback on the way to the screen, no
GPU wait in the presenter); ANGLE's program cache is kept in the app's own
cache directory. Full gate 48427896784 and compiler gate 48431614329 green
on windows-2022 and windows-2025; see "A6: GPU frame time" below and
`docs/validation/windows-gpu-frame-stages-2026-12-10.json`.

Status: milestone 3 qualified on the hosted runners (no hardware GPU). Run
[48026068741](https://github.com/4pdara/androdos/actions/runs/48026068741)
at 2097305 passed on Windows 2022 and 2025 with all nine probes, and the
compiler gate run
[48032895460](https://github.com/4pdara/androdos/actions/runs/48032895460)
on both hosts (`docs/validation/windows-gpu-auto-select-2026-12-08.json`):
every app process selects its renderer itself
(`ANDRODOS_GPU_SELECT=hardware|warp|cpu reason=... adapter=...`); on the
GPU-less runners every default run selects CPU drawing for want of a
hardware adapter and draws every frame in software; a forced self-check
failure and a lost device both leave the fixture fully passing on the CPU;
Markor, KeePassDroid and MetroVault (Compose) pass every check of theirs
with every frame drawn by HWUI over ANGLE WARP. A hardware adapter has not
yet run this path: that needs the owner's PC (`owner-gpu-auto.ps1`).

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

Since milestone 3 the renderer is chosen automatically (see "Milestone 3"
below); `ANDRODOS_GPU` in the controller's environment overrides it. The
engine forwards only the exact values `auto`, `0` (CPU drawing), `1` (the
default D3D11 adapter, WARP if it cannot start) and `warp` (D3D11 WARP, the
software rasterizer every Windows has; hosted CI runners have no GPU), and
only to a worker that has the resource JNI (`engine/src/sandbox.cpp`,
`environment`). Unset, or any other value (dropped), means automatic
selection. `1` and `warp` are the tests' switches: if they cannot be met the
run fails. The test-only `ANDRODOS_GPU_TEST` (`self-check-fail`,
`device-lost`, exact values only) can only take the GPU away. The engine stages `libEGL.dll` and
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
- Build-configuration replacements (recorded in the report): the pinned Chromium `//build` requires Windows SDK 10.0.28000.0,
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
- Changes in ANGLE's own source (24 December 2026, `source_patches` in the lock,
  each marked AndroDos and recorded in the report): several contexts of one
  display that are current on several threads. ANGLE's Direct3D 11 renderer has
  one state manager for a display and expects one thread; a context's state was
  applied again only at `eglMakeCurrent`. Flutter draws with one context while
  its loader uses another, so a draw could use the other context's framebuffer,
  program and vertex array, also after they were deleted (report of 24 December:
  `glDrawArrays`, `Framebuffer11::markAttachmentsDirty` of a deleted
  framebuffer). Now all contexts of a display take that display's lock
  (`Display::createContext`, as its texture share group already did), and
  `Context11::syncState` applies the whole state again when another context used
  the renderer last. HWUI and the app have a display each, so neither waits for
  the other. `scripts/angle-windows-smoke.py` checks it with two contexts that
  share objects and one that does not, on a thread each: drawing in turns, after
  another context deleted its framebuffer, and all at once.
- First built in run 47813481821 (Chromium clang `llvmorg-24-init-14453-ge063be79-1`,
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

### Processor pool (the intermittent GPU crash, 9 December 2026, merged at 21716fa)

Skia allocates every `GrProcessor` (fragment and transfer processors) from
one `GrMemoryPool` for the whole process (`src/gpu/ganesh/GrProcessor.cpp`).
Skia's Android configuration (`SkUserConfigManual.h`, reached through
`win/include/config/SkUserConfig.h`) defines `SK_BUILD_FOR_ANDROID_FRAMEWORK`,
and under it the pool takes no lock: "in the Android framework there is only
one GrContext". An AndroDos app process on the GPU path has two drawing at the
same time: HWUI's RenderThread and the window presenter (each with its own
ANGLE display and `GrDirectContext`). Their processors came from the unlocked
pool at once, which corrupted it: heap corruption `0xC0000374` in
`GrProcessor::operator delete` from `GrPipeline::~GrPipeline` during HWUI's
flush, a processor destroyed twice (`ud2` in the abstract
`GrFragmentProcessor` deleting destructor), and calls through corrupted
vtables in `GrGLSLProgramBuilder::emitAndInstallXferProc` (a jump to
`0x100000000`). `art/framework/windows-skia-gpu.patch` keeps the lock on
Windows (what every Skia client but the Android framework has); the Skia GPU
builder applies it to a private copy of `GrProcessor.cpp`.

CI: `ANDRODOS_GPU_TEST=concurrent-contexts` (gpu_check.cpp) runs after the
self-check in the framework component run: four threads allocate, fill, check
and free processor blocks through `GrProcessor::operator new/delete`
(960000 blocks, none may change under its thread), then three
`GrDirectContext`s on three threads, each on an ANGLE display of its own
(`EGL_PLATFORM_ANGLE_DISPLAY_KEY_ANGLE`), draw 40 frames of clipped gradients
at once and then the self-check's picture, compared with the CPU raster under
the self-check's rules. The fixture's GPU window gate runs four more times and
Markor's GPU pass reaches five runs (the `gpu_stress` input raises both to N
per app); no run may fault. A fault is named with the build's
`native-symbols.json` (`scripts/crash-symbolize.py`). Windows Error Reporting
cannot keep a minidump of an app process: its job object ends it on an
unhandled exception (`JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION`) before WER
runs; the engine's own fault record (registers, unwound frames, stack
candidates) is what CI keeps.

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
- The window thread waits for the presenter only when a window is destroyed
  and, 100 ms at most, for the first present after a change of size
  (WINDOW-HOST.md, "A window's new size"): surface creation and presents are queued (frames are copied when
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
  It looks again before the swap, and a canvas of another size than the client
  area is fitted into it with one factor, black beside it.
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
  requires all three complete and a non-empty visible part. The readback is
  asked for once the window has painted: before its first paint there is no
  presenter record to ask (gate 51357888714, windows-2025: the Back button was
  made first, and the comparison waited 17 seconds for pixels nobody read).
- The presenter ends after the window thread (`AndroDosShutdownFrameworkWindows`).
- If EGL cannot start, the window keeps the GDI presentation
  (`ANDRODOS_GPU_WINDOW=cpu-fallback`).

This is GPU presentation (what SurfaceFlinger's Skia/GL RenderEngine does with
a layer's buffer). The app's frame itself is still drawn on the CPU by
`ViewRootImpl.drawSoftware`.

## Windows CI checks (`scripts/framework-windows-tests.py --angle`)

1. Milestones 1-2: the default component and window runs had to show no GPU
   line at all. Replaced in milestone 3 by the positive CPU-fallback check
   (see "CI checks changed in milestone 3").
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
  the GL_RGBA8 framebuffer wrapped as RGBA_8888 (kN32 is BGRA in the Windows
  Skia build).
- `DrawFrameTask.cpp`, `RenderProxy.cpp`, `SkiaRecordingCanvas.cpp`,
  `LayerDrawable.cpp`: texture layers as on a device ("TextureView and
  SurfaceTexture" below); no tone mapping, their images are sRGB.

The media NDK image headers the JNI includes are pinned in
`hwui-inputs.lock.json` (frameworks/av at android-16.0.0_r1).

### JNI

The original `android_graphics_HardwareRenderer.cpp` (73 natives) and
`android_graphics_HardwareRendererObserver.cpp` (2), registered through
`MAKE_JNI_NATIVE_METHOD` (`windows-hardware-renderer-jni.patch`: the table, and
`ANativeWindow_fromSurface` linked in instead of a shared-library lookup) and
checked by the Canvas JNI audit against the pinned classes (785 natives with
them). HardwareRenderer's are registered only by `AndroDosHwuiGpuInstall`, under
`ANDRODOS_GPU`; default runs keep the host's renderer stubs. The observer's two
are registered for every process (`canvas_check.cpp`): a frame metrics listener
makes its observer in a window that draws in software too, and Chromium asks for
one before its first screen.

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

## Milestone 3: automatic selection, CPU fallback, real apps on the GPU path

### Automatic selection (`art/framework/windows/gpu_select.*`, `gpu_check.cpp`)

The app process decides its renderer once, inside the AppContainer, when the
resource module registers (`AndroDosRegisterFrameworkResources` ->
`AndroDosCheckGpu`). With `ANDRODOS_GPU` unset (or `auto`):

1. DXGI adapters are enumerated (`CreateDXGIFactory1`, `EnumAdapters1`, from
   System32; no AppContainer capability is needed). The first eligible
   adapter in DXGI order is the candidate (adapter 0 drives the primary
   display, so a laptop's integrated GPU, for example Intel Iris Xe, is taken
   before a discrete GPU without outputs, and windows are presented without a
   cross-adapter copy). Eligible: not `DXGI_ADAPTER_FLAG_SOFTWARE` (so neither
   WARP nor the Basic Render Driver, which `D3D_DRIVER_TYPE_HARDWARE` falls
   back to on a PC without a GPU driver), not remote, not on the deny list
   (vendor 0x1414: Microsoft's software and virtual adapters, Basic Render,
   Basic Display, RemoteFX, Hyper-V), and `D3D11CreateDevice` on it gives
   feature level 11_0 or higher.
2. The GPU self-check (the milestone 1 Skia Ganesh picture against Skia's CPU
   raster, plus a raw `glReadPixels`) runs on exactly that adapter: ANGLE's
   display is opened by the adapter's LUID
   (`EGL_PLATFORM_ANGLE_D3D_LUID_HIGH/LOW_ANGLE`).
3. Only if it passes, the presenter and HWUI's EGL open their displays on the
   same LUID and the process draws with HWUI's GL pipeline. Any failure
   selects CPU drawing: no adapter, no Direct3D 11, ANGLE not loadable, EGL
   initialisation, config, context or Skia failure, or a pixel mismatch.

One line says what was chosen and why, in every app process with the
resource JNI:

    ANDRODOS_GPU_SELECT=hardware reason=self-check-passed adapter=<name>|vendor=..|device=..|feature_level=..
    ANDRODOS_GPU_SELECT=cpu reason=no-hardware-adapter skipped=[Microsoft Basic Render Driver|vendor=0x1414|device=0x008c:software] adapter=none
    ANDRODOS_GPU_SELECT=cpu reason=self-check-mismatch test=self-check-fail adapter=... (test candidate)
    ANDRODOS_GPU_SELECT=warp reason=forced adapter=Microsoft Basic Render Driver|...   (ANDRODOS_GPU=warp)
    ANDRODOS_GPU_SELECT=cpu reason=forced-cpu adapter=none                             (ANDRODOS_GPU=0)

The worker installs the presenter and HWUI only when the module reports a GPU
selection (`AndroDosGpuSelected`, replacing milestone 2's environment check).
A resource module built without the GPU profile prints
`ANDRODOS_GPU_SELECT=cpu reason=no-gpu-build`.

Automatic selection never picks WARP (measurements below): WARP is the CPU
running Direct3D's rasterizer, plus a GPU-to-CPU readback and a second copy
into the presenter's swap chain per frame.

### Device loss

Every context the GPU path makes is robust when ANGLE offers
`EGL_EXT_create_context_robustness` (reset notification
`LOSE_CONTEXT_ON_RESET`): HWUI's (our `eglCreateContext` adds it), the
presenter's. A loss is found by `glGetGraphicsResetStatusEXT` or the D3D11
device's `GetDeviceRemovedReason`, by whichever of HWUI's swap and the
presenter's present meets it first, and reported once:

    ANDRODOS_GPU_LOST source=hwui signal=reset-status action=cpu-drawing adapter=...

Then:
- HWUI's EGL (`hwui_egl.cpp`) answers that swap with `EGL_BAD_SURFACE`, which
  HWUI's `EglManager` treats as "halt rendering on this surface" (any other
  error aborts the process); later `eglMakeCurrent` calls succeed without
  drawing and new window surfaces fail, so HWUI never aborts.
- The activity host is called on the RenderThread
  (`HostActivityLauncher.gpuLost`, which only flips switches and posts): new
  windows get no hardware renderer (`ThreadedRenderer.sRendererEnabled`), and
  on the main thread every `ViewRootImpl`'s renderer is switched off (neither
  enabled nor requested, `AttachInfo.mHardwareAccelerated` false) and the
  window is redrawn in full, so `ViewRootImpl.draw` takes `drawSoftware`. If
  that fails the app is closed as by its window's close button
  (`ANDRODOS_APP_END=gpu-lost-without-software-fallback`).
- The presenter releases every window surface (a flip-model swap chain would
  keep covering the window), invalidates the windows, and from then on the
  compositor paints all windows with GDI (`AndroDosGpuPresenterLost`).

The app continues on the CPU; `ANDRODOS_FRAME_STATS` shows HWUI frames before
the loss and software frames after it, `presenter=lost-gdi`.

### Frame statistics

Every activity host prints, when its windows are gone,

    ANDRODOS_FRAME_STATS software=N hwui=M renderer=software|hwui presenter=gdi|egl|lost-gdi software_ms=avg=..,p50=..,p95=..,max=..,n=.. hwui_ms=...

Software render time is `Surface.lockCanvas` to `unlockCanvasAndPost` (the UI
thread's drawing); HWUI render time is the RenderThread's start of the frame
(its `EGL_WIDTH` query) to the frame queued after the swap (GPU drawing, the
wait for it and the readback).

### Real apps under the GPU path

`scripts/app-windows-run.py --angle` runs every pinned app twice over fresh
profiles: the default pass (automatic selection) and a GPU pass with
`ANDRODOS_GPU=warp`. Both must meet every check of the app (window, each
scenario step, saved data reopened after the restart simulation, native
libraries, boot image, JIT and its code gate); in the GPU pass additionally
`ANDRODOS_GPU_SELECT=warp`, HWUI and the presenter installed, every frame
from HWUI (`software=0`), no EGL error, `renderer_threads=1` (HWUI's
RenderThread stays, as in milestone 2, also for apps that leave their own
threads). GPU windows are captured as the desktop composed them
(`PW_RENDERFULLCONTENT`).

Result (run 48026068741, both hosts): all three apps pass both passes.
Markor (file list, new-file dialog, Hebrew note, its save and reopen after
the restart simulation), KeePassDroid (database creation through the
document picker, password dialogs, entry editing, reopening with the
password; native Argon2) and MetroVault (Jetpack Compose UI) drew every
frame with HWUI: dialogs and popups are separate `ViewRootImpl`s with their
own `ThreadedRenderer`, `ANativeWindow` and EGL surface, composited into
the activity's window by the compositor as software children were; Compose
draws through `RenderNode`s on the hardware canvas. One fix was needed: the
host's document picker activity (Android's DocumentsUI stand-in) had no
`FLAG_HARDWARE_ACCELERATED`, so it drew in software (39 of KeePassDroid's
245 frames in run 48020197123); it now has it, as DocumentsUI does.

On the runners DXGI lists the Basic Render Driver twice: once as the
software adapter (WARP) and once without the software flag (the display's
render adapter on a GPU-less VM); the deny list (vendor 0x1414) is what
keeps the second one from being taken as hardware.

### CI checks changed in milestone 3 (`framework-windows-tests.py`)

- The milestone 1-2 rule "default runs print no GPU line" is replaced by a
  positive check in every default run (component, lifecycle, window,
  persistence, the three product runs, every app's default pass): exactly one
  `ANDRODOS_GPU_SELECT=cpu reason=no-hardware-adapter adapter=none` per app
  process, WARP listed as skipped for being software and nothing skipped for
  another reason, no other GPU line (no self-check, presenter or HWUI), and
  `ANDRODOS_FRAME_STATS` with software frames only (`hwui=0`, GDI).
- `ANDRODOS_GPU=0`: CPU selected without enumerating adapters.
- The explicit `warp` runs (GPU check, GPU window gate, GPU persistence) must
  say `ANDRODOS_GPU_SELECT=warp reason=forced` on WARP and, besides the
  milestone 2 checks, have every frame of the run from HWUI.
- Forced self-check failure (`ANDRODOS_GPU_TEST=self-check-fail`, automatic
  selection): the three product runs of the fixture with all their checks;
  each must show the self-check's comparison failing on the candidate (WARP
  stands in for the missing hardware adapter), `ANDRODOS_GPU_SELECT=cpu
  reason=self-check-mismatch`, no GPU drawing, software frames only.
- Device loss (`ANDRODOS_GPU=warp ANDRODOS_GPU_TEST=device-lost`: both
  contexts lost with ANGLE's `GL_CHROMIUM_lose_context` at HWUI's second
  swap): the three product runs with all their checks; each must find the
  loss by the reset status, switch its windows to software, release the swap
  chains, and draw software frames after the HWUI ones.

### Measured: WARP against CPU drawing (run 48026068741)

The same app runs (same scenario, same host, back to back), the app
process's CPU time from its job (user + kernel, summed over the app's runs),
the frames and their mean render time:

| Host | App (runs) | CPU time, CPU drawing | CPU time, WARP | Frames CPU / WARP | Mean frame ms CPU / WARP | Peak working set MB CPU / WARP |
| --- | --- | --- | --- | --- | --- | --- |
| 2022 | Markor (3) | 3,154 ms | 11,294 ms (3.6x) | 503 / 314 | 0.90 / 12.54 | 635 / 709 |
| 2022 | KeePassDroid (3) | 2,170 ms | 7,013 ms (3.2x) | 511 / 457 | 0.80 / 8.39 | 622 / 708 |
| 2022 | MetroVault, Compose (1) | 4,968 ms | 21,499 ms (4.3x) | 219 / 178 | 6.66 / 29.31 | 641 / 766 |
| 2025 | Markor (3) | 5,123 ms | 19,231 ms (3.8x) | 507 / 296 | 0.74 / 11.81 | 638 / 712 |
| 2025 | KeePassDroid (3) | 4,246 ms | 19,169 ms (4.5x) | 506 / 443 | 0.74 / 7.69 | 625 / 714 |
| 2025 | MetroVault, Compose (1) | 5,906 ms | 20,109 ms (3.4x) | 188 / 154 | 8.31 / 28.72 | 645 / 754 |

The fixture's window gate: 1.66 ms (2022) and 1.51 ms (2025) per software
frame against 28.46 ms and 22.17 ms per HWUI frame on WARP. WARP costs 3.2
to 4.5 times the CPU time, 4 to 16 times the frame time, fewer frames reach
the window, and 70 to 125 MB more memory: it is a CPU rasterizer behind
Direct3D, plus a readback and a second upload per frame. Automatic selection
therefore never picks WARP; `warp` stays the tests' switch, because it runs
the whole GPU path where no GPU exists.

### Owner PC script

`scripts/owner/owner-gpu-auto.ps1` (in the owner bundle with ANGLE and
Markor's pinned APK) runs the fixture and Markor with automatic selection and
with `ANDRODOS_GPU=0`, closes each window after about 25 s, and writes
`owner-gpu-report.json`: the selection line and adapter, the HWUI EGL and
presenter identity, the self-check comparison, frame statistics, the first
frame time, CPU time and memory from the engine's proof (no SID, profile or
path), Windows version, processor, memory size and display adapter names and
driver versions. No user name, computer name, path or app data.

### Owner PC run on Intel Iris Xe (2026-12-08) and what changed

The owner ran `owner-gpu-auto.ps1` (bundle of run 48133433324) on Windows 11
Pro 10.0.26300, i7-1260P, one Intel Iris Xe adapter (`VEN_8086&DEV_46A6`,
driver 31.0.101.4255), Windows PowerShell 5.1. Two defects showed:

1. **The script never found its window.** `FindWindow('AndroDosWindow',
   $null)` was declared with a .NET `string` title; PowerShell passes `$null`
   to a string parameter as `""`, so it searched for a window with an empty
   title. No click and no `WM_CLOSE` were sent, every run was killed after
   five minutes, and the report had no frame statistics or proof. The script
   now enumerates the top-level windows of class `AndroDosWindow` and takes
   only one that belongs to the engine it started or to a process below it
   (the app's AppContainer process), so a window of another run is never
   used. `owner-reboot-test.ps1` (which did not look for its window) uses the
   same lookup, records when the window appeared, and has `-AutoClick` for
   CI. The scripts had never run in CI: they now do, on both hosts, from the
   assembled bundle, with Windows PowerShell 5.1 and `-ExecutionPolicy Bypass
   -File` (`scripts/owner/owner-scripts-ci.py`). Every run must find its
   window, end by itself with exit 0, and report frame statistics and the
   engine's proof fields; the reboot script's two phases must carry the count
   over (only the restart itself cannot happen in CI); nothing the owner
   sends may hold the user name, the computer name or a profile path.
   Running them in CI found three more defects: both scripts carried two
   UTF-8 byte-order marks (Windows PowerShell 5.1 read the second as a
   command, so `param()` no longer bound; `make-owner-bundle.py` now refuses
   a second mark), `Get-FileHash` (a script function of Windows PowerShell's
   Utility module) is not found when `powershell.exe` starts from a
   PowerShell 7 console (the scripts hash with .NET), and the test app
   aborts at start over the engine's own libc subset (its C library suite
   calls `asprintf`; the scripts run it with `ANDRODOS_BIONIC_LIBC=original`,
   as CI qualifies it, and Markor with the subset, as CI runs real apps).
   Run 48216612179 (2022 and 2025): every run found its window in about
   2.5 s and ended by itself with exit 0.
2. **No hardware display ever opened.** The log said
   `ANDRODOS_GPU_SELECT=cpu reason=egl-initialize-failed` for the Iris Xe
   (feature level 11_1) with no `ANDRODOS_GPU_INITIALIZE_ERROR` line: the
   display request itself failed. ANGLE's source at the pinned commit
   (`src/libANGLE/validationEGL.cpp`, `ValidateGetPlatformDisplayCommon`;
   `include/EGL/eglext_angle.h`) shows why: our value for
   `EGL_PLATFORM_ANGLE_DEVICE_TYPE_HARDWARE_ANGLE` was `0x322A`; the
   constant is `0x320A`. ANGLE rejects any other device type with
   `EGL_BAD_ATTRIBUTE` ("Invalid value for EGL_PLATFORM_ANGLE_DEVICE_TYPE_ANGLE
   attrib") and `eglGetPlatformDisplayEXT` returns `EGL_NO_DISPLAY`. CI only
   ever asked for WARP (`0x320B`, correct), and `ANDRODOS_GPU=1` silently
   fell back to WARP, so the defect never showed. The values now live in
   `gpu_select.h` and CI compares them with the built ANGLE's header.
   The rest of the request is as ANGLE wants it (`Renderer11.cpp`,
   `initializeDXGIAdapter`): the LUID attributes need the D3D11 platform type
   and a hardware device type (with WARP ANGLE ignores them), at least one
   half non-zero, and the client extension
   `EGL_ANGLE_platform_angle_d3d_luid`, which this ANGLE always reports.
   ANGLE then finds the adapter by `HighPart` (signed) and `LowPart`
   (unsigned) and creates the device with `D3D_DRIVER_TYPE_UNKNOWN` on it;
   with no match it takes the first adapter that is not Microsoft's. Passing
   the LUID as `EGLint` to `eglGetPlatformDisplayEXT` is correct: ANGLE
   widens each value with its sign and narrows it back to 32 bits, so every
   LUID survives (the HWUI display uses `eglGetPlatformDisplay` with
   `EGLAttrib`, also correct).

What else changed:

- **Every display failure on one line**, from `open_display` (self-check,
  presenter) and HWUI's display:
  `ANDRODOS_GPU_DISPLAY_ERROR=step=getPlatformDisplay|initialize attempt=luid|default-hardware|warp egl_error=0x.... attributes=[EGL_PLATFORM_ANGLE_TYPE_ANGLE=EGL_PLATFORM_ANGLE_TYPE_D3D11_ANGLE,...] luid=HIGH:LOW libEGL=<file version> libGLESv2=<file version> client=<client EGL_VERSION>`.
  While a display is opened, ANGLE's own messages arrive through
  `EGL_KHR_debug` (`eglDebugMessageControlKHR`, supported by chromium/8127)
  as `ANDRODOS_GPU_ANGLE_DEBUG=type=... command=... error=0x... message=...`
  (bounded, anything path-like dropped).
- **Fallback.** A hardware request by LUID that fails is followed by
  ANGLE's default hardware request (no LUID). `ANDRODOS_GPU_DISPLAY=attempt=luid|default-hardware luid=... luid_match=0|1`
  says which opened and whether ANGLE's adapter is the chosen one; the
  presenter and HWUI then make the same request. If ANGLE's adapter is
  Microsoft's (the Basic Render Driver behind a default request), automatic
  selection refuses it (`display-not-on-the-chosen-hardware`) and draws on
  the CPU. The self-check still compares pixels before any GPU is trusted;
  the deny list and WARP never being chosen automatically are unchanged.
- **The LUID path in CI** (`ANDRODOS_GPU_TEST=luid-candidate`, component
  run `gpu-luid-candidate`): where no hardware adapter exists, the Basic
  Render Driver is the candidate by its LUID with the hardware device type,
  exactly the owner's request. It must open by LUID (`luid_match=1`), pass
  the self-check, and the process must still draw on the CPU
  (`reason=luid-candidate-checked`).
- **Inside the AppContainer.** The adapter enumeration and the D3D11
  feature-level probe of `gpu_select.cpp` run in the app process, inside the
  AppContainer, as ANGLE's device creation does. A failed probe now names
  its HRESULT (`d3d11-device-failed-0x...`). `load_egl` reports every load
  failure with its Windows error (`ANDRODOS_GPU_LOAD_ERROR=libGLESv2|libEGL|d3dcompiler_47 <error>`);
  `d3dcompiler_47.dll` (System32), which ANGLE loads only on first shader
  compile, is loaded up front so that its failure is named.
- **Owner diagnosis** (`AndroDos.Engine.exe gpu-diagnose RUNTIME`,
  `owner-gpu-auto.ps1 -Diagnose`, also embedded in the GPU report; in CI the
  LUID, default-hardware and WARP requests all open inside and outside the
  AppContainer, the LUID one on the adapter it names): one JSON
  object with, outside (the engine's process) and inside (a disposable
  AppContainer over read-only copies of the engine and ANGLE): every DXGI
  adapter (name, PCI ids, software/remote, LUID) with its D3D11 device
  creation (HRESULT, feature level); whether `d3dcompiler_47.dll` loads;
  ANGLE's load result, file versions, client version and the client
  extensions the path needs; and each display request (the chosen adapter
  by LUID, ANGLE's default hardware, WARP) with `eglGetPlatformDisplayEXT`
  and `eglInitialize` errors, the adapter ANGLE opened, an ES 3 context made
  current, and ANGLE's messages. No user name, computer name or path.

## A6: GPU frame time — frame stages, shared frames, shader cache (merged at 9909d00)

Branch `ccr-c55602af-jrd5ji-gpuperf`. Evidence:
`docs/validation/windows-gpu-frame-stages-2026-12-10.json`. Full gate
48427896784 (f04621f) and compiler gate 48431614329 green on windows-2022
and windows-2025; the "before" numbers are from 48402779828 (ef42c4b: the
same measurement on the old path), green on both hosts.

The owner's Iris Xe run (2026-12-09) showed HWUI frames at 6.7-10.4 ms
(`hwui_ms`) against 0.5 ms (`software_ms`). The two did not measure the
same span: `software_ms` is only the UI thread's Canvas drawing
(`lockCanvas` to `unlockCanvasAndPost`), `hwui_ms` the RenderThread's
whole frame including the GPU wait and the readback. Both counters stay as
they were (`ANDRODOS_FRAME_STATS`); a second line measures the same
stages for both renderers.

### Frame stages (`ANDRODOS_FRAME_STAGES`)

One line per app process, next to `ANDRODOS_FRAME_STATS`; per stage
`avg,p50,p95,max,n` in ms, or `none` where the renderer has no such stage.
Every time is taken on one clock, the C runtime's `CLOCK_MONOTONIC`
(`art/windows/java/frame_clock.h`), which `System.nanoTime` and HWUI's
`systemTime` read too, so HWUI's `FrameInfo` times compare with ours.

| Stage | HWUI (GPU) | Software Canvas (CPU) |
| --- | --- | --- |
| `ui` | `FrameInfo` DrawStart to SyncQueued (the UI thread's recording) | `lockCanvas` to `unlockCanvasAndPost` (the UI thread's drawing) |
| `sync` | RenderThread: SyncStart to IssueDrawCommandsStart | none |
| `draw` | IssueDrawCommandsStart to Skia's flush (renderFrame) | none |
| `flush` | Skia's `FlushAndSubmit` to the swap (marked in `SkiaOpenGLPipeline.cpp`, `windows-hwui-gpu.patch`) | none |
| `swap` | `eglSwapBuffers` until the frame is queued | none |
| `readback` | GPU to CPU readback of the frame (inside the swap; or a shared frame read back to be painted) | none |
| `post` | queue, copy and commit to the layer | the same |
| `compose` | window thread: children composited, frame handed to the presenter | none (part of the GDI paint) |
| `present_wait` | presenter queue | none |
| `present` | presenter thread until `eglSwapBuffers` returned | the GDI paint (`SetDIBitsToDevice`) |
| `present_readback` | the swap chain read back (only while readWindow asks) | none |
| `display` | presented to the desktop's next vertical blank (`DwmGetCompositionTimingInfo`, when the desktop reports it) | the same |
| `total` | frame start (`ui` start) to presented | the same |
| `to_screen` | frame start to that vertical blank | the same |

Each frame counts once (its first present; repaints are not stages).
Shader time: the self-check's `ANDRODOS_GPU_COMPARE` line adds its
adapter enumeration, display, draw and compile/link times; at the end each
context prints `ANDRODOS_GPU_SHADERS=hwui|presenter display_ms= programs=
shaders= compile_ms= link_ms= wait_ms=` (timed `glCompileShader`,
`glLinkProgram`, `glGetProgramiv`/`glGetShaderiv`, `glProgramBinary`;
ANGLE's Direct3D compile shows up in `wait_ms`, where Skia asks for the
link status).

### Where the GPU frame's time went (WARP, before)

Per HWUI frame the old path did: Skia's flush; `glReadPixels` of the whole
frame on the RenderThread (a GPU stall), an RGBA-to-BGRA loop, a copy into
the queue; on the window thread a copy into the presenter's task; on the
presenter thread an upload of the frame, `flushAndSubmit(GrSyncCpu::kYes)`
(a `glFinish`), a second `glReadPixels` of the swap chain and another loop
(kept for readWindow, done at every present), then the swap with
interval 1. The fixture's GPU window gate on windows-2025: `swap` p50
7.6 ms of which `readback` 6.5 ms, `present` 14.5 ms of which
`present_readback` 4.5 ms, `total` 37.2 / 114.7 ms (p50/p95). MetroVault
(Compose): the presenter could not keep up, `present_wait` 200 ms, `total`
278 ms.

### Shared frames (`gpu_frame.h`, `hwui_egl.cpp`, `gpu_present.cpp`)

- HWUI's window surfaces draw into Direct3D 11 textures of HWUI's display
  (pbuffers from client buffers, `EGL_ANGLE_d3d_texture_client_buffer`),
  so their contents stay between frames as HWUI expects.
- At the swap the frame is copied on the GPU (`CopyResource`) into a slot:
  a texture with a keyed mutex, shared (DXGI handle) with the presenter's
  device. The slot goes to the compositor as the frame (`post_gpu`); no
  pixels. A slot is used again only when every reference to its frame is
  gone (the layer's buffer, the presenter's last frame); at most eight.
- The presenter opens a slot once (`OpenSharedResource`, a pbuffer over it
  bound to a GL texture with `eglBindTexImage`) and composites a window's
  layers with Skia, as the compositor composited them on the CPU: a white
  canvas of the client size (an old frame's own size after a resize), the window's frame, then each child window
  after dimming what is below it. Shared frames and pixels (a software
  child) mix. It submits without waiting (`GrSyncCpu::kNo`), swaps with
  interval 0 (the desktop composes the last frame presented at its next
  composition), and reads its swap chain back only while readWindow asks
  (`AndroDosGpuWindowWantReadback`). Keyed mutex key 0 on both devices
  orders the GPU work.
- Pixels of a shared frame reach the CPU only when asked: the window
  manager's capture and readWindow, and a GDI paint (after a device loss)
  or a CPU composition; the presenter copies the slot into a staging
  texture of its device and maps it (`AndroDosGpuFrameRead`). Which way up
  a client-buffer texture holds a frame is measured at install (a frame
  cleared blue with its bottom half red: `rows=bottom-up`).
- If the extension, the device or keyed-mutex textures are missing, or no
  slot is free, the old readback path draws the frame
  (`ANDRODOS_GPU_FRAME_PATH=hwui-readback reason=...`); a terminated HWUI
  display (TRIM_MEMORY_COMPLETE, process end) also falls back, since a
  display initialized again has another device.
- The presenter starts at HWUI's install check, so the first frame already
  knows whether it is shared.
- `ANDRODOS_GPU_FRAMES=shared= readback= fallback= reads=capture:,window:,compose:
  presenter_readbacks=` at the end (printed with `ANDRODOS_FRAME_STATS`,
  `AndroDosGpuReport`: an app process can end right after its report).
- Media milestone 3 (merged with it): `present_shared` in
  `framework_surface.cpp` composites a window's frame and its child
  windows on the GPU; a window with layers of its own below or above it
  (a SurfaceView's, with a codec's pictures) takes `paint_layer`'s CPU
  path (`present_shared` returns false when `composed_layers` is not
  empty; `read_scene` reads the shared window frame back) until the
  presenter composes those layers too.

After (windows-2025, the fixture's GPU window gate): `swap` 0.39 ms,
no `readback`, `present` 8.5 ms, `total` 14.4 / 92.0 ms. Real apps
(p50 `total`, first run / later runs): Markor 33-53 → 10-23 ms, KeePassDroid
21-38 → 6-9 ms, MetroVault 278 → 60 ms (2025); on 2022 Markor 50-65 → 7-22
ms, KeePassDroid 22-49 → 6-7 ms, MetroVault 201 → 56 ms. Remaining GPU time
on WARP is WARP rasterizing on the CPU (`flush`, `present`); CPU drawing
stays at `total` about 2 ms.

### Shader cache (`shader_cache.h`)

Android's EGL blob cache: ANGLE (`EGL_ANDROID_blob_cache`) keeps each
program it linked, with the Direct3D shaders it compiled, in the cache and
takes it from there the next time. One cache per process, attached to the
self-check's, the presenter's and HWUI's displays. The file is the app's
own: `HardwareRenderer.setupDiskCache` names
`<cache dir>/com.android.opengl.shaders_cache` through the original
HardwareRenderer JNI (`windows-hardware-renderer-jni.patch` calls
`egl_set_cache_filename`, defined in `hwui_egl.cpp`); in a run-app process
the engine names the app (`ANDRODOS_APP_ID`), so
`/data/user/0/<app>/cache/com.android.opengl.shaders_cache` is known before
the app binds and the self-check uses it too. The guest path resolves in
the app's guest file system, inside the app's own data directory in its
AppContainer: no other app reads or writes it. Format: magic, version,
entries, FNV-1a hash (a file that does not check out is ignored and
replaced); at most 32 MB; written at most once a second while it changes
and at the end. `ANDRODOS_GPU_SHADER_CACHE=stats file= loaded= lookups=
hits= stores= save_errors=` at the end.

Measured (WARP): Markor's HWUI shader wait 316-335 ms in its first run,
10.4-11.1 ms in each later run (18 of 18 lookups hit); KeePassDroid
288-309 → 37-87 ms; the fixture's GPU persistence second process 244-257 →
16.7-16.8 ms (15 of 21 hit; before the cache the second process took
142-164 ms). On hardware the Direct3D compiler is the same, and the
driver's own compile follows; the owner script's `auto-warm` run shows it.

### CPU and memory

Per HWUI frame the old path made six full-frame CPU passes (two readbacks,
two swizzles, two copies) and an upload, and kept about 32 MB of CPU
buffers per window (HWUI's two readback buffers, the frame, the present
task, the presenter's last frame, its two readback buffers and the kept
readback). Now none on the way to the screen; frames live in slot textures.
Measured on WARP (all runs of an app's GPU pass, before → after): CPU time
Markor 27.2 → 22.7 s, KeePassDroid 21.4 → 18.1 s, MetroVault 24.4 → 24.2 s
(2025; it now presents every frame instead of falling behind); 2022 Markor
14.4 → 13.9 s, KeePassDroid 6.9 → 5.3 s, MetroVault 21.8 → 23.8 s (more frames reach the window); peak working set 15-45 MB lower
(Markor 708 → 691 MB, KeePassDroid 720 → 700 MB, MetroVault 758 → 713 MB on
2025). What remains on WARP is WARP's own rasterizer (the CPU drawing for
the GPU); the presenter's own ANGLE display (a second D3D11 device and
Skia context) stays, as the two-context design wants (the processor pool
keeps its lock). No polling thread was found: the presenter waits on its
queue, HWUI's vsync source only on request.

### CI checks (A6)

- Every window gate (software and HWUI; fixture and the three real apps):
  `ANDRODOS_FRAME_STAGES` per process with `ui`, `post`, `present` and
  `total` measured; HWUI frames also `sync`, `draw`, `flush`, `swap`,
  `compose` and `present_wait`; software frames none of those.
- Every HWUI run on WARP (window gate, its stress runs, GPU persistence,
  each real app's GPU pass): `ANDRODOS_GPU_FRAME_PATH=hwui-shared` and
  `presenter-shared`, `ANDRODOS_GPU_FRAMES` with shared frames,
  `readback=0`, `fallback=0`, `compose:0`, and no `readback` stage.
- Shader cache: the fixture's second GPU persistence process loads and
  hits what the first stored; in each real app's GPU pass the file is in
  `/data/user/0/<app>/` with no save error and every later run hits it.
- No time thresholds (WARP times are not the hardware's).

### Owner script

`owner-gpu-auto.ps1` runs each app three times: `auto` on a fresh
profile, `auto-warm` on the same profile (the shader cache of the first),
`cpu`. The report adds the parsed frame stages (`frame_stages`), the raw
line, `shaders`, `shader_cache`, `frame_path` and `gpu_frames`; the console
prints each run's stages (p50/p95). `owner-scripts-ci.py` requires the six
runs and the parsed stages.

## TextureView and SurfaceTexture

Beta 5 had none of it: every native of `SurfaceTexture`, `TextureView` and
`TextureLayer` was missing, so an app that uses them (Telegram's first
screen, video players, camera and map views) ended with an
UnsatisfiedLinkError.

A SurfaceTexture is now a buffer queue of the compositor without a window
layer (`framework_surface.cpp`, `TextureSink`): whatever draws into a Surface
(Canvas, OpenGL ES through EGL, a video decoder) posts to it as to a
window, the newest frame is kept, and `onFrameAvailable` is called. Two
consumers take it:

- the app's own context (`surface_texture.cpp`): `updateTexImage` uploads the
  frame into a 2D texture and binds an EGLImage of it to the app's
  `GL_TEXTURE_EXTERNAL_OES` texture; the matrix is the vertical flip of a
  device; detach and attach move it to another context, a wrong context is
  the original's IllegalStateException;
- HWUI (`hwui_texture_layer.cpp`): the original `DeferredLayerUpdater` class
  with the frame as a Skia image, drawn by the original `LayerDrawable`.

`eglCreateWindowSurface` of a SurfaceTexture (GLSurfaceView's successors,
Telegram) gives an app window over the same queue (`app_gl.cpp`).

Limits: a frame passes through CPU memory (no shared D3D11 texture yet); in a
window drawn in software (no usable GPU) a TextureView draws nothing, as on
Android without hardware acceleration; `TextureView.getBitmap` is blank.
Checked by the app patterns gate (`scripts/apps-windows-tests.py`):
`texture_image` samples a Canvas frame in OpenGL ES, and a run on WARP shows
one TextureView drawn with a Canvas and one with OpenGL ES.

## GLUtils, and the bytes of a bitmap

`android.opengl.GLUtils`, `ETC1` and `Visibility` are the original
`core/jni/android/opengl/util.cpp` (with `poly_clip.cpp` and `etc1.cpp`) in the
app GL module: most games written in Java load their pictures with
`GLUtils.texImage2D`, which had no native before beta 6. `util.cpp` reads a
Bitmap through hwui's `android/graphics/bitmap.h`; the stand-in of that name
(`art/framework/windows/appgl`) goes through the module's own AndroidBitmap
functions.

Skia's native 32-bit order on Windows is BGRA, so until beta 6 a Bitmap's
memory was B, G, R, A, while Android's is R, G, B, A: what an app read or wrote
itself (`copyPixelsToBuffer`, `AndroidBitmap_lockPixels`, a texture upload) had
red and blue exchanged. Skia, HWUI and the JNI are now built with
`SK_R32_SHIFT=0`, as on a device. The window frames handed to GDI stay BGRA:
a Canvas-drawn frame is converted when it is posted.
Checks: `bitmap_bytes` and `texture_image` in `scripts/apps-windows-tests.py`.

## Hardware buffers

A Flutter app with a platform view (a map, an advertisement) died on its first
frame: its `FlutterImageView` draws an `ImageReader`'s image through
`Image.getHardwareBuffer` and `Bitmap.wrapHardwareBuffer`, and the first was
null.

A hardware buffer here is memory. An app can allocate one for the processor
(`art/windows/java/ndk_buffer.cpp`); the engine also makes ones whose pixels are
complete and that nobody writes into afterwards, with the usage a device's would
have (`art/windows/java/framework_buffer.h`, used here by `hardware_buffers.h`):

- **An image's** (`image_reader.cpp`, `ndk_image_reader.cpp`) lies over the image's
  own pixels, without a copy (YUV is copied into the buffer's layout), with
  the usage its reader was made with; what produced the picture adds nothing to it.
  It outlives the image and the reader: the reader takes other memory for the next
  picture while a buffer or a bitmap still shows the last one. Every picture's
  buffer has an id of its own, as engines keep a texture per id. A `PRIVATE`
  image's is RGBA_8888, or YUV from the camera.
- **A bitmap over a buffer** (`buffer_bitmap.cpp`, called by the original
  `Bitmap.cpp`, `windows-canvas-jni.patch`) has the buffer's memory as its pixels,
  with its row stride: RGBA_8888, RGBX_8888, RGB_565, RGBA_FP16, RGBA_1010102 and R_8.
  RGB_888 and 8-bit YUV are converted. It cannot change; HWUI uploads it as any
  other bitmap, by its own generation id, so every frame is uploaded and leaves the
  texture cache with its bitmap.
- **`Config.HARDWARE`**: there are no bitmaps in GPU memory. One that is asked for is
  a bitmap in memory that cannot change, and `getConfig` answers the format of its
  pixels; unlike a device's it can be drawn on a canvas in memory and read. Before
  this, `copy(HARDWARE)` and a decoder asked for `HARDWARE` gave an empty picture
  (HWUI's own code for a host without a GPU, `windows-hwui.patch`).
- **`Bitmap.getHardwareBuffer`** gives the buffer a bitmap was made of, and for one
  asked for as `HARDWARE` one over its pixels; `IllegalStateException` for another, as on
  a device.
- **An EGL image of a buffer** (`eglCreateImageKHR` of an
  `EGL_NATIVE_BUFFER_ANDROID`, `app_gl.cpp`) keeps the buffer. A `GL_TEXTURE_2D` it is
  bound to gets the pixels; a `GL_TEXTURE_EXTERNAL_OES` one an ANGLE image of a
  texture with them, as `SurfaceTexture` does. That is the same as sharing the
  memory only while nobody writes into it: so only a buffer with
  `USAGE_GPU_SAMPLED_IMAGE`, which only the engine makes, has an EGL image, and it
  cannot be a renderbuffer. RGBA_8888, RGBX_8888, RGB_888, RGB_565, YUV 420 and YV12.

Not here: a buffer an app allocates for the GPU (`HardwareBuffer.isSupported` says
so), one that the GPU draws into, and Vulkan.

Checks: `hardware_images`, `hardware_bitmaps`, `ndk_image_textures`, and
`flutter_image` in the window of the run on WARP (`scripts/apps-windows-tests.py`).

## What remains

- WebView: `GLFunctorDrawable`/`WebViewFunctorManager` (the host functor
  manager is a stub), and texture layers without the copy: both want texture
  sharing between ANGLE contexts, i.e. D3D11 shared textures
  (`EGL_ANGLE_d3d_texture_client_buffer`).
- Zero-copy presentation: done in A6 (shared frames, above); one GPU copy
  per frame remains (HWUI's texture into a slot), which keeps HWUI's
  preserved contents. Rendering into the slots directly would need buffer
  age (partial updates) or a full redraw per frame.
- A hardware adapter: the automatic path (selection by LUID, self-check,
  HWUI on that adapter, device loss detected by the GPU itself) has run in CI
  only with WARP standing in. The owner's PC (Intel Iris Xe) runs
  `owner-gpu-auto.ps1`; until its report shows `ANDRODOS_GPU_SELECT=hardware`
  with matching self-check and HWUI frames, hardware drawing is unproven.
  A real device removal (driver reset) is simulated with
  `GL_CHROMIUM_lose_context`, not produced.
- On a hardware adapter, whether the GPU path is now faster than CPU
  drawing for these apps (A6 removed the readbacks and copies): the owner's
  rerun of `owner-gpu-auto.ps1` on the Iris Xe reports the frame stages
  and the warm launch; if it is still slower, the selection should prefer
  the CPU (one condition in `gpu_select.cpp`). Of the first GPU launch's
  9.4 s there, only 713 ms lay between the app's start and its first frame
  (`first_frame_ms`): the rest came before (engine and process start, ANGLE
  loading, the self-check); the self-check's times on its COMPARE line and
  the warm run separate it.
- Partial updates (buffer age, swap with damage regions), Skia's own
  persistent shader cache (SkSL; ANGLE's program cache is in place),
  HardwareBitmapUploader, GPU resource trims while running. A SurfaceView's
  layers (media milestone 3) composited by the presenter instead of on the
  CPU.
- The deny list holds only Microsoft's software and virtual adapters; known
  bad drivers are to be added from reports.
