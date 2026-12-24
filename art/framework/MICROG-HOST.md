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

## Limits

- **One copy per app.** An app and its system apps share one process and one
  AppContainer, so each app has its own microG data: nothing is shared between
  apps, and there is no account signed in for all of them.
- System apps' activities, manifest receivers and native libraries are not
  run yet (SYSTEM-APPS.md): no Google account sign-in screen, no push
  delivery, no microG maps.
- Which real apps start to work is not measured; user reports will tell.

## Test

`scripts/microg-windows-tests.py` (art-dex-windows "microG gate"): the
fixture `samples/art-microg` holds Google's own client library
(play-services-basement). Off: it answers SERVICE_INVALID and there is
nothing of microG in the run. On, with the pinned packages: it answers
SUCCESS, a microG service answers a Binder call, and every attestation
service is refused.
