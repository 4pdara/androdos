# Microphone, location and camera of the PC (beta 7 and 8)

Contract between the parts, written before them (22 December 2026). Nothing here
has run yet; each part records its own Windows evidence below when it has.

**Rules.** An app gets a device only after the Windows user said yes for that app
and that device. Everything is blocked until then, also when the question cannot
be shown. The AppContainer gets no device capability: the engine's own process,
outside it, opens the device and hands the app only samples, positions or
pictures. Every byte from the app is untrusted input to that process. Nothing is
sent anywhere by AndroDos and nothing is written to a file or a log (counts and
states only: no position, no sound, no picture). A device is open only while the
app uses it, and closes with the app.

**The decision** (`engine/src/device_access.h`). Kept by the engine in
`DATA_ROOT\APP_ID\device-access.txt`, which the app cannot write, one
`<device>=allowed|denied` line each; no line means the user was not asked. Each
device's broker calls `allowed()` before it opens the device and again whenever
the app starts using it, so a decision taken back in the manager holds from the
next use. The manager shows and changes the same file.

**The app's side.** One request line on the desktop pipe (`desktop_request.cpp`):
`device <microphone|location|camera> check|ask` -> `allowed | denied | unasked |
failed`. `HostDeviceAccess.java` wraps it (`check(device)`, `ask(device)`).
`HostPermissions` answers RECORD_AUDIO, ACCESS_FINE_LOCATION,
ACCESS_COARSE_LOCATION and CAMERA from it, only for an app that requests them in
its manifest; `HostPermissionRequest` asks. An app for API 22 or older has no
run-time request: the user is asked when it first uses the device.

**The parts.** Each device has its own files, its own broker class in the engine
(like FilePickBroker: own pipes or shared memory, own `ANDRODOS_<DEVICE>`
variable) and its own Java host service. A PC without the device answers as an
Android device without it. A test source (`ANDRODOS_<DEVICE>_TEST=1`, read by the
engine process only, never offered by the manager) gives a known tone, position
or picture, since hosted runners have no such hardware; it does not skip the
decision.

| Part | Engine | Windows API |
| --- | --- | --- |
| Decision, question, manager's switches | `device_access.cpp` | dialog as in `desktop_request.cpp` |
| Microphone | `microphone.cpp` | WASAPI capture |
| Location | `location.cpp` | Windows.Devices.Geolocation |
| Camera | `camera.cpp` | Media Foundation |
