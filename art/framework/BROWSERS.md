# Browsers made from Chromium

Chrome, Brave, Edge, Vivaldi and others share one design: the app's process shows the window, and each page, the graphics and several
helpers run in processes of their own (`android:isolatedProcess` services, `org.chromium.content.app.*ProcessService*`). The
engine has one process for an app.

**What AndroDos does (24 December 2026, not run on Windows yet):** Chromium can do all of it as threads of one process, `--single-process`. It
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

**The other way, not built:** real processes for these services, over the Binder between processes that system apps use (SYSTEM-APPS.md).
It would need file descriptors, shared memory and surfaces between processes, and each process costs an Android runtime.

**Test:** `art-dex-windows` with `diagnose_only` `browsers` and `app_reported` runs Chromium's own x86-64 build
(`app-browsers.lock.json`) on both hosts. A report, not a gate. Google's Chrome itself is arm64 only in what the owner has; it is seen on the
owner's PC.
