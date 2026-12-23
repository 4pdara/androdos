# The PC's Bluetooth for apps

Contract, written before the code (23 December 2026). An app that talks to a
Bluetooth Low Energy device (watch, sensor, scale, mesh radio) does so through
Windows' own Bluetooth. The decision, the question and the rules are in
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
| `IBluetoothA2dp`, `IBluetoothHeadset` | `getProfile` | nothing is connected |
| `IBluetoothAdvertise`, `IBluetoothSocketManager` | | absent: advertising fails, a socket's `connect` throws IOException |

## Parts

| Part | Where |
| --- | --- |
| Frames between the two processes | `engine/src/bluetooth_wire.h` (portable) |
| Broker: queues, limits, the decision | `engine/src/bluetooth_session.{h,cpp}` (portable) |
| Its pipes and threads' end | `engine/src/bluetooth.{h,cpp}` |
| Windows' Bluetooth | `engine/src/bluetooth_windows.cpp` (C++/WinRT) |
| The simulated device | `engine/src/bluetooth_simulated.cpp` (portable) |
| Natives in the app's process | `art/windows/java/framework_bluetooth.cpp`, `HostBluetoothSource.java` |
| Gate | `scripts/bluetooth-windows-tests.py`, `samples/art-bluetooth` |

## The wire

Two anonymous pipes, `ANDRODOS_BLUETOOTH=<commands>,<events>` (inherited
handles). A frame is 16 bytes, little-endian: magic `ABT1`, verb, id, size of the
payload. The id is the connection's number (1 to 2^31-1), 0 for the adapter. A
command's payload is at most 600 bytes, an event's 64 KiB. Both sides check every
field; the first command that is not as written ends the service for that run
and closes everything.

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

Also without a command: state, bond, disconnected, MTU, services changed.

**Limits.** 16 commands wait for the adapter and 64 for each connection; then the
app's writes wait, not the engine. 8 connections. One scan (the app's side shares
it among its scanners). When the app does not read, adverts are dropped after 256
frames; at 4 MiB the service ends. A connection attempt that is direct ends after
30 seconds, as on Android.

**The decision** is read before every scan, connection, pairing and list, and
once a second while a scan or a connection is open. Taken back: the scan ends,
every connection closes, and the state says `refused`. The state of the radio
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
- On a PC without Bluetooth nobody is asked: the permission is denied, the
  features are absent and `BluetoothAdapter.getDefaultAdapter()` is null.

## What an app gets

- **State.** `FEATURE_BLUETOOTH` and `FEATURE_BLUETOOTH_LE` only when Windows has a
  radio (the latter only when it can be a central). On, off and turning in Windows'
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
- **Pairing.** `createBond`, or a read or write that needs it. The engine shows the
  user a box with the device's name: confirm, compare a number, or type the
  device's code. `removeBond` returns false: the user removes a device in Windows.

## What Windows cannot do

- MTU: Windows agrees on it by itself. `requestMtu` answers with what there is.
- RSSI of a connection: the last advertisement's, when it is less than 10 seconds
  old; otherwise the read fails.
- Connection priority, PHY: accepted, no effect.
- `HID`, and other services Windows keeps for itself: listed without characteristics.
- A device that is connected in Windows stays connected there when the app
  disconnects; without other users Windows ends the link some seconds later.
- Below Windows 10 2004: no address type and no extended advertisements.

Not in this milestone: classic Bluetooth (discovery, RFCOMM), advertising, a GATT
server, L2CAP, periodic advertising, the audio profiles.

## No device in a record

The engine prints states and counts: no name, no address, no value.
`HostLog` replaces a Bluetooth address with `(address)`, and the app's side of the
framework's own log lines the same. What an app prints itself cannot be told apart.
