# The PC's Wi-Fi for apps

What an app that sets up a smart device needs: the name of the network the PC is on, the networks around it, and joining the
device's own network for a while. The app's network itself is `HostNetwork` (ACTIVITY-HOST.md); Bluetooth set-up is
`BLUETOOTH-HOST.md`. **No Windows runner has Wi-Fi: Windows' own part (`wifi_windows.cpp`) has never run. The rest runs with
made-up networks in the location gate. It needs a PC with Wi-Fi and a device to be proven.**

## The parts

- **Engine** (`engine/src/wifi.cpp`, `wifi_text.cpp`, `wifi_windows.cpp`), outside the AppContainer: one channel per app, made by
  `wifi open` on the desktop pipe. `state`, `scan`, `results`, `join …`, `joined`, `leave`; every request is parsed as untrusted.
  `wlanapi.dll` is loaded at the first question; without it, or without an adapter, the answer is `none`.
- **Host** (`HostWifi.java`, `HostWifiManager.java`, `HostConnectivityManager.java`).

## What an app gets

| Android | Here |
| --- | --- |
| `getConnectionInfo().getSSID()`, BSSID, signal | the PC's Wi-Fi network, while the user allows the app the location; else `<unknown ssid>`, as on Android |
| `startScan`, `getScanResults`, the broadcast and `ScanResultsCallback` | Windows' own scan; the same rule |
| `requestNetwork` with a `WifiNetworkSpecifier` (API 29+): a name, its beginning or end, an address; open, WPA2 or WPA3 | the engine finds the strongest network that fits, asks the user by its name, connects the PC, and gives `onAvailable`; `onUnavailable` for no, none, or a wrong passphrase; `onLost` when the PC is no longer on it |
| `addNetwork` and `enableNetwork` (apps for API 28 and older) | the same question; `disconnect`, `removeNetwork` and `disableNetwork` go back |
| `ACTION_WIFI_SETTINGS`, the Wi-Fi panel | the user is asked, then Windows' list of networks opens |

Not here: suggestions, hotspots, Wi-Fi Direct, Wi-Fi Aware, enterprise networks and WEP, a second network at the same time.

## Rules

- **The PC is connected only after the user's Yes**, every time; the first second of the question takes no Yes. After three times
  No or closed, the app is not asked for again in this run.
- **It goes back.** When the app no longer asks for the network, or ends, the PC connects to the network it was on before, unless its
  user chose another one meanwhile. Windows gets a temporary profile and keeps neither the network nor its passphrase. If the
  engine itself is killed, Windows stays on the device's network until it or its user chooses another.
- **Names of networks tell where the PC is.** An app gets them only with the location allowed; the question about a network shows its
  name to the user, not to the app. No name and no passphrase is written to a log.
- Windows 11 24H2 and later gives desktop programs networks only while its own location setting is on. When it is off, the answer is
  `blocked`: empty lists, and a network cannot be looked for.

## The home network

An app with network access (Android's INTERNET) also gets the `privateNetworkClientServer` capability, so it reaches a lamp, a
television or a printer at home as on Android. With `internetClient` alone Windows lets an AppContainer reach only the internet, once
the user called the network a private one.

## Tests

`engine/tests/wifi_tests.cpp`: requests, lines, profiles, announcements (hostile ones too). `scripts/location-windows-tests.py`, runs `wifi` and
`wifi-denied`, with `samples/art-location/WifiActivity.java` and `ANDRODOS_WIFI_TEST=1`.
