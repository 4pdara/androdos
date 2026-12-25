# microG (opt-in)

microG (microg.org, Apache License 2.0) is an independent open source
stand-in for part of Google Play services. The owner asked for it as an
option the user turns on (21 December 2026). It is off by default: then
nothing is downloaded and the engine gets no microG argument. AndroDos does
not contain or redistribute it.

## What the user gets, and does not

- **Turned on** (Settings, "שירותי Google"), after a dialog that says what it
  is: the manager downloads microG 0.3.19's two packages from microG's own
  repository (its GitHub release if that is down), checks size, SHA-256 and
  microG's signing key (`src/AndroDos.Core/MicroG.cs`), and keeps them in
  `%LOCALAPPDATA%\AndroDos\microg`. Every app opened from then on is run with
  `--system-apps FOLDER MANIFEST_SHA256` (SYSTEM-APPS.md); the engine checks
  every byte again. Turned off: the files are deleted.
- **No attestation today.** microG has services that answer SafetyNet and
  Play Integrity requests by running Google's DroidGuard. The engine removes
  all four (SafetyNet, DroidGuard, Play Integrity, express integrity) from the
  packages at install (`HostMicroG.prepare`), so nothing can bind to them. Apps
  that need a verdict (banks, Google Wallet) are told there is none.
- **The certificate.** Google's client library, inside apps, accepts
  `com.google.android.gms` only with Google's certificate. As the Android
  systems microG supports do, `PackageManager` answers apps with the
  certificate microG states in its manifest (`fake-signature`), only for these
  two packages, only when they are really signed by microG's key, and only
  while the user has microG on (`HostMicroG.present`). The dialog says so. The
  engine's own decisions (install, permissions) use the real certificate.

## Google account and push

microG runs in a process and an AppContainer of its own, for all the apps of
the user (SYSTEM-APPS.md "Processes of their own"): one account, one
registration, one connection. What it stores is in `DATA_ROOT\.system`. Data
of the versions before (a copy inside each app) is not read any more and goes
with the app.

- **Two agreements.** Turning microG on downloads and runs it; it registers
  nothing. The second switch, "חשבון Google והתראות", lets it register this
  computer with Google, which an account and push need. The manager writes the
  choice into microG's own settings file, `etc/microg.xml` of the folder
  (`checkin_enable_service`, `gcm_enable_mcs_service`), beside
  `device_profile=native`: microG states the device as it is, AndroDos. The
  choice changes only while no app runs, because microG's process works with
  the settings it started with. Turning it off deletes the accounts and the
  registration from the computer.
- **What microG sends** is not changed. Its registration also holds phone
  details that it makes up (a device number, a Wi-Fi address, an operator); the
  agreement and the privacy policy say so.
- **Before the agreement** Google would refuse a sign-in only after the
  password. So an app that adds an account is refused at once, after its window
  said for seven seconds where to turn it on (`HostAccounts.addAccount`,
  `HostAccountManager.Added`).
- **Time limits.** microG sets none: `HostMicroGNetwork` gives its requests 20
  seconds to connect and 45 to be answered.
- **Several accounts.** An app that asks for "the account" of several gets
  Android's chooser, in microG's process (`HostAccountScreens`).

- **Closed apps.** Without more, microG runs only beside apps, so a message comes
  only while some app runs. The third switch, "התראות גם כשהאפליקציות סגורות" (off
  by default, an agreement of its own, only with an account), keeps microG running
  and lets it start the app a message is for (SYSTEM-APPS.md, "Apps that wake
  others"; BACKGROUND-HOST.md, "Woken by a message"). AndroDos then starts with
  Windows by one value of the user's `Run` key, `"...\AndroDos.exe" --root "ROOT"
  --background`: no window, only microG. Windows' own list of startup apps can turn
  that off; microG then starts when AndroDos is opened. The value goes with the
  choice, and with the uninstaller; Setup ends microG (`--end-background`) before
  it changes the files.

## Limits

- microG's maps: an app that shows a Google map runs microG's map code, with a native library, in its own process. Until beta 15 that library
  lay in the data of microG's process, which an app cannot open. The engine now unpacks the libraries of system apps once, beside their APKs in the
  copy of `/system` that all processes read. The microG gate opens such a map; passed on Windows Server 2022 and 2025 on 24 December 2026
  ([51625664250](https://github.com/4pdara/androdos/actions/runs/51625664250)): streets, names and the app's marker are drawn. It draws with OpenGL (ANGLE). The map's own pictures
  come from microG's map service, not from Google.
- microG's font provider names `Roboto-Regular.ttf`, which our `/system` does
  not have: an app that asks for a Google font gets its own fallback.
- Which real apps start to work is not measured; user reports will tell.

## Test

`scripts/microg-windows-tests.py` (art-dex-windows "microG gate"): the
fixture `samples/art-microg` holds Google's own client library
(play-services-basement). Off: it answers SERVICE_INVALID and there is
nothing of microG in the run. On, with the pinned packages: it answers
SUCCESS, a microG service answers a Binder call, and every attestation
service is refused. Shared, as the manager has it: the same from microG's own
process, its settings screen, the refusal of an account before the agreement,
and Google's sign-in page in microG's screen. Nobody signs in there: a real
account can be tried only by a person.
