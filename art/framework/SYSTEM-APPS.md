# System apps (M4 groundwork)

Status: draft for merge, on branch `ccr-c55602af-jrd5ji-gmsbase`. Evidence:
RUN_EVIDENCE (`docs/validation/windows-system-apps-2026-12-20.json`).

Google Play services, GSF and the Play Store run on a phone as privileged
system apps, with permission files from the system image
(docs/GOOGLE-SERVICES.md). This step builds the platform parts they need,
with no Google binary: a fixture system app of our own and a client app
prove each part in CI.

## Use

```
AndroDos.Engine.exe run-app RUNTIME APK FRAMEWORK.jar SHA256 DATA_ROOT APP_ID --system-apps FOLDER MANIFEST_SHA256
```

`FOLDER` is laid out as the device's `/system`:

- `priv-app/<Name>/<apk>` (privileged) and `app/<Name>/<apk>`: one package
  per directory, a base APK with its splits if it has any;
- `etc/permissions/*.xml` (`privapp-permissions-*.xml` and other
  permission files), `etc/sysconfig/*.xml`, `etc/default-permissions/*.xml`;
- `system-apps.sha256`: `androdos-system-apps 1`, then one
  `file <sha256> <bytes> <path>` line per file.

The caller pins the manifest by its SHA-256, as the Framework is pinned.

## What happens

1. **Staging (engine, `engine/src/sandbox.cpp` `stage_system_apps`).** The
   manifest must have the pinned SHA-256. Its paths must have one of the forms
   above, plain names, each once. The folder must hold exactly the listed
   files and the manifest, with no link. Each file is copied read-only to the
   run's `/system` and hashed as it is copied. Any difference refuses the run
   before the app starts, for example `Changed system apps file: <path>`.
   The proof reports `system_app_files`.
2. **Install (app process, `HostSystemApps.install`).** For each directory
   of `/system/priv-app` and `/system/app` (except the WebView provider's,
   art/framework/WEBVIEW-HOST.md), `HostPackageInstaller.installSystem` runs
   the original checks used for split installs (art/framework/SPLIT-APK.md):
   `ApkLiteParseUtils.parseClusterPackageLite`, the required split types,
   `PackageParser.parsePackage(dir, PARSE_IS_SYSTEM_DIR)` and
   `PackageParser.collectCertificates`. Every APK's signature is verified.
   As PackageManagerService's scan does, the package gets:
   - `FLAG_SYSTEM`, and `PRIVATE_FLAG_PRIVILEGED` in `priv-app`;
   - a UID of its own (from 10500);
   - the data directory `/data/user/0/<package>`, created as installd
     creates it.

   The host prints `ANDRODOS_SYSTEM_PACKAGE_INSTALLED` for each package, or
   `ANDRODOS_SYSTEM_PACKAGE_REFUSED`. A refused package is skipped, as
   PackageManager skips one at boot.
3. **System configuration.** The original `SystemConfig.readPermissions`
   reads `/system/etc/sysconfig` and then `/system/etc/permissions`, as
   `readAllPermissionsFromXml` begins. It reads:
   - the `privapp-permissions` allowlist;
   - the features (PackageManager's `hasSystemFeature`);
   - `allow-in-power-save` (the `deviceidle` service, so
     `PowerManager.isIgnoringBatteryOptimizations`).
4. **Install-time permissions.** The platform's protection levels come from
   framework-res's manifest in framework.jar. They are read with the original
   `ApkAssets` XML parser, because the legacy `PackageParser` refuses that
   manifest's `internal` permissions. Each requested permission is decided
   with PermissionManagerServiceImpl's rules, written here from that
   system_server code:
   - normal: granted;
   - signature: granted when signed like the defining package;
   - privileged: granted to a privileged app only when its
     `privapp-permissions` entry allows it (platform permissions). Otherwise
     it is refused, as a production device refuses it
     (`ro.control_privapp_permissions=enforce`). The host prints
     `ANDRODOS_PRIVAPP_PERMISSION_REFUSED`;
   - preinstalled: granted to system apps.
5. **Default grants (when the app attaches).** The original
   `DefaultPermissionGrantPolicy` finds and parses
   `/system/etc/default-permissions`. Its parser keeps only system packages
   that support runtime permissions. Each listed dangerous permission that
   the package requests is then granted, as `grantRuntimePermissions` grants
   it.
6. **Other packages.**
   - An app gets the normal permissions that a system app defines, if it
     requests them, as an app gets GSF's `READ_GSERVICES`.
   - **Services.** It can bind to a system app's exported service. The
     original ActivityThread creates the service from the system app's own
     `LoadedApk` and `Application`. The service's binder reaches the app
     through `IServiceConnection` and is called with `Binder.transact`. As
     ActiveServices does, a service that is not exported, or whose
     permission the caller does not hold, is refused: bind returns -1, so
     the app gets a `SecurityException`.
   - **Providers.** It can query a system app's exported content provider.
     The host creates the provider once, on the main thread, from the
     package's `LoadedApk` and `Application`, as
     `ActivityThread.installProvider` creates one. To open it, the caller
     must hold the provider's read or write permission
     (`checkContentProviderPermission`).
   - PackageManager reports system apps as packages: application and
     package info (signatures included), service and provider info, services
     by explicit component or package, and providers by authority.

## Processes of their own (manifest version 2)

Google's packages keep services alive that serve every app, hold the
accounts, and must not share a process or a data folder with the apps that use
them. A folder whose manifest is version 2 gets that. Version 1 stays as
described above (the system app runs in the app's process; microG did until beta 14).

```
androdos-system-apps 2
package <name> <directory> <user> [persistent] [stays]
file <sha256> <bytes> <path>
```

One `package` line for each package directory, before the `file` lines.
`<user>` is the package's `android:sharedUserId`, or its own name: packages of
one Android user share a UID, a data folder's access and a process, as on a
phone (GmsCore and GSF do). Whoever writes the manifest decides nothing about
rights here: the process that loads a package refuses it when its manifest
names another package or user. `persistent` says that the hub starts the
user's process with the first app and does not wait for a first call; it is
for packages whose manifest has `android:persistent="true"`.

### Who runs what

| Process | Runs as | Holds |
| --- | --- | --- |
| hub: `AndroDos.Engine.exe system-host` | the Windows user | the pipes, the table of processes and object references; no Android code |
| one engine child per Android user of the system apps | its own AppContainer (`AndroDos.System.<user>`) and `DATA_ROOT\.system\<user>` | that user's packages: services, receivers, providers, activities, accounts |
| the app | its own AppContainer, as before | the app only |

The first app that is started with system apps starts the hub. The hub starts
a system process when something first calls it (and at once for a package that
is `android:persistent`), and ends them all 30 seconds after the last app. All
apps of one `DATA_ROOT` share one hub, so they see the same accounts.

**What isolates them.** A system app's data folder has an ACL for its own
AppContainer SID only, so neither an app nor another system user can open it.
No AppContainer can open the hub's named pipe (its DACL names only the Windows
user); only the engine's controllers can, and each passes its child two
anonymous pipes. All that crosses is Binder transactions, through the hub.
The hub and the system processes write only to `DATA_ROOT\.system` (`hub.log`
and each user's `process.log`); a system process's log stops at 16 MB.

### Apps that wake others

A push service is of use only when it runs while the app it has a message for is
closed. A package line that ends with `stays` asks for that:

- the hub does not end after the last app. It ends when its event is set,
  `Local\AndroDos.App.<hash of DATA_ROOT\.system>.close`, and the system processes
  with it. Whoever changes or removes the packages sets it first and waits until
  the event is gone (`PushBackground.StopAsync`);
- `AndroDos.Engine.exe system-start RUNTIME FRAMEWORK SHA256 DATA_ROOT SYSTEM_APPS
  SHA256` starts the hub by itself, and ends when it is up;
- a message that Google's push service gives an app (the broadcast
  `com.google.android.c2dm.intent.RECEIVE`, and no other), from a system process to
  an app that is closed and in the hub's list, makes the hub start the program in
  `DATA_ROOT\.system\launcher.txt` with the app's ID as the last argument, wait up
  to 90 seconds for the app to connect; then the broadcast is delivered. At most 50 messages of
  an app wait, and none longer than five minutes. The file is
  the manager's (`androdos-launcher 1`, the program's absolute path, one argument a
  line); no AppContainer can write there. An app that did not start twice is not
  started again until its user opens it.

The engine's `doctor` says `"wakes_apps":true`. The manager writes `stays` only for
microG and only by the user's choice (MICROG-HOST.md).

### Binder between processes

`Binder.transact` on a local object stays a Java call, as before. A binder of
another process is a `HostRemoteBinder` (an `IBinder` whose `transact` sends
the original Parcel's bytes). In a message, binders are a list beside the
bytes: (offset, owner process, object). The hub (`engine/src/binder_hub.cpp`,
portable C++ with its own unit tests) does what the kernel driver does:

- it **stamps the caller**: `Binder.getCallingUid()` and `getCallingPid()` in
  the called process come from the hub's table, never from the message;
- it **checks every reference**: a process can call, or pass on, only an
  object it was given. A guessed object number is refused. Each process is
  born with one reference, to the entry object of the system processes. An
  app never gets one to another app;
- a call back to a process that waits for an answer runs on the waiting
  thread; one-way calls to one object keep their order; a call to a process
  that ended is a `DeadObjectException`, and `linkToDeath` fires;
- it bounds what one process can make another hold: the size of a message, the
  calls that wait and the bytes in the queue.

A file descriptor in a call crosses as Windows handles. The sender makes a
handle for that message, with no more access than its descriptor has; the
engine, which runs outside both AppContainers, moves it into the receiver
(`DUPLICATE_CLOSE_SOURCE`) and writes the receiver's own number for it into the
message. Only an open file, shared memory and a pipe cross: with a folder, a
pseudo handle or any other kind of handle the call fails. A pipe's or a
socket pair's end goes over two Windows pipes that both processes read and
write; the read position of a file goes along, as on a device. At most 64 in a call.

### What the entry object does (`HostPeer`)

It stands for `system_server` between the two processes: bind, unbind, start
and stop a service, get a provider, deliver a broadcast, start an activity for
a result, and the account service. **All checks run in the process that owns
the component**, with the UID the hub stamped: `android:exported`, the
component's permission, a receiver's and a broadcast's permission. What the
caller's process says about itself decides nothing.

- **UIDs.** System users have 10500 and up, in the manifest's order. Apps have
  10600 and up; the hub keeps each app's in `DATA_ROOT\.system\uids.txt`.
- **Who the caller is.** Before an app runs, the hub copies its APKs,
  read-only, to `/data/app/<id>-<number>/` of the system processes (one copy,
  hard-linked between them; the same folder while the APKs are the same, the
  next number when they changed). They are never the app's own files: a system
  process keeps them mapped after the app closed, and Windows would not let the
  app's next run replace them. The original PackageParser
  reads the caller's manifest and signature there, so
  `getPackagesForUid`, `getPackageInfo(GET_SIGNING_CERTIFICATES)` and
  `checkPermission` in the system app are about the real APK.
- **Services.** The caller's `bindService` answers at once; the connection's
  `connected` comes from the service's process. When either side ends, the
  other is told.
- **Activities.** A system app's activity (a sign-in screen) runs in its own
  process, in a window of its own, and its result goes back to the activity
  that started it. A PendingIntent acts for the process that made it. On a
  device such a screen is in the task of the app that started it and goes with
  it: here it finishes when that app's process ends (`HostTask.gone`), as do
  the screens it started in turn, in any system app's process. Screens of other
  apps stay, and one that was covered comes back.
- **Receivers.** Explicit broadcasts reach a system app's manifest receivers;
  an implicit one reaches the receivers registered at run time in the
  processes that run. A system app reaches an app's receivers the same way,
  while the app is open; a pushed message can also start a closed one
  ("Apps that wake others").
- **Accounts.** The accounts of a type live in the process of the package
  whose authenticator serves it, in that package's private data. The
  AccountManager of every other process asks it. Passwords, user data and
  explicit account changes are only for packages signed like the authenticator.
  An app sees an account when the authenticator's package made it visible.
  A request ends with the process that made it: the authenticator is unbound,
  and what it still answers has no effect.
- **Native libraries** (`lib/x86_64`) of a system package lie beside its APK, in `/system/priv-app/<Name>/lib/x86_64`, as on a device. The engine
  unpacks them (`engine/src/apk_libraries.cpp`) when it makes the shared copy of the runtime, once for all processes, from the APK it has just
  checked against the manifest. So an app that runs a package's code (`createPackageContext`: Google's modules, microG's maps) finds them too.
- **Providers' callers.** `PermissionChecker` works (`permission_checker`,
  `HostPermissionChecker`), so a provider's own permission check on every call
  is about the UID the hub stamped.
- **Boot.** A system process gets one `BOOT_COMPLETED` each time it starts.
  Broadcasts that only the system may send are refused from anyone else.

### How it is proven

`samples/art-system-processes` holds four apps of ours, built and signed by
`scripts/system-app-processes-fixture.py`: an account authenticator with a
sign-in screen and a native library, a provider that shares its Android user,
a persistent push service in a process of its own, and an ordinary client. The
client binds and registers (by PendingIntent, as an FCM client does), gets its
token and message as broadcasts behind its own permission, signs in on the
authenticator's screen, gets a token that the native library made, opens a
screen that is not exported through its PendingIntent, and finds the service
again after its process ends. It also tries what must fail: an unexported
service, activity, receiver and provider, a write without the permission, a
forged `BOOT_COMPLETED`, another app's screen returned by an authenticator, and
the account's password, data and removal. `scripts/system-app-processes-windows-tests.py`
runs it on Windows in the system apps gate, with the refusals of a changed
file, a missing file and a manifest that names the wrong user. The same client
under another package name is the second app of the run with two.

Shown on Windows (windows-2022, gate run 51189014274, 22 December 2026): the
manager's import and its three refusals; every step and every refusal of the
client; the client, the accounts' process and the push process in three
AppContainers of their own; on the data of each system user no AppContainer in
the ACL but its own, and neither of theirs on the app's; the account still
there at the next start; the app opened again at once, and with another
signer, which the push service saw, all three on one hub; the hub ending 30
seconds after the last app; the engine's refusals before anything ran. That
run failed on one point: a sign-in screen stayed after its app was closed.
Screens and account requests that end with their app are the answer to that:
shown on windows-2022 and windows-2025 for one app (run 51198274522), where the
screen was gone at once in all three runs. That run's part with two apps failed
on the test itself, which wanted a window for the covered screen of the first
app; a covered screen has none ("Limits"). The test now requires that only the
last screen is in front, that the first one comes back when the second app is
closed, that a covered screen ends with its app, and that the other app's stays.

## Code a package unpacks for others

On a phone Google Play Services unpacks modules into its own data, `/data/user/0/com.google.android.gms/app_chimera/m`, readable by every app, and apps load
that code into their own process. Here (25 December 2026) each system package in a process of its own has such a folder, `app_chimera`:

- Its process writes it; every AndroDos app may read it (`set_published_acl`: the capability that also reads the shared runtime), and no other program's container.
- An app sees it at the same Android name (`ANDRODOS_SYSTEM_MODULES`, `guest_system_mount.hpp`). Nothing else of the package's data has a name in an app, nor a right to be read.
- A file made elsewhere in the package's data and moved into the folder keeps the rights it was made with, and an app cannot read it. A file made in the folder can be moved in it.
- Without the shared runtime (`ANDRODOS_SHARED_RUNTIME=0`) an app has no such capability and reads nothing there.

Check: `module`, `module_write`, `module_replace` and `module_beside` in `scripts/system-app-processes-windows-tests.py`. Passes on both servers (full gate [51773744955](https://github.com/4pdara/androdos/actions/runs/51773744955)).

## Limits (what real GMS still needs)

- **Version 1: one process.** The system app runs in the app's process and
  shares its UID; the provider's own per-call checks see the same UID, so only
  the open is checked. Version 2 is for packages that need more.
- **Version 2: one process per Android user.** Components of one user that name
  different processes (`android:process`) run in one, as they already do for
  an app.
- A socket of the network does not cross processes (a file, a pipe, a socket
  pair and `SharedMemory` do): the call fails with a `RemoteException`.
- An address (`content://`) can be given to another package only by the process whose provider it is, with an intent, a result or
  `grantUriPermission`; it ends with either process. Not passed on by the one who got it, not kept (`takePersistableUriPermission`), and not
  for AndroDos's own document, media and download providers, which every process has for itself.
- A closed app gets only pushed messages, and only from a package that `stays`.
- The screens one system process shows for several apps are one stack: only the
  last is visible, the others come back when it closes.
- The ActivityThread's context class loader is restored to the app's after
  a system app's code loads. `NetworkSecurityConfig` follows the last
  application loaded, as in a shared process on Android.
- The files are copied and hashed when the shared copy of the runtime is made
  (engine/SHARED-RUNTIME.md), not at each start. Until beta 15 every process also
  verified each system APK's signature over all its bytes, about half a second at each start
  of an app with microG (108 MB; 51583239823: first frame 330 ms after the VM without it, 825 ms
  with it). Since then it reads the certificates only, as Android does for its verified system partition.
- Android's own account chooser (`newChooseAccountIntent`, `HostAccountScreens`) runs in the
  authenticator's process, and an app hears `AuthenticatorException` when that process ends while it
  waits.
- A sign-in in two steps (`startAddAccountSession`, `finishSession`) goes on only while the
  accounts' process runs: what the authenticator said between them is kept there, and the app holds a name for it.
- Not there across processes: access dialogs,
  cancel listeners of another process's PendingIntent, and the chooser activity.
- **Not implemented yet for system apps:**
  - in version 1: activities and broadcast receivers;
  - restricted-permission and background-permission details of default
    grants;
  - updates of system apps;
  - partitions other than `/system`.
