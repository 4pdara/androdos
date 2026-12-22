# The PC's location for apps (beta 7)

Android's `location` service over Windows' location. The decision, the question
and the rules are in [DEVICE-ACCESS.md](DEVICE-ACCESS.md). Written 22 December
2026 without a Windows machine; see "Evidence".

## Parts

| Part | Where |
| --- | --- |
| Broker outside the AppContainer | `engine/src/location.{h,cpp}` |
| Records between the two processes | `engine/src/location_wire.h` (portable, `engine/tests/location_tests.cpp`) |
| Natives in the app's process | `art/windows/java/framework_location.cpp` |
| `ILocationManager` | `HostLocationManager.java`, `HostLocationSource.java` |
| Approximate positions | `HostLocationFudger.java`, from Android's LocationFudger |
| Gate | `scripts/location-windows-tests.py`, `samples/art-location` |

## The engine

- `run-app` makes two anonymous pipes for the app
  (`ANDRODOS_LOCATION=<commands>,<records>`, inherited handles). Commands are 16
  bytes (query, listen with an interval of 1 second to 24 hours and
  precise or not, stop), records 96 bytes (a state, or a position). Both sides
  check every field; the first bad command ends the service for that run. Only
  the newest command and the newest position are kept, so an app that sends many
  of them costs nothing.
- Nothing is opened before the first listen. `device_allowed` is read before
  the source opens and again before every position. A decision taken back closes
  it at the next position (`state=refused`).
- **Windows.** `Windows.Devices.Geolocation.Geolocator` through C++/WinRT from
  the Windows SDK, in an MTA thread of its own. The engine has no package
  identity, so it counts as a desktop app: Windows has one switch for all of
  them. Links `runtimeobject` and `oleaut32`; no new dependency.
  `RequestAccessAsync` runs at opening. Windows 11 24H2 may ask the user itself
  then, about the engine's program; that question is Windows' and comes after ours.
- **States.** `off`: location or desktop apps' access is turned off in Windows.
  `on`: it is not off, with or without a position yet. `unavailable`: Windows
  has no location service. A query without listening reads
  `AppCapability("location").CheckAccess()` and opens nothing.
- A PC that stands still may raise no event, so when no position came for the
  interval (at least 10 seconds) one is asked for with `GetGeopositionAsync`.
- `ANDRODOS_LOCATION_TEST` in the engine's own environment: `1` gives a
  fictitious point in the sea (33.512345 N, 32.487654 E, accuracy 25 m, each
  position 0.001 degrees north of the one before), `off` a PC with location
  turned off. It does not skip the decision, and the manager never sets it.

## The app

- Providers `passive`, `network`, `fused` and `gps`, all over the one source. A
  position carries the accuracy Windows gave. `gps` exists because many apps ask
  only for it; its properties say no satellites and that it needs the network,
  and `android.hardware.location.gps` is not among the features.
- No permission: SecurityException, and no enabled providers. Only
  `ACCESS_COARSE_LOCATION`: positions moved by a slow random offset and snapped to
  a grid of 2 km, accuracy at least 2000 m, without altitude, speed or bearing,
  at most every 10 minutes, and Windows is not asked for high accuracy.
- Listeners, PendingIntents, `getCurrentLocation` (null after 30 seconds, or at
  once while location is off), last known location, interval, distance, count and
  duration as in Android's LocationProviderManager. The last position lives in
  memory only and goes when location is turned off.
- `HostDeviceAccess.use` is called on the service's own thread before each
  listen, so an app for API 22 or older gets the question then.
- Turning location on or off in Windows: `onProviderEnabled/Disabled`,
  `MODE_CHANGED_ACTION`, `PROVIDERS_CHANGED_ACTION`. It is noticed while the
  app listens or asks. `Settings.Secure.LOCATION_MODE` is 3 or 0.
- Not there: satellites (status, NMEA and measurements are accepted and never
  come), a geocoder, geofences and proximity alerts (accepted, never fire),
  background location, mock providers (SecurityException).
- Runs without the broker (probes) answer as before: no provider, location off.

## No position in a record

The engine prints states, intervals and counts. `HostLog` replaces two decimal
numbers side by side with `(position)`, because intents such as `geo:` links
carry them; so does the line about unsupported pending intents. What an app
prints itself cannot be told apart: it is in the run's log, and a problem report
contains that log and says so to the user.

## microG and WebView

Read in microG 0.3.19's source, not run. microG runs in the app's process, so it
has the app's permission and the user's decision and nothing more. Its fused
provider asks our `gps` provider for high accuracy requests only; for the others
it uses its own network location, which needs Wi-Fi scans or cells that are not
there. An app that asks Google Play services for balanced accuracy may therefore
get nothing. Its `getLastLocation` also wants `ACCESS_BACKGROUND_LOCATION`, which
stays denied. microG keeps the last position in its own database in the app's data.

WebView pages get no location. The bridge denies the request, and WebView2 runs
inside the AppContainer without the location capability; positions would have to
be fed through the DevTools protocol after `onGeolocationPermissionsShowPrompt`.

## Evidence

On Linux: the record checks (also with ASan and UBSan); the broker built with
mingw against the real SDK headers and run under Wine with the test source and
with a stand-in for Windows' Geolocator; the Java service and the fixture's
activity on Robolectric's Android 16 with a stand-in for the engine.

Not shown yet: the MSVC build, anything on Windows. The gate's first run is the
evidence to wait for. Hosted runners may have no location, so a real position,
Windows' own question and updates while the PC stands still need a real PC.
