# Windows Hello for apps

An app with a lock asks Android whether its user is there (`BiometricPrompt`); here Windows Hello asks: a face, a finger or the
Windows PIN. **No Windows runner has Windows Hello: Windows' own box (`hello_windows.cpp`) has never been shown. The rest runs with
a made-up user in the location gate. It needs a PC with Windows Hello to be proven.**

## The parts

- **Engine** (`engine/src/hello.cpp`, `hello_windows.cpp`), outside the AppContainer: one channel per app, made by `hello open` on
  the desktop pipe. `state`, `verify <n> <title>`, `cancel <n>`, and one event with the answer of every question. Windows'
  `UserConsentVerifier`, asked through a window of the engine that shows nothing, where the app's window is.
- **Host** (`HostHello.java`, `HostAuthService.java`), behind the original `BiometricManager` and `BiometricPrompt`.

## What an app gets

| It asks | It hears |
| --- | --- |
| `canAuthenticate(BIOMETRIC_WEAK)`, also with `DEVICE_CREDENTIAL` | success when Windows Hello is set up; "none enrolled" when nobody set it up; no hardware when the PC has none or a policy forbids it |
| `canAuthenticate(BIOMETRIC_STRONG)` | no hardware |
| `canAuthenticate(DEVICE_CREDENTIAL)` | "none enrolled": there is no lock screen here |
| `authenticate` that accepts a weak biometric | Windows' box, then success, or the error of a user who closed it (10), of too many tries (7), of the app's own cancel (5) |
| `authenticate` with a key (`CryptoObject`), or strong only | error 12, no hardware |

**Why weak.** Windows says only yes or no. Nothing of it reaches AndroDos's keystore, which is software in the app's own process
(`KEYSTORE-HOST.md`), so no key can be bound to it. A strong (class 3) biometric promises exactly that. Apps that need one offer
their own password instead, as on a phone with a simple face unlock. Windows does not tell which way the user chose, and its PIN
cannot be taken out of the box: an app that accepts a biometric alone also accepts the Windows PIN.

## Rules

- Only the answer reaches the app: not who the user is, no picture, nothing of the face or finger. Nothing is kept or sent.
- The box names the app as AndroDos knows it, and below it the app's own title, on one line of at most 80 characters.
- One question at a time, and only while the app's window is on the screen. The app needs `USE_BIOMETRIC` (or `USE_FINGERPRINT`).
- The log holds the kind of answer only.

Not here: the old `FingerprintManager`, `KeyguardManager.createConfirmDeviceCredentialIntent`, the prompt's own button beside
Windows' Cancel (closing the box is "the user cancelled").

## Tests

`scripts/location-windows-tests.py`, runs `hello` (`ANDRODOS_HELLO_TEST`) and `hello-windows` (Windows' own answer), with
`samples/art-location/HelloActivity.java`.
