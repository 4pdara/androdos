# The PC's Bluetooth for apps

Contract, written before the code (23 December 2026) and kept with it; what was
checked and what was not is under "Evidence". An app that talks to a
Bluetooth Low Energy device (watch, sensor, scale, mesh radio) or to a classic one
(headphones, printer, serial adapter) does so through Windows' own Bluetooth. The decision, the question and the rules are in
[DEVICE-ACCESS.md](DEVICE-ACCESS.md); the fourth device there is `bluetooth`.

## What there is to build on

The original client side of Android 16's Bluetooth module (`android.bluetooth.*`,
package `android.bluetooth.le`, with the AIDL stubs) is in the framework jar
already: `BluetoothManager`, `BluetoothAdapter`, `BluetoothGatt`,
`BluetoothLeScanner`, `ScanFilter`, `ScanRecord`. Nothing had to be added to the
build. The module's service (`com.android.bluetooth`, its native stack) is not
there and is not wanted: the host answers its interfaces, as it does for the camera.

| Interface | Reached through | Host |
| --- | --- | --- |
| `IBluetoothManager` | service `bluetooth_manager` | `HostBluetooth.java` |
| `IBluetooth` | `registerAdapter` | `HostBluetoothAdapter.java` |
| `IBluetoothScan` | `getBluetoothScan` | `HostBluetoothScan.java` |
| `IBluetoothGatt` | `getBluetoothGatt` | `HostBluetoothGatt.java` |
| `IBluetoothSocketManager` | `getSocketManager` | `HostBluetoothSockets.java` |
| `IBluetoothA2dp`, `IBluetoothHeadset` | `getProfile` | `HostBluetoothAudio.java` |
| `IBluetoothAdvertise` | | absent: advertising fails |

## Parts

| Part | Where |
| --- | --- |
| Frames between the two processes | `engine/src/bluetooth_wire.h` (portable) |
| Broker: queues, limits, the decision | `engine/src/bluetooth_session.{h,cpp}` (portable) |
| One classic socket in the broker | `engine/src/bluetooth_socket.{h,cpp}` (portable) |
| Its pipes and threads' end | `engine/src/bluetooth.{h,cpp}` |
| What a radio is to the broker | `engine/src/bluetooth_radio.h` (portable) |
| Windows' Bluetooth | `engine/src/bluetooth_windows.{h,cpp}` (C++/WinRT) |
| Classic sockets in Windows | `engine/src/bluetooth_rfcomm.{h,cpp}` (Winsock, `AF_BTH`) |
| A classic device's service records | `engine/src/bluetooth_sdp.h` (portable) |
| Which headphones play | `engine/src/bluetooth_audio.{h,cpp}` (Windows' audio endpoints) |
| The boxes about pairing and turning on | `engine/src/bluetooth_ask.{h,cpp}` |
| The simulated device | `engine/src/bluetooth_simulated.cpp` (portable) |
| Natives in the app's process | `art/windows/java/framework_bluetooth.cpp`, `HostBluetoothSource.java` |
| Tests of the portable parts | `engine/tests/bluetooth_tests.cpp` |
| Gate | `scripts/bluetooth-windows-tests.py`, `samples/art-bluetooth` |

## The wire

Two anonymous pipes, `ANDRODOS_BLUETOOTH=<commands>,<events>` (inherited
handles). A frame is 16 bytes, little-endian: magic `ABT1`, verb, id, size of the
payload. The id is the number of a connection or of a socket (1 to 2^31-1, counted
apart), 0 for the adapter. A
command's payload is at most 600 bytes, an event's 64 KiB. Both sides check every
field; the first command that is not as written ends the service for that run
and closes everything. The engine then closes its ends of both pipes, so the app
finds Bluetooth turned off and nothing in it waits.

| Command | Payload | Answer |
| --- | --- | --- |
| query | | state |
| scan | active, extended | adverts, then scan ended |
| stop scan | | scan ended |
| bonded | | bonded list |
| pair | address, type | bond (bonding, then bonded or none) |
| turn on | | turned on |
| connect | address, type, direct | connected or disconnected |
| disconnect | | disconnected |
| discover | | services |
| read | handle, characteristic or descriptor, authenticate | read |
| write | the same, type, up to 512 bytes | written |
| notify | handle, on | notified, for each value |
| look | | found, for each device, then look ended |
| stop looking | | look ended |
| details | address, type, whether to ask the device | details: class, UUIDs of its services |
| audio | | audio list, and again at every change |
| open socket | address, secure, channel or service UUID | opened or closed |
| socket write | 1 to 512 bytes | taken, how many bytes |
| socket more | how many bytes the app took | |
| close socket | | closed |

The type `3` of an address says that the device is meant as a classic one.

Also without a command: socket data, state, bond, disconnected, MTU, services changed.

**Limits.** 16 commands wait for the adapter and 64 for each connection; then the
app's writes wait, not the engine. 8 connections. One scan (the app's side shares
it among its scanners) and one search for classic devices. 8 sockets, counted
apart; each has at most 64 KiB on their way in each direction. The engine reads from
the device only what the app said it has room for, and an app that writes more than
was taken loses the socket. When the app does not read, adverts are dropped after 256
frames; at 4 MiB the service ends. A connection attempt that is direct ends after
30 seconds, as on Android.

**The decision** is read before every scan, connection, pairing and list, and
once a second while a scan, a search, a connection or a socket is open. Taken back: the
scan and the search end, every connection and socket closes, and the state says `refused`. The state of the radio
(there, on) needs no decision; nothing else is told without one.

## Permissions

- Android 12 (target 31) and later: `BLUETOOTH_SCAN`, `BLUETOOTH_CONNECT` and
  `BLUETOOTH_ADVERTISE`, when in the manifest, are the Windows user's one decision
  about Bluetooth. Without the one a call needs: SecurityException.
- Before: `BLUETOOTH` and `BLUETOOTH_ADMIN` are given at installation, so the user
  is asked when the app first scans, connects, pairs or lists. Until then the
  adapter answers and nothing is found. The three new ones follow them, as
  Android's split permissions do.
- Scan results also need the location permission, as on Android, unless the app
  targets 31 or later and says `neverForLocation` for `BLUETOOTH_SCAN`. Approximate
  is enough below target 29. The PC's location switch is not looked at.
- What ends something (`BluetoothGatt.disconnect()` and `close()`, `stopScan`) needs
  no permission. On a phone taking one back ends the app; here the app goes on, and
  `BluetoothGatt` closes itself when the connection does.
- On a PC without Bluetooth nobody is asked: a request is denied, the
  features are absent and `BluetoothAdapter.getDefaultAdapter()` is null. A decision
  the user made before stays, as on a phone.

## What an app gets

- **State.** `FEATURE_BLUETOOTH` only when Windows has a radio that does classic
  Bluetooth, `FEATURE_BLUETOOTH_LE` only when it can be a Low Energy central. On, off and turning in Windows'
  settings: `ACTION_STATE_CHANGED`. `ACTION_REQUEST_ENABLE` and, below target 33,
  `enable()` ask the user in a box of the engine, then turn Windows' radio on.
  `disable()` returns false. The adapter's name is `AndroDos` and its address
  `02:00:00:00:00:00`: an app does not learn the PC's.
- **Scan.** Active, with filters (the original `ScanFilter.matches`), all three
  callback types, batches (`setReportDelay`) and PendingIntents. An
  advertisement and its scan response come together, as on Android.
- **Bonded devices.** What is paired in Windows, Low Energy and classic.
- **GATT client.** Connect (also `autoConnect`), discover, read, write (with and
  without response), descriptors, notifications and indications, MTU, disconnect.
  Handles are Windows' attribute handles.
- **Search for classic devices.** `startDiscovery` for about 12 seconds, with
  `ACTION_DISCOVERY_STARTED`, `ACTION_FOUND` (device, class, name, strength when Windows
  says it) and `ACTION_DISCOVERY_FINISHED`; `cancelDiscovery`. The same permissions as a scan.
- **Classic devices.** Class and UUIDs of a paired device as Windows remembers them;
  `fetchUuidsWithSdp` asks the device, then `ACTION_UUID`.
- **RFCOMM sockets.** `createRfcommSocketToServiceRecord` and the insecure one. The app's
  end is one of a pair of local sockets, a file descriptor as in Android, so
  streams, `available()`, a close from another thread and the messages of the exceptions
  are the original `BluetoothSocket`'s. A secure socket pairs first when needed. There is
  no timeout but Windows' own for the connection, as on Android none for a read. What
  was written before `close()` still goes out, for up to 3 seconds. No server
  sockets: `listenUsing...` throws IOException. L2CAP: the same.
- **Pairing.** `createBond`, a secure socket, or a read or write that needs it. The
  engine shows the user a box with the device's name: confirm, compare a number, or type the
  device's code (a custom pairing in Windows' terms). See "Pairing windows".
  `removeBond` returns false: the user removes a device in Windows.

## Sound

Apps for headphones ask A2DP or HEADSET which device is connected before they open
a socket to it. Windows has an audio endpoint for each of the two profiles of a
paired device, active only while it is connected for it. What the endpoint hangs on
names the profile (`BTHENUM\{0000110b…` is A2DP, `BTHHFENUM` hands-free), and it shares
its container id with the paired device. So `getConnectedDevices`,
`getConnectionState`, `getProfileConnectionState` and the profiles'
`ACTION_CONNECTION_STATE_CHANGED` say what Windows says. An endpoint that is not recognised
is not told: an app may then see no device though one plays, never the
other way round. Not told, since Windows does not say it to the engine or it is not asked: whether the
device plays now, its codec, its battery, whether it is the active one, connecting and disconnecting
in between. An app cannot connect or disconnect a profile. LE Audio and hearing aids: no proxy.

## Pairing windows

Microsoft lists `DeviceInformationPairing.PairAsync` as not supported in desktop
programs ([WinRT APIs in desktop apps](https://learn.microsoft.com/en-us/windows/apps/desktop/modernize/winrt-api-desktop-app-support)),
so the engine cannot leave a pairing to it, and uses the custom pairing, which is
not on that list. The page about [pairing](https://learn.microsoft.com/en-us/windows/apps/develop/devices-sensors/pair-devices)
also says that on Windows desktop a system dialog always asks for the user's consent
when a pairing is going to happen. So the user may see Windows' question as well as the engine's
box; only a real PC shows which. A secure socket is never left to Windows' own
passkey window: the engine pairs before it.

## What Windows cannot do

- MTU: Windows agrees on it by itself. `requestMtu` answers with what there is.
- RSSI of a connection: the last advertisement's, when it is less than 10 seconds
  old; otherwise the read fails.
- Connection priority, PHY: accepted, no effect.
- A reliable write (`beginReliableWrite`) is sent as single writes, one by one, when
  it is executed. Signed writes fail.
- `HID`, and other services Windows keeps for itself: listed without characteristics.
- A device that is connected in Windows stays connected there when the app
  disconnects; without other users Windows ends the link some seconds later.
- A classic device's channel is not told before the connection; `createRfcommSocket(int)`,
  which apps reach by reflection, connects to the channel it is given.
- Below Windows 10 2004: no address type and no extended advertisements.

Not there: server sockets, advertising, a GATT server, L2CAP, periodic
advertising, and control of the audio profiles.

## No device in a record

The engine prints states and counts: no name, no address, no value.
`HostLog` replaces a Bluetooth address with `(address)`, and the app's side of the
framework's own log lines the same. What an app prints itself cannot be told apart.

## The simulated device

`ANDRODOS_BLUETOOTH_TEST` in the engine's own environment replaces Windows' radio:
`1` on, `off` turned off, `none` no radio. The manager never sets or offers it, an
app cannot, and the user's decision counts as always; only the boxes about pairing
and turning on are answered Yes. "AndroDos test" advertises, connects and has a
service `a9d05100-0000-4000-8000-00616e64726f` with

| Characteristic | |
| --- | --- |
| `a9d05101-…` | readable: "readable" |
| `a9d05102-…` | writable and readable, with a description; "bye" makes the device go away, "again" makes it say that its services changed |
| `a9d05103-…` | notifies and indicates: 1, 2, 3… every 100 ms |
| `a9d05104-…` | readable when paired: "secret" |

"AndroDos beacon" only advertises.

"AndroDos echo" is classic: headphones that are found by a search, connected for A2DP
and HEADSET once paired, with two services. `a9d05120-…` (channel 5) sends back what
it gets, keeps 16 KiB and closes the socket when it gets "bye" by itself; `a9d05121-…`
never answers a connection.

## Evidence

On Linux (23 December 2026):
- the wire, the broker's session and sockets, the reading of service records and
  the simulated devices with g++, also with ASan, UBSan and TSan;
- the engine's Windows parts only through a compiler's syntax check against the
  C++/WinRT headers, `sandbox.cpp` included; so are Winsock's sockets and the audio endpoints;
- the whole path under Wine, without an AppContainer: this framework, the host
  classes and the natives in the app's process, the fixture, and the broker built
  with mingw around it, with the simulated devices, Low Energy and classic. All runs of the gate but
  `windows` gave the reports the gate expects.

On Windows (windows-2022 and windows-2025, runs 51414713592 and 51428392661), Low Energy
inside the AppContainer, before the classic part was merged: every run with the
simulated device gave the expected reports, and `windows` found no radio, as it is
there. The gate still failed: it expected the permission to be missing in `windows`,
though that run starts with the user's Yes in the file. That expectation was corrected.

Not shown yet: the classic part on Windows (the gate's next run). Hosted runners have no Bluetooth
radio, so Windows' own Bluetooth and the boxes about pairing need a real PC and a
real device: finding it, connecting, services, values, notifications, pairing,
turning on and off, and a device that goes out of reach. For a classic device: that a
search finds it with its class and name, its services, a secure and an insecure
socket, whether Windows shows a pairing question of its own, and that paired headphones
are told as connected while they are and not while they are not. The names of
the audio endpoints' drivers, the shared container id and the strength of the signal
are from how Windows is known to work, not from a page of Microsoft's that promises them.
