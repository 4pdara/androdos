# Microphone, location, camera and Bluetooth of the PC

Contract between the parts, written before them (22 December 2026; Bluetooth
added on 23 December with [BLUETOOTH-HOST.md](BLUETOOTH-HOST.md)). Nothing here
has run yet; each part records its own Windows evidence below when it has.

**Rules.** An app gets a device only after the Windows user said yes for that app
and that device. Everything is blocked until then, also when the question cannot
be shown. The AppContainer gets no device capability: the engine's own process,
outside it, opens the device and hands the app only samples, positions or
pictures. Every byte from the app is untrusted input to that process. Nothing is
sent anywhere by AndroDos and nothing is written to a file or a log (counts and
states only: no position, no sound, no picture, no name or address of a device). A device is open only while the
app uses it, and closes with the app.

**The decision** (`engine/src/device_access.h`). Kept by the engine in
`DATA_ROOT\APP_ID\device-access.txt`, which the app cannot write, one
`<device>=allowed|denied` line each; no line means the user was not asked. Each
device's broker calls `allowed()` before it opens the device and again whenever
the app starts using it, and while it is open (the microphone and the camera once a
second, Bluetooth too, the location before every position), so a decision taken back in the manager
closes the device within about a second. The manager shows and changes the same file.

**The app's side.** One request line on the desktop pipe (`desktop_request.cpp`):
`device <microphone|location|camera|bluetooth> check|ask` -> `allowed | denied | unasked |
failed`. `HostDeviceAccess.java` wraps it (`check(device)`, `ask(device)`).
`HostPermissions` answers RECORD_AUDIO, ACCESS_FINE_LOCATION,
ACCESS_COARSE_LOCATION, CAMERA, BLUETOOTH_SCAN, BLUETOOTH_CONNECT and
BLUETOOTH_ADVERTISE from it, only for an app that requests them in
its manifest; `HostPermissionRequest` asks. An app for API 22 or older has no
run-time request: the user is asked when it first uses the device. The same holds
for Bluetooth in an app for API 30 or older.

**The parts.** Each device has its own files, its own broker class in the engine
(like FilePickBroker: own pipes or shared memory, own `ANDRODOS_<DEVICE>`
variable) and its own Java host service. A PC without the device answers as an
Android device without it. A test source (`ANDRODOS_<DEVICE>_TEST=1`, read by the
engine process only, never offered by the manager) gives a known tone, position
or picture, since hosted runners have no such hardware; it does not skip the
decision.

**Recording.** `MediaRecorder` and the encoders (CAMERA-HOST.md, "Recording
video") are in the app's process and open no device: the camera's pictures and the
microphone's sound reach them only through the two brokers, by the decisions above.
`setVideoSource` for the camera and `setAudioSource` ask for them first. The
file is the app's own, where the app writes it.

| Part | Engine | Windows API |
| --- | --- | --- |
| Decision, question, manager's switches | `device_access.cpp` | dialog as in `desktop_request.cpp` |
| Microphone | `microphone.cpp` | WASAPI capture |
| Location ([LOCATION-HOST.md](LOCATION-HOST.md)) | `location.cpp` | Windows.Devices.Geolocation |
| Camera | `camera.cpp` | Media Foundation |
| Bluetooth ([BLUETOOTH-HOST.md](BLUETOOTH-HOST.md)) | `bluetooth.cpp` | Windows.Devices.Bluetooth |

## The decision and the question, as built

- **File.** `microphone=...`, `location=...`, `camera=...`, `bluetooth=...` in this order, LF
  only, at most 256 bytes. Anything else in the file decides nothing (all
  unasked), so an engine from before Bluetooth asks about everything again; a file that cannot be read denies. The text is parsed and written in
  `device_decisions.cpp`, which builds and is tested without Windows
  (`engine/tests/desktop_tests.cpp`); `DeviceAccess.cs` is the manager's copy.
  Both open the file exclusively and wait up to half a second for each other.
- **Question.** Windows' own message box, shown by the engine's process: Yes,
  No, Cancel, No is the default, on top, right to left in Hebrew. The text and
  the buttons are in the language of AndroDos (`ANDRODOS_UI_LANGUAGE`: he, en or
  fr, from the manager), or of Windows when a manager does not give one. It names the
  device, the app's name and its package. The name comes from
  `DATA_ROOT\APP_ID\app-name.txt` (name, then package), which the manager writes
  before each launch; without it the data folder's name is shown. Control and
  direction characters are dropped. Yes is disabled for the first second, so a
  click meant for the app is not a Yes.
- **Answers.** Yes and No are kept and never asked about again; only the manager
  changes them. Cancel or closing the box denies this time and keeps nothing;
  after two of those for a device the app gets no more questions in that run.
  The log says `ANDRODOS_DEVICE_ACCESS device=<device>
  question=allowed|denied|dismissed|limited|not-kept` and never names the app.
- **A broker with its own thread** closes an open question with WM_CLOSE when
  the app ends, as `DesktopRequests::finish` does.
- **App.** `check` never waits for the user: while a question occupies the pipe
  the last answer holds. Answers are used for 250 ms, so a change in the
  manager is seen by a running app. `ask` waits and must not run on the main
  thread. A device's host service calls `HostDeviceAccess.use(permission, uid)`
  when the app starts using the device: false without the permission in the
  manifest or without the decision, and for an app for API 22 or older it asks.
- **Location.** One decision. An app that requests only the coarse permission
  holds only that one, and its positions must be coarse; the fine permission
  brings the coarse one. `ACCESS_BACKGROUND_LOCATION` stays denied.
- **Apps for API 22 or older** hold the permissions of their manifest from the
  start, as on Android. Until the user is asked the app op is allowed; after a
  No it is ignored, and the broker refuses in any case.
- **Manager.** The app's details have a row for each device: ask, allow, block,
  open to choice only for a device the app requests. `AndroDos.Cli device ID
  [microphone|location|camera|bluetooth allowed|denied|ask]` does the same.

## Off the screen

An app whose window is closed and that goes on (BACKGROUND-HOST.md), or whose
window is minimised (WINDOW-HOST.md, "Minimising"), has less than the user's Yes
gives. The engine decides it, where the devices are read (`device_usable`), and
sees for itself whether the app is off the screen (`in_background`: it hid the
app, or every window of the app is in the taskbar):

- the camera gives no pictures; the preview goes on when the app is back;
- the microphone and the location go on only when they were in use as the app
  left (a call, a recording, navigation). Once such a use ends, or if there was
  none, a new one is refused until the app is on the screen again. The microphone has
  three seconds of grace, for an app that closes and opens it between two parts.
- Bluetooth goes on as the user allowed it: a watch or a sensor that sends while its
  app is off the screen is what the background is for, and Android lets an app do so.

Since Android 9 an app that is not visible loses the camera and the microphone,
unless it runs a foreground service of that type. Here such a service changes
nothing: only the app could tell the engine of it, and the engine does not take
the app's word. So the microphone is kept for every use that had begun, and the
camera for none: a video call goes on with its sound. A window behind another
window is on the screen.

The permission itself stays held, as on Android, so the app is not told of a No
that the user never gave. An app whose location was refused so hears nothing
until it asks again with its window open.

## Tests

- `engine/tests/desktop_tests.cpp` (file and names), `tests/AndroDos.Tests`
  (the manager's file, requested devices), `scripts/windows-smoke.py` (CLI round
  trip, the rows in both themes).
- `scripts/apps-windows-tests.py`, third run of the app patterns fixture: the
  script answers the real boxes. Unasked: nothing held. Closed: not kept, may ask
  again. No: kept, not asked again. Yes: held, but not from a click in the first
  second. Taken back in the file while the app runs: seen without a restart.

These parts pass in the app patterns gate on both servers (full gate [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)).
