# A2: Android windows on Windows (design)

Status: A2 qualified for the signed fixture. Run 47641126560 at 074f26a passed
the required window gate on Windows 2022 and 2025
(`docs/validation/windows-window-ui-2026-12-06.json`): first frame, click,
Hebrew text through the input method, Backspace as key events (KeyCharacterMap
from the original Virtual.kcm, the `input` service), a desktop resize to
960x600 (IWindow.resized, relayout, a frame at the new size), hover on the
button, the wheel scrolling the ScrollView (VelocityTracker, ACTION_SCROLL),
and the desktop's close finishing the activity. Every window readback equals
the layer's frame (the readback retries until the print and the painted frame
agree). The engine reports `ui_verified` only when all of them pass;
`ordinary_apk_supported` stays false until real APKs run in a product mode.

Earlier: first part qualified. Run 47628893294 at c61f1a6 passed the required
Windows gate on Windows 2022 and 2025
(`docs/validation/windows-window-click-2026-12-06.json`): the first frame drawn
by the original `ViewRootImpl` is shown pixel for pixel by a visible Win32
window at the display size, a click posted to the window reaches the original
`Button`, its `OnClickListener` changes the greeting to the he-IL counter text
and the redrawn frame is shown (identical frame hashes on both hosts), the
lifecycle completes, no window is left and DestroyJavaVM returns. Keys, IME
text, hover/wheel, resize and close remain; `ui_verified` stays false until
they pass.

Hebrew text qualified: run 47635935983 at 42acee3 passed on Windows 2022 and
2025 (`docs/validation/windows-hebrew-text-and-persistence-2026-12-06.json`).
The host is the input method: the original InputMethodManager starts input for
the focused EditText and hands over its `IRemoteInputConnection`;
`HostInputMethodManager` commits the text typed in the Win32 window (WM_CHAR,
UTF-16 from the Windows keyboard layout) with `commitText`. The window gets its
focus as the dispatcher's FocusEvent through the input channel. The gate types
"שלום AndroDos" and requires the editor text and a redrawn frame.
Keys (qualified in run 47641126560, see the status above): `framework_keys.cpp` (KeyCharacterMap with libinput's .kcm
rules and the original Virtual.kcm, KeyEvent labels), the `input` service with
the virtual keyboard, and WM_KEYDOWN/WM_KEYUP as KeyEvents for non-text keys.
While no editor is bound (a game steered with letters), letters, digits, space
and punctuation are KeyEvents too, press, repeat and release, as from a keyboard
connected to an Android device; the WM_CHAR of such a press is dropped. With an
editor they stay text.

Earlier: in progress (diagnostic). A1's activity host
reaches the original `ViewRootImpl` through `handleResumeActivity` →
`WindowManagerGlobal.addView` with the host services of
`art/framework/host/java`. This document fixes how A2 presents those windows
and delivers input, keeping the app side original.

Implemented so far (Windows tests run it with `ANDRODOS_ACTIVITY_HOST=2`):
- `addToDisplayAsUser` returns `ADD_FLAG_APP_VISIBLE` (without it the original
  `ViewRootImpl` lays the window out as `GONE`), and the activity stays resumed
  until the window's first `finishDrawing`.
- The compositor model (`art/windows/java/framework_surface.cpp`): transactions
  carry per-layer changes (flags, window crop, parent, buffer, frame-rate hints,
  blur regions) and commit atomically, with committed listeners;
  `BLASTBufferQueue` (sync and pending-transaction rules) and `Surface`
  (`lockCanvas`/`unlockCanvasAndPost` over a BGRA back buffer, bound to the
  original Canvas by `art/framework/windows/window_canvas.cpp` in the HWUI
  resource module).
- `android.os.Parcel` (`art/windows/java/framework_parcel.cpp`, libbinder's
  data layout, binders kept in a per-Parcel reference table, no file
  descriptors yet): `SurfaceControl` passes its layer metadata in one. The
  Windows tests require its round-trip proof.
- Presentation: `HostCompositor.present` gives each window layer a Win32
  top-level window on one engine window thread, hidden until the first frame;
  every committed buffer repaints it (`SetDIBitsToDevice`). `readWindow`
  compares what the window paints (`PrintWindow`) with the layer's frame;
  `dismiss` destroys it when the window is removed.
- `HostCompositor.capture` reads back the first frame at `finishDrawing`; the
  Windows tests save it as `window-first-frame.bmp` (half size, grayscale).
  Run 47622312501 at 242f11a drew the first frame on Windows 2022 and 2025:
  1280x800, 168 colours, the he-IL greeting right-aligned and the button,
  drawn by the original `ViewRootImpl` in software; the lifecycle then
  completed. The window manager now shows the layer at `finishDrawing` (as
  WMS does) and the Win32 window keeps the display size on smaller desktops.
- Input: `MotionEvent` and `KeyEvent` natives (`framework_motion.cpp`, libinput's
  data model and transform rules; the original libinput needs libbinder and
  AIDL-generated headers); MessageQueue event sources (`framework_queue.cpp`,
  as Looper file descriptors); the input connection queues events from the
  server end and the receiver's Looper thread runs the original
  `InputEventReceiver.dispatchInputEvent` (`framework_input.cpp`). The window
  thread translates the left mouse button to one touch pointer. The host
  clicks the activity's button through the window (posted Win32 messages) and
  waits for the original `OnClickListener` to change the greeting and for the
  redrawn frame (`window-after-click.bmp`).
  Still to come: keys and IME text, mouse hover and wheel, resize and close.
- Shutdown: the original `SurfaceSyncGroup` starts a timer `HandlerThread`; an
  Android process is killed rather than its VM destroyed, so the activity host
  quits the Framework's Looper threads before DestroyJavaVM and the gate
  requires that no non-daemon thread is left.

## Principle

The app process runs the original `ViewRootImpl`, `Choreographer`,
`Surface`, `SurfaceControl` and `InputEventReceiver` Java code. AndroDos
replaces only the system side a device would provide: the window manager
(`HostWindowManager`/`HostWindowSession`), SurfaceFlinger (the compositor
model in `art/windows/java/framework_surface.cpp`), the vsync source
(`framework_display.cpp`) and the input dispatcher. Each window is one Win32
top-level window owned by the engine inside the app's AppContainer.

## Rendering: software first

`ThreadedRenderer.sRendererEnabled` is false (A1 policy until A5), so the
original `ViewRootImpl.drawSoftware` path draws:

1. `Surface.lockCanvas(dirty)` → native lock returns a Canvas over a Bitmap
   backed by the window's current buffer. The buffer is a 32-bit BGRA DIB
   section owned by the layer, sized from the relayout result.
2. Views draw with the original Canvas/Paint/Skia CPU raster already qualified
   (`CPU-GRAPHICS.md`, `JAVA-CANVAS-WINDOWS-VALIDATION.md`).
3. `Surface.unlockCanvasAndPost` → the buffer is queued to the layer; the
   compositor presents it to the Win32 window (`BitBlt`/`UpdateLayeredWindow`
   on the window thread). Dirty regions limit the copy.

A5 replaces step 3 with HWUI on ANGLE/D3D11 without changing the app side.
A5 milestone 1 (`GPU-HOST.md`): with `ANDRODOS_GPU`, step 3 presents through an
EGLSurface over the window's HWND (ANGLE, D3D11); drawing is still step 1-2.

### RenderNode recording in a software window (Jetpack Compose)

Apps can record into `RenderNode`s whatever the window's renderer is.
Jetpack Compose does: on API 29+ its `AndroidGraphicsContext` always makes a
`GraphicsLayerV29`, and `GraphicsLayerOwnerLayer.updateDisplayList` records
the layer into the node (`RenderNode.beginRecording`). `RecordingCanvas` uses
the original `android_graphics_DisplayListCanvas.cpp` JNI
(`windows-recording-canvas-jni.patch`: only the table, through the checked
`MAKE_JNI_*` macros), over HWUI's `SkiaRecordingCanvas`/`SkiaDisplayList`
from the host build; recording needs no GPU and no render thread.

Drawing: a software `Canvas` refuses `drawRenderNode` (Android throws
`IllegalArgumentException`), and Compose's `GraphicsLayer.draw` checks
`Canvas.isHardwareAccelerated()`: on a software canvas it runs the layer's
draw block on that canvas (`CanvasDrawScope`) instead of `drawRenderNode`.
That is the path a Compose app takes here; overscroll stretch effects are
skipped on software canvases the same way. Nothing is substituted.

Checks: the fixture's `RenderNodeProbe` (product run, `rendernode.txt`)
records, re-records (pooled canvas reset), nests, sees the software refusal
and verifies the software-drawn pixels. The canvas check draws a node the
signed Java recorded with HWUI's `RenderNodeDrawable` into a Skia raster
canvas (after the staging-to-render sync `prepareTree` would do, as HWUI's
own test utility does) and compares all 1,024 pixels. Windows 2022 and 2025
passed both in run 47792319006, where MetroVault (Compose) drew its first
screen.

## Window session (`HostWindowSession`)

- `addToDisplayAsUser`: creates the Win32 window (hidden until the first
  frame), the root layer and an input channel pair; returns `ADD_OKAY`, the
  client end of the channel, and insets/frames for the one display.
- `relayout`: sizes the layer to the requested frame, returns the window
  frame, a valid `SurfaceControl` for the layer and the configuration; the
  first relayout with `VISIBLE` shows the Win32 window.
- `finishDrawing`: completes the first frame (window shown).
- `remove`: destroys the window, layer and channel.
Window size changes from the user (resize, maximize) come back as
`IWindow.resized` with new frames, as on a device (what shows until the app has
drawn them: "A window's new size").

The X (`WM_CLOSE`) ends the app, or hides its windows and leaves it running
behind an icon in the notification area when its user chose that:
[BACKGROUND-HOST.md](BACKGROUND-HOST.md). A click on Close in the bar of a
full-screen window sends the same message, and so does the menu of the taskbar
button of a minimised one.

## Frame clock

`DisplayEventReceiver.nativeScheduleVsync` arms one vsync for the receiver's
Looper. A per-process clock (a waitable timer at the display refresh rate,
aligned to `System.nanoTime`) posts the vsync to that Looper's MessageQueue,
where the original `dispatchVsync` runs `Choreographer.doFrame`. One
requested vsync yields one delivery, as with SurfaceFlinger.

## Input

`InputChannel.openInputChannelPair` creates an in-process pair (a lock-free
queue plus a Windows event per end). The window thread translates Win32
messages and sends them through the server end:

- mouse and touch (`WM_POINTER*`, `WM_MOUSE*`) → `MotionEvent`
  (ACTION_DOWN/MOVE/UP, hover, scroll), in window coordinates scaled by the
  display density;
- the right mouse button → a mouse's `BUTTON_SECONDARY` (press, move, release);
- keys (`WM_KEYDOWN/UP`, `WM_SYSKEY*`) → `KeyEvent` with Android key codes and
  meta state;
- text and IME (`WM_IME_*`, TSF later) → committed text through the app's
  `InputConnection` via `HostInputMethodManager`, so Hebrew typed with the
  Windows keyboard layout reaches the app as text, not as key guesses.

`InputEventReceiver.nativeInit` registers the client end with the receiver's
MessageQueue; the queue's Windows event wakes the Looper (the qualified
`framework_queue.cpp` wait) and the original `dispatchInputEvent` runs.
`finishInputEvent` acknowledges each event back to the dispatcher.

### Text typed over two fields

A field can pass the typing on while it takes a character: Telegram's country code to
the phone number, one box of a code to the next. What Windows typed used to be sent
at once to the field that was bound when the key was pressed. A digit pressed before the app
had moved the focus still came to the first field, and that field put it in front of what the
second already had: digits typed quickly were mixed up (the owner's report on Telegram, 24
December 2026; the cause is read from the code, Telegram itself was not run). Now
`HostInputMethodManager.deliver` gives one character at a time on the thread of the views,
and lets `InputMethodManager.checkFocus` bind the focused field before each. Check: the
last lines of `pad_run` in `scripts/apps-windows-tests.py`. Passes on both servers (full gate [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)).

Forkgram, which has Telegram's screens, then showed what was still missing (full gate
[51754968981](https://github.com/4pdara/androdos/actions/runs/51754968981), step "typed"): of
972501234567 typed at once, only the 9 arrived. Its field sets its own text after each
digit; `InputMethodManager` then starts the input again in a message, and until that has
run the connection refuses what it gets ("Session id mismatch"). So each character now
also has a message of its own (`HostInputMethodManager.next`). The two fields of `pad_run`
set their own text too.

All twelve digits then arrived, in the wrong order ("+731 456972250", full gate
[51773744955](https://github.com/4pdara/androdos/actions/runs/51773744955)). A record of
the focused and the served field (diagnosis
[51786847787](https://github.com/4pdara/androdos/actions/runs/51786847787)) gave the
cause: that screen has a number pad of its own and sets `FLAG_ALT_FOCUSABLE_IM`, so its
window takes no input method. `InputMethodManager` does not follow the focus in such a
window; the connection from before stayed with the country code, and every digit went
there after the focus had moved to the number. On a device the keys of a connected keyboard
never pass the input method and reach the focused field. So in such a window
`HostInputMethodManager.press` gives what is typed to the focused field, as key events or,
for a character without a key (Hebrew), as an event with the character; with no text field
in focus the keys stay keys (`hasEditor`). The end of `pad_run` does the same in a window
with that flag. Seen on both Windows versions, with and without the graphics card (full gate
[51788126473](https://github.com/4pdara/androdos/actions/runs/51788126473)): `pad_run` passes, and
Forkgram shows +972 50 123 4567 in the right field and order in all four pictures.

### Keys on a number pad

A calculator, a dialler or a PIN screen made for a phone has buttons and often no
code for keys, so a keyboard does nothing in it, on an Android device as well.
Found by a report on Fossify Calculator 1.4.0: its source has no key handling at
all, so the keys that beta 11 delivers were left unhandled. On a PC the keyboard
is what the user reaches for, so AndroDos touches the button for them:

- **The app is first.** The key goes to it as before, and only a press that
  `finishInputEvent` reports as not handled goes on
  (`framework_input.cpp` `receiver_finish`, then `HostKeypad`).
- **Only on a whole number pad:** each of the digits 0 to 9 on one enabled,
  visible, clickable button of the focused window, and no text field that takes
  text. A calendar, a list or a single "5" is not one. A display that can be
  pressed and shows one digit is told from the button by its size.
- **What is found:** the text of a view, or its description (a picture), its own
  or inside the clickable view around it ("2" over "ABC"); in Jetpack Compose the
  accessibility nodes. `*`, `/`, `-` and the decimal point are found under the
  signs calculators show (`×`, `÷`, `−`, `,`), a Latin letter also while Windows
  types Hebrew (C). Backspace needs a button `⌫`, `←` or `DEL`: a "C" deletes one
  character in some calculators and everything in others, so it is not guessed.
- **The character** is what Windows' keyboard layout types with the modifiers
  held (`typed_by`, `ToUnicodeEx` without changing the layout's state), so
  Shift+8 is `*`. Shortcuts and repeats press nothing.
- **Enter is "="**, decided before the app gets it, and only in touch mode: there
  the framework takes the first Enter to leave touch mode, or it presses the view
  that gets the focus then. With the focus moved by Tab or the arrows, Enter
  presses the focused view as always.
- **It is a touch** at the middle of the button, through the window's own input
  channel, so any kind of button takes it; not when something clickable covers it.
  It goes before the keys that already wait, so fast typing keeps its order.
- **Never in a log:** what is typed can be a PIN. `ANDRODOS_KEYPAD=touched` says
  that a button was touched and not which.

Windows check: `pad_run` in `scripts/apps-windows-tests.py` (fixture
`samples/art-apps/Pad.java`), on the CPU and GPU paths. Passes on both servers (full gate [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)).

## A window that reaches past the screen

Windows sometimes cuts the first paint of a window that was just shown at the
edge of the screen. The desktop keeps the window's picture and asks for no
paint when it is moved into sight, so the rest stayed white until the app drew
again. Seen in gate 51367308583 (windows-2025, a 1280x800 client on a 1024x768
screen: 1016x737 were painted in three runs in a row, and the next frame was
whole; "Restored state not shown"). A window painted with GDI whose first paint
finds part of it off the screen is painted once more 250 ms later, and again, up
to eight times, while Windows still cuts it (`repaint_whole`,
`ANDRODOS_WINDOW_PAINT=cut|whole` in the log). The runners' small screen stays:
it is what tests this.

## Back

A phone has a Back button or gesture outside the app; a PC has none, and many
apps draw no arrow of their own. In beta 9 only Escape, Alt+Left, the mouse's
side buttons and a swipe went back, and the swipe went the wrong way in
Hebrew. The ways back now, in every app:

- **A button in the title bar**, beside Windows' own caption buttons, in every
  window that has a title bar (`art/windows/java/back_button.h`), made after
  the app's first picture. Windows
  draws the title bar, so the button is a small window that the app's window
  owns: it is where `DWMWA_CAPTION_BUTTON_BOUNDS` says Windows' buttons begin,
  as high as they are and as wide as one of them, so it has the right size at
  every scale; it follows the window, and is hidden while the window is hidden,
  minimized, full screen or too narrow. It shows only the arrow and, under the
  pointer, a shade; the title bar's own colour stays behind it. The arrow is
  black, white on a dark accent colour, grey while the window is inactive, and
  has the system's colours in a contrast theme. Only where a long title
  reaches under it is its background filled. It is made of Windows' own
  `Button` class with the name "חזור" ("Back" in a left-to-right interface),
  which a screen reader finds and presses; its tooltip names the key,
  "חזור (Esc)". It never takes the focus and is not in the taskbar or Alt+Tab;
  the keyboard's way to it is Escape.
- **Two fingers sideways on the touchpad.** Fingers to the right are Back and
  to the left Forward; where the interface is right-to-left they change
  places, as in Chromium (`gesture_nav_simple.cc`). Windows sends the movement
  as `WM_MOUSEHWHEEL`. A swipe counts after two notches of movement
  (240 units) that is clearly sideways, once until the fingers rest. A driver
  that sends whole notches only needs five, so a wheel tilted once does
  nothing. Something under the pointer that can itself scroll that way when
  the swipe starts keeps it (`HostWindowSession.scrolls`): a view, or a node
  of a Jetpack Compose screen. A line of text without a movement method does
  not count: it reports a range and never scrolls. Over a web page the page
  decides (WEBVIEW-HOST.md, "Back and Forward").
- **Forward** is `KEYCODE_FORWARD`. An app that does not know it does nothing.

Every way sends `KEYCODE_BACK` to the window with the input focus, so Back
closes a dialog or a menu first, as on a phone. A dialog is composited into its
activity's window and needs no button of its own; one that gets a desktop
window, before its activity has one, has the button as any window.

**Direction.** One rule for the arrow, the swipe and the swipe over a page: the
first language the apps are given (`HostLocaleManager`: Hebrew and Arabic are
right-to-left). If the user chose English or French for AndroDos itself, the
manager starts the engine with `ANDRODOS_NAVIGATION_DIRECTION=ltr` and it is
left-to-right also on a Hebrew Windows (`LibraryService.NavigationDirection`;
Hebrew there is only the default and says nothing). The engine forwards `ltr`
and `rtl` and nothing else. The apps' own language does not change. The button
says "חזור", "Back" or "Retour" (`ANDRODOS_UI_LANGUAGE`, else the apps'
language). The log
says `ANDRODOS_BACK_DIRECTION=<ltr|rtl> source=<language|controller>`, and for
each swipe `ANDRODOS_SWIPE=<back|forward> fingers=<right|left> taken=<0|1>`.

Gate: `scripts/apps-windows-tests.py` in Hebrew, in English, and in Hebrew with
the manager's `ltr`: swipes as wheel messages in both directions, fine and
coarse, over text and over a list that scrolls sideways; the button's place
beside Windows' buttons, its name, its press, the focus, and moving,
minimizing and maximizing the window. **Not tested by any machine:** real
fingers on a real touchpad (what the driver makes of them), other scales than
the runner's 100%, a second monitor, contrast themes and a real screen reader.

## Minimising

An app is one task, and its desktop window is that task on the screen. Until
beta 11 a minimised app was told nothing and went on in the foreground. Now
minimising is what the Home button is on a phone:

- **Minimised:** `onUserLeaveHint`, `onPause`, `onStop`, for every activity that
  was visible (a see-through one and the one under it, from the top). **Shown
  again:** `onStart` (after `onRestart`), `onResume`, the same activities in the
  same window. Android's own code does it: `HostTask` sends the lifecycle items
  that system_server would.
- The window says so, not the one who asked (`task_sized`, `follow_task`,
  `HostWindowSession.desktopAway`, `HostTask.inBack`): `WM_SIZE` comes for the
  taskbar, the caption button, the system menu, Win+Down, Win+M, another program
  and `Activity.moveTaskToBack` alike. If the app has more than one desktop
  window they go and come together. The log says
  `ANDRODOS_WINDOW_TASK=<minimized|shown>`.
- **One state, two ways into it.** A task is on the screen, in the taskbar, or
  hidden behind its icon in the notification area (`HostTask.Place`; for the
  windows `TaskPlace` in framework_surface.cpp). For the app the last two are
  the same: `HostTask.leave` stops the activities in both. The X of a window
  that is in the taskbar only changes the place: no second `onStop`. Opened from
  there the app is on the screen again and not minimised: one `onResume`.
  A hidden task has no window that could be minimised, so `moveTaskToBack` and
  what the desktop says of its windows change nothing.
- A stopped activity's window goes when another activity covers it. One that
  stopped with the task keeps its window (`parked`), else it would have no
  taskbar button, with its last picture until the app draws again. The app's
  surfaces are destroyed at `onStop` and made again, as on Android.
- `moveTaskToBack` minimises the window without `onUserLeaveHint`: the app
  decided, not the user. Called before there is a window, the first one opens
  minimised.
- **What the app starts from there** waits in the task and is in front when the
  user returns, once however often a `singleTop` or `singleTask` activity was
  started. Android does this for an app on the Recents screen, which the taskbar
  is here; it refuses a start only when the task is gone from there, as a hidden
  app's is (BACKGROUND-HOST.md). It comes to the screen at once, and brings the
  window back, for ten seconds after the app itself went (`moveTaskToBack`) or
  the user clicked its notification, and when another process with a window
  starts it. Android counts its ten seconds from the last activity that the app
  opened or closed.
- The process is not in the foreground for the app itself (`HostProcessInfo.state`,
  for `getRunningAppProcesses`, `getMyMemoryState` and `getUidProcessState`):
  a foreground service, a service, or a cached process. Nothing is killed or
  frozen: services, threads and sound go on.
- **Memory:** `onTrimMemory(TRIM_MEMORY_UI_HIDDEN)` once the last activity
  stopped, once per leaving, as Android does for every app whose screen is gone.
  `TRIM_MEMORY_BACKGROUND` comes only to a hidden app: one in the taskbar is
  likely to be back soon.
- **Devices:** the camera gives no pictures; the microphone and the location go
  on only when they were in use (DEVICE-ACCESS.md, "Off the screen").
- **Different from a phone:** a minimised activity with `noHistory` stays, since its
  window is what the user opens the app with (a hidden one ends); a change of density while
  minimised reaches the activity when it is shown again; the Home intent leaves
  the window where it is.

## Full screen

A full-screen window has no title bar. It is `WS_POPUP | WS_MINIMIZEBOX |
WS_SYSMENU`: Windows minimises only a window that has the box, whether the
taskbar button, Win+Down or Win+M asks, and opens a system menu (Alt+Space) only
for one that has the menu. It still has no frame. Move, Size and Maximise are not in
the menu. Alt or F10 alone opens no menu: these are keys of games.

`art/windows/java/full_screen_bar.h` is a small bar at the top edge with Back,
Minimise and Close, as remote desktop and video players have:

- **With the pointer:** it comes when the pointer rests at the top edge for
  450 ms, under the pointer, and goes when the pointer leaves it. It takes no
  focus. A click works only after the pointer has moved on the bar, so a click
  meant for the app does not minimise it.
- **It does not disturb a game** (`full_screen_bar_state.h`, tested by itself in
  `engine/tests/full_screen_bar_tests.cpp`): it does not come while a mouse
  button is held, while the app hides the pointer, for a finger or a pen
  (`CURSOR_SUPPRESSED`), or while another window is in front. The pointer's
  place is read six times a second, only while the window is in front.
- **With the keyboard:** Ctrl+Alt+Home opens it with the focus on Back; Tab and
  the arrows move, Enter and Space press, Escape closes it. The app loses
  the window focus meanwhile, as to any window.
- The buttons are Windows' own `Button` class with names (Hebrew, English,
  French, by the rule of the Back button), in a window named "Window controls
  (Ctrl+Alt+Home)"; the order and the arrow follow the direction; a contrast
  theme's colours are used.
- While a web page inside the app has the keyboard, Ctrl+Alt+Home goes to the
  page; the pointer and Alt+Space work.

Gate: `away_run` in `scripts/apps-windows-tests.py`, in the automatic window and
in full screen (Hebrew; English on the GPU path). **Not tested by any machine:**
a click on the taskbar itself, Win+Down and Win+M, a second monitor, touch, a
real screen reader and a real game.

## Acceptance (Windows 2022 and 2025)

- The signed `ResourceActivity` window appears with its text and button drawn
  by the original View code; pixels are read back from the window buffer and
  compared with a reference.
- A synthesized click on the button runs its original `OnClickListener` and
  the redrawn counter text is read back.
- Typed Hebrew text reaches an `EditText` through the input method path.
- Close → `onPause`, `onStop`, `onDestroy`; the Win32 window and all layers,
  buffers and channels are released.

## Window identity, density and languages (December 2026)

Found by the owner with his own app (BookLibrary) on a Hebrew Windows 11 at
more than 100% scale: the window was titled with the component name, every
app shared one generic taskbar button, content was laid out for 160 dpi
whatever the display, a paragraph starting with Latin text was laid out
left to right, and U+FF0B FULLWIDTH PLUS SIGN drew as a box.

- **Title**: what Android shows for the window's task (Recents): the label
  of the activity's task description if it set one
  (`Activity.setTaskDescription` reaches `IActivityClientController`), else
  `ActivityInfo.loadLabel` (the activity's `android:label`, else the
  application's), in the app's locale (`HostWindowSession.windowLabel`).
  Android's own `WindowManager.LayoutParams` title (the component name, from
  `Activity.attach`) still names the layer.
- **Icon**: the engine draws the launcher icon itself, as a launcher does:
  `PackageItemInfo.loadUnbadgedIcon` (the activity's `android:icon`, else the
  application's, else the system's default app icon; adaptive icons through
  the original `AdaptiveIconDrawable` with the system's icon mask) into a
  Bitmap at the sizes the window's DPI asks for (`SM_CXICON`, `SM_CXSMICON`,
  `HostCompositor.iconSizes`), set as `ICON_BIG` and `ICON_SMALL`
  (`HostCompositor.setIdentity`). Chosen over a manager-written `.ico`:
  the engine has the original resource and drawable code, so the icon is
  the one Android would show (density, adaptive mask), also for apps run
  without the manager; no extra file crosses into the AppContainer.
- **Taskbar button**: each window gets the AppUserModelID
  `AndroDos.App.<app id>` (run-app's app id, the name of the app's
  AppContainer profile; the package name when there is none) through the
  shell's window property store (`SHGetPropertyStoreForWindow`,
  `PKEY_AppUserModel_ID`), set by the engine's window thread inside the
  AppContainer before the window is shown, so each app has its own button.
  The relaunch properties (pinning) are not set: the relaunch command would
  be the manager's, which has no command to start one app yet.
- **Density**: the app process is per-monitor DPI aware (v2). The display
  takes the effective DPI of the primary monitor, where the windows open
  (`HostDisplayManager`): `densityDpi` = 160 x DPI / 96 (100% 160, 125% 200,
  150% 240, 200% 320) in DisplayMetrics, DisplayInfo and Configuration;
  sizes are physical pixels (the display keeps 1280x800 dp: 1920x1200
  pixels at 150%). A window that opens on or moves to a monitor with
  another DPI (`WM_DPICHANGED`) changes the density as Android changes a
  display's density: the process gets a `ConfigurationChangeItem`, then each
  activity that does not handle the change (`android:configChanges`) is
  relaunched (`ActivityRelaunchItem`, ending in its lifecycle state) and one
  that does gets `ActivityConfigurationChangeItem`; the window then takes the
  size Windows suggests (a resize). Unlike a phone, the relaunch keeps the
  activity's window (`preserveWindow`, as for a resize): the Win32 window is
  the display. The manager chooses bundle density splits for the same
  density (docs/BUNDLES.md).
- **Languages**: the device's locale list is the Windows user's display
  languages in their order (`GetUserPreferredUILanguages`, read inside the
  AppContainer), mapped to Android locales by `HostLocaleManager.fromWindows`
  (BCP 47 through `Locale.forLanguageTag`, so he-IL is Android's iw/he; sort
  suffixes dropped; `qps-ploc`/`qps-plocm` to en-XA/ar-XB; en-US if empty).
  `Configuration.setLocales` then sets the layout direction from the first
  one, and the original resource negotiation picks the app's language, as
  on a phone: a Hebrew Windows lays apps out right to left. (The engine had
  he-IL then en-US fixed: an app with Hebrew strings only in its default
  resources then resolved to en-US, which is left to right.) A test
  controller may state the list for a run (`ANDRODOS_UI_LANGUAGES`, forwarded
  by the engine only when well-formed; the gate states he-IL;en-US, which
  its fixtures expect).
- **Fullwidth forms**: art/framework/SYSTEM-FONTS-WINDOWS.md.

Proof (`scripts/framework-windows-tests.py` `require_fidelity`, every product
run of the resource fixture; `scripts/fidelity-windows-tests.py`): the
window read from outside (GetWindowText, WM_GETICON pixels: the fixture's
adaptive icon colours and mask, the shell's AppUserModelID), the engine's and
the app's density against the window's monitor, the stated Hebrew list
giving right-to-left configuration and window, the runner's own languages
read inside the AppContainer and mapped, a stated list with an RTL language,
a pseudo-locale, a sort suffix and a repeat, and, where the runner's display
allows another scale, a scale change while the app runs (WM_DPICHANGED, the
density change, the relaunched activity drawing its density split's
drawable at the new density).

## Window modes (December 2026)

Every app used to open in the regular 1280x800 dp window. The owner asked
for per-app window modes: run-app `--window MODE` (engine/src/main.cpp), the
manager's choice in the app's details (Core `AppWindowMode`,
`EngineCommands.App`, CLI `window ID MODE|reset`).

- **The display is the device.** A mode sizes the AndroDos display
  (`HostDisplayManager`), and the app's first window opens at the display's
  size as before (relayout gives a top-level window the whole display), so
  the app gets the size the Android way: `DisplayInfo` (logical size, the
  short and long sides as `smallest/largestNominalApp*`), the
  `Configuration` of `bindApplication` and the launch (orientation from the
  shape, `screenWidthDp`/`screenHeightDp`, `smallestScreenWidthDp`, and the
  screen layout's size class and long bit through the original
  `Configuration.resetScreenLayout`/`reduceScreenLayout`, as DisplayContent
  computes them), and later sizes through `IWindow.resized`/relayout
  (`HostActivityLauncher.windowConfiguration`, which now recomputes the
  screen layout the same way).
- **Modes.** phone: 412x915 dp, portrait; tablet: 1280x800 dp, landscape;
  regular: 1280x800 dp where Windows places a new window, at full size even
  on a smaller desktop (the window before modes; also what run-app does
  without `--window`); fullscreen: a borderless `WS_POPUP` window over the
  whole monitor (the display takes the monitor's pixel size; "Full screen"
  above says how to leave it). auto (the manager's default) is a phone, for apps are made for one:
  412x915 dp, or on its side (915x412 dp, mode `landscape` in the log) when
  the launcher activity is locked to landscape (`screenOrientation`
  landscape, sensorLandscape, userLandscape, reverseLandscape), and regular
  only for an app that declares itself for tablets alone
  (`FLAG_SUPPORTS_NORMAL_SCREENS` off, as the original PackageParser resolves
  `supports-screens`). Until beta 5 every app that was not phone-only opened
  1280x800 dp; the placements auto kept then (`mode=auto`) are not used any
  more, it now keeps them as `mode=automatic`.
- **Sizes.** dp x DPI / 96, rounded, the density's formula
  (`densityDpi` = 160 x DPI / 96), with the DPI of the monitor the window
  opens on. Phone, tablet and restored windows are kept inside that
  monitor's work area with their frame (`AdjustWindowRectExForDpi`) and a
  new one is centred in it; the engine says which
  (`ANDRODOS_WINDOW_MODE requested= mode= reason= size= windows_dpi=
  restored= clamped=`). The native plan is `HostDisplayManager.nativeWindowPlan`
  (framework_surface.cpp, registered with `MAKE_JNI_NATIVE_METHOD`).
- **The user's size.** A top-level window that the user (or another
  program) moved or resized, i.e. a `WM_WINDOWPOSCHANGED` the window thread
  did not cause itself, reports `ANDRODOS_WINDOW_PLACEMENT x= y= width=
  height= dpi=` (outer position, client size) when the move ends
  (`WM_EXITSIZEMOVE`) and when it closes, unless minimized, maximized or
  full screen. The engine reads the last report from the app's standard
  error and writes `DATA_ROOT/APP_ID/window-placement.txt`
  (`androdos-window-placement 1 mode=MODE x= y= width= height= dpi=`)
  outside the AppContainer; the app can read the folder but not write it.
  The next run in the same mode passes it to the app process
  (`ANDRODOS_WINDOW=MODE,X,Y,WIDTH,HEIGHT,DPI` in its Windows environment,
  read natively and checked again there; the app's own environment is the
  guest's, so Java never sees it): the
  window opens there, on that monitor if it is still connected, its size
  scaled to that monitor's DPI now and kept inside the work area. Another
  mode ignores it; the manager deletes it when the mode changes and for its
  "reset" control. Without `--window` nothing is kept.
- **Requested orientation.** `Activity.getRequestedOrientation` is answered
  as ActivityRecord answers it: the value the activity set with
  `setRequestedOrientation`, else its manifest's `screenOrientation`
  (`HostActivityClientController`; before, the AIDL default 0, landscape).
  The display does not rotate for it.
- **Proof** (`scripts/window-mode-windows-tests.py`, samples/art-window built
  by `scripts/window-fixture.py`): see the script's text; the runner's
  display is raised to its largest resolution for the session first.
- **Open**: a window moved to a monitor with another DPI keeps its dp size
  (the density path above); two monitors with different DPI are untested.
  Later activities of a run open where the user last left a window, at the
  display's size. A portrait-locked app in tablet mode is shown landscape
  (no rotation or letterboxing).

## A window's new size (December 2026)

An app draws for a new size some time after its window has it, and a surface
of its own (a SurfaceView: games, maps) later than its views. What showed in
between was stretched: the presenter's swap chain (ANGLE makes one that copies
its picture, with `DXGI_SCALING_STRETCH`) is scaled by the desktop onto
whatever client area the window has, with one factor for the width and another
for the height, until the next present. A window made smaller got no paint at
all, so it stayed so until the app's next frame. A surface's old frame was also
scaled to its view's new rectangle. Android's window manager holds a change of
size back until the app has drawn, for a limited time; here the desktop has
changed the window already, so the picture in it is held instead.

- **Rule.** A picture made for another size is shown with one factor for both
  directions, centred, black beside it (`art/windows/java/picture_fit.h`; host
  test `engine/tests/picture_fit_tests.cpp`). It is changed for the new one in
  one step.
- **At once.** `WM_SIZE` (`window_sized`, `framework_surface.cpp`) tells the
  app, paints, and waits until the presenter has presented, 100 ms at most
  (`AndroDosGpuWindowWait`, handling sent messages). The presenter fits a
  canvas of another size than the client area and, if Windows resized the
  window while it drew, draws again before it swaps. The GDI path fits with
  `StretchDIBits`.
- **Until the app has drawn** (`window_scene`): as long as everything the app
  shows still has its old shapes, that is shown, so what moves goes on moving.
  From the first frame of a new size on, the last whole picture is held until
  the window's frame and each of its surfaces are for the new size. Not longer
  than 1 second after the change: then what there is is shown, each part in
  proportion. An app that never draws again shows its old picture, fitted.
- **A surface** follows the size its queue asks for (`Follower`). Its first new
  buffers can still have the old picture in them, in a corner (a game that
  learns of the size after its buffers did). That cannot be seen from outside,
  so a surface counts as drawn from its third new frame, or after 150 ms with
  fewer; a game that takes longer is still seen drawing in a corner, in
  proportion. A producer that keeps a size of its own (a video, a game that set
  its buffers' size) is not waited for and is scaled to its view, as on Android.
- **One Surface, one window.** `ANativeWindow_fromSurface` gave a new pointer
  each time for the same Surface. Engines compare it when the surface has
  changed, took the window for a lost one, and made their EGL surface again at
  every resize. It is now the same pointer while anyone holds it, as on Android
  (apps for SDK 25 and older get a new Surface on a resize there as here).
- **Dragging an edge** of a window without surfaces of its own: its content
  stays where it is at its own size, white beside it, as before.
- **Input.** A point is mapped back through the fit; beside the picture nothing
  begins, and while a picture is held no press, hover or wheel begins. A press
  under way goes on to its end.
- **Log.** `ANDRODOS_WINDOW_FIT=WxH in WxH at=X,Y size=WxH by=gpu|gdi` for each
  new fit; `ANDRODOS_WINDOW_RESIZED=WxH from=WxH frame=WxH ms=N held=0|1
  by=drawn|limit` when a change is over.
- **Proof** (`resize` and `resize-gpu` in `scripts/window-mode-windows-tests.py`,
  `samples/art-window/SurfaceActivity.java`): an app that is late on purpose is
  maximised and restored; a square in its surface and one in its view must be
  square in every picture of the window, and exact at the new size.
- **Open.** Between the moment Windows changes the client area and the present
  `WM_SIZE` waits for, the desktop can compose the old picture stretched
  (expected for a refresh or two; not measured). Only another kind of swap chain (a flip model or
  DirectComposition one, which ANGLE does not make for these windows) would
  end that. A TextureView's last picture is scaled to its new size by HWUI, as
  on a device. A web page's own window keeps its old place until the app lays
  it out again. An app's answer to `surfaceRedrawNeeded` ("drawn for the new
  size", which Android's own wait uses) stays in the app's process and does not
  end the hold; it could replace the count of frames above.
  Vulkan has no driver here, so there is nothing to fit.
