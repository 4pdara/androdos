# Browsers made from Chromium

Chrome, Brave, Edge, Vivaldi and others share one design: the app's process shows the window, and each page, the graphics and several
helpers run in processes of their own (`android:isolatedProcess` services, `org.chromium.content.app.*ProcessService*`). The
engine has one process for an app.

**What AndroDos does (24 December 2026):** Chromium can do all of it as threads of one process, `--single-process`. It
reads its switches from `/data/local/chrome-command-line`, a file of the device's owner. `HostBrowserProcess.java` writes it for an
app that has these services, before any of its code runs, and does not start them (they would run inside the browser, which they are not
made for). An official build on Android honours the switch too (`content/browser/browser_main_loop.cc`).

**What it costs:**

- Pages are not kept apart from each other or from the browser. The AppContainer around the whole app stays: a page that breaks out gets
  what the browser app has (its own saved passwords and history), nothing else of the PC. For daily browsing the PC's own browser is
  the safer one.
- A page that crashes ends the browser.
- One browser context: private tabs are expected to fail ("Single-process mode does not support multiple browser contexts",
  render_process_host_impl.cc).
- The Chromium project calls the mode "unsupported and not fully tested".

**What Chrome needed besides:**

| What | Where |
|---|---|
| Its library loaded into reserved address space (report #28) | NDK-HOST.md, "A library in address space the app reserved" |
| Shared memory whose seals can be read and set (report #35: `F_GET_SEALS` was missing, Chrome's own check then ended it) | `bionic_runtime.cpp`, check `ndk_seals` |

**What the first run on Windows showed (24 December 2026, [51630952675](https://github.com/4pdara/androdos/actions/runs/51630952675), Chromium 162.0.8237.0 x86-64, both hosts alike):** Chromium loads
its library, starts its browser side and reaches its first-run screen, and does not get further:

| Windows drawn | What ended it | Correction (both seen right in the later runs below) |
|---|---|---|
| In software | `HardwareRendererObserver.nCreateObserver` had no native code there; Chromium asks for frame metrics before its first screen | The observer's natives are registered for every process (`canvas_check.cpp`) |
| On the GPU | "GPU process isn't usable. Goodbye.", the window stayed empty. In one process Chromium draws with OpenGL ES only, but where its trial `SkipVulkanBlocklist` is on, its browser side has no OpenGL to fall back to (`gpu_data_manager_impl_private.cc`, `supports_gpu_mode_hardware_gl_`) | `--disable-features=Vulkan,SkipVulkanBlocklist --disable-skia-graphite` beside `--single-process`: the host has no Vulkan |

That the trial was on is read from the source and from what the log shows, not seen directly.

**The second run ([51635605057](https://github.com/4pdara/androdos/actions/runs/51635605057), the build of 7c81b1c):** both causes are gone, drawn either way on both hosts. All four
runs then ended at one place: Chromium locks some of its memory and sees that it is locked by asking for a limit (`getrlimit`) into it, which must fail with `EFAULT`
(`base/memory/protected_memory_posix.cc`). AndroDos wrote there and faulted. The calls `getrlimit`, `prlimit`, `getrusage`, `uname` and `sysinfo` look at the address first
now (`app_writes` in `bionic_runtime.cpp`; check `ndk_own_pages`).

**The third run ([51639964855](https://github.com/4pdara/androdos/actions/runs/51639964855), the build of f09352d):** Chromium opens on both hosts, drawn by the processor and by the
graphics card, without a crash, for the minute and a half of the check: its first screen, in Hebrew and right to left, a window after 11 to 13 seconds; 860 to 880 MB of memory at the peak.
The check did not go past that screen, so **no page was seen yet**; the next one presses its button and opens two sites. Known from the log: a proxy that is given
by a script (PAC) does not work in Chromium here ("Cannot use V8 Proxy resolver in single process mode"); a proxy with an address is not touched by that.

**The fourth run ([51642308685](https://github.com/4pdara/androdos/actions/runs/51642308685), the same build):** the button was pressed and the browser did not come. Chromium's
browser window ends itself while the first screens show, and they ask for it again with the app's launch intent. The host took that for a second start of the app and only brought the
task to the front; Android starts an activity of launch mode `singleTask` (and its relatives) when the task has none running. `HostTask.startsAlone` does so now. Two more things from its log, corrected with it: `AudioManager` asked for
the sound devices every 100 ms for as long as the app ran, because the empty list was given as a failure; and a timer descriptor's waker that Windows calls a little early is armed
again (seen in the code only, not known to have happened). The process used one processor's whole time from its start, and it is not known yet which thread does: the end of a run names them now (`ANDRODOS_APP_THREADS_CPU_MS`).

**The fifth run ([51647840214](https://github.com/4pdara/androdos/actions/runs/51647840214), the build of 724e70b):** the browser's window starts now, on both hosts, and the app ended while it was made: it names a folder by the
raw bytes of its profile's key, control characters among them, and the host refused such a name ("Ambiguous guest system path"). Linux allows every character but `/` and NUL. They are stored as stand-ins now, as `:` and `?` were
(NDK-HOST.md; checks `file_names` and `guest_system_path_test.cpp`).

**The sixth run ([51655220351](https://github.com/4pdara/androdos/actions/runs/51655220351), the build of 972ca070):** the folder is made and the browser's window goes on to its new tab page. All four
runs ended when Chromium locked the pixels of a bitmap (`AndroidBitmap_lockPixels`): the JNI environment that it passed was not known as the loader's own, and Android's original code called through it
with the calling convention of Windows. The loader knew its environments by the address of their function table; the likely reason (from the registers; not seen in Chromium's source) is that
Chromium puts a table of its own, a copy, in its place. An environment is known by a mark of its own now (`ShadowEnv` in `app_native.cpp`; the ARM sample's `paint` passes such a copy).

**The seventh run ([51663954886](https://github.com/4pdara/androdos/actions/runs/51663954886), the build of 7e165f0c):** the pixels are locked, and the browser's own window with its toolbar is
made. All four runs ended when Chromium wanted to give the window to Android's compositor by itself (`ASurfaceControl_createFromWindow`, which `dlsym` does not find here on purpose: NDK-HOST.md). Chromium asks only for the
version of Android before it relies on that (`IsAndroidSurfaceControlEnabled` in `gpu_finch_features.cc`). `AndroidSurfaceControl` stands among the disabled features now; it draws into the window's own surface then. The next run had it.

**The eighth run ([51669791500](https://github.com/4pdara/androdos/actions/runs/51669791500), the engine of that branch on the build of the seventh):** Chromium shows its first screen, in Hebrew, on both hosts, and goes on after
its button. Then it ended on a call through an empty pointer: `eglCreateSyncKHR`. Chromium brings its own ANGLE, which runs over the device's EGL. That ANGLE takes an EGL that says 1.5 to have fences (`DisplayEGL.cpp`), but
asks for their functions only when `EGL_KHR_fence_sync` is listed (`FunctionsEGL.cpp`). AndroDos's EGL is ANGLE on Direct3D 11, which says 1.5 and has no EGL fences. Every Android device has them, so AndroDos makes them
now over OpenGL ES 3's own (`art/framework/windows/egl_fences.h`; NDK-HOST.md) and lists both extensions. Checked on Linux with Mesa (`tests/egl-fences`), and the test app checks the same as `ndk_fences`. **Not run on Windows
yet**: it needs a new full build.

**The ninth run ([51679641132](https://github.com/4pdara/androdos/actions/runs/51679641132), the build of 4e02e07e): Chromium opens sites.** On both hosts, drawn by the processor and by the graphics card, for the three and a half
minutes of the check and without a crash: its first screens and its new tab page in Hebrew, an address typed, the main page of the Hebrew Wikipedia right to left with its pictures, and scrolling. 1.3 GB of memory at the peak (860 to 880 MB in use).
The run counts as failed for two reasons that are not Chromium's: its question about notifications covered the first address (the check answers it now), and one frame of the graphics card's drawing was read back.
**Google's Chrome was not run**: it has no x86-64 build here, and the owner's is arm64, which is translated.

What it showed besides: the network thread used one processor's whole time (203 of 210 seconds). It waits (`epoll`) for connections to become readable, and AndroDos asked Windows whether they can be written to as well,
which an idle connection always can; so the wait never slept. This touched every app whose native code waits for its connections so. A wait now asks only for what the app asked for, and a change inside the
process ends it at once (`poll_sockets` in `bionic_runtime.cpp`; check `threads-rest` in the C library's quick check). `utimensat`, with which Chromium keeps its cache in order, exists now
(check `file-times`). Both checks passed on both servers ([51682110084](https://github.com/4pdara/androdos/actions/runs/51682110084)).

**The tenth run ([51688619024](https://github.com/4pdara/androdos/actions/runs/51688619024), the build of 683596c5 with the present engine), 25 December 2026: the same on both hosts, with a processor at rest.** No thread but the browser's main one used more than
three seconds in the three and a half minutes (the network thread had used 203). First picture after 3.5 to 5.7 seconds. It is drawn right by the processor and by the graphics card; the graphics card's pass still counts as failed for a frame that was
read back. Not checked: signing in to a site, downloads, videos and sound in a page, and a site in several tabs.

**The other way, not built:** real processes for these services, over the Binder between processes that system apps use (SYSTEM-APPS.md).
It would need file descriptors, shared memory and surfaces between processes, and each process costs an Android runtime.

**Test:** `art-dex-windows` with `diagnose_only` `browsers` and `app_reported` runs Chromium's own x86-64 build
(`app-browsers.lock.json`) on both hosts. A report, not a gate. Google's Chrome itself is arm64 only in what the owner has; it is seen on the
owner's PC.
