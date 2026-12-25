# Apps that install others

A store that runs in AndroDos (F-Droid, Aurora Store) downloads an app and asks the system to install it. The files go to AndroDos,
which shows its own installation screen; its user decides there, as for any file.

## The way

1. The app makes a session (`PackageInstaller`), writes APKs into it and commits it. The host (`HostInstallSessions.java`) asks the
   engine for each file, and the app writes to it directly.
2. The engine (`engine/src/install.cpp`, `install open` on the desktop pipe) keeps the files in `DATA_ROOT\APP_ID\installs\N`,
   outside what the app can open. After the commit nobody can write to them; a file the app still has open refuses the commit, as
   on Android.
3. The app hears "the user has to act" with an intent. Starting it makes the engine start
   `AndroDos.exe --root ROOT --install-from APP_ID N` (the command is in `DATA_ROOT\APP_ID\installer.txt`, which AndroDos writes at
   every start of an app). Several APKs become one bundle (`AppInstalls.cs`), and the open AndroDos gets the file like one that was
   opened from Windows.
4. The installation screen says which app asks. Signature, warnings about another signer, parts for this PC: all as for any file.
5. The answer is `result.txt` beside the files; the engine tells the app, which gets Android's own status: installed (0), cancelled
   (3), refused (4). The files go, and the app's window comes back to the front.

The older way, `ACTION_VIEW` or `ACTION_INSTALL_PACKAGE` with an APK's address, ends on the same screen; the app hears nothing more.

## A store that belongs to the system

Google Play runs in a process of its own (SYSTEM-APPS.md) and holds `INSTALL_PACKAGES`: on Android it installs without a question of the system's, so
it does not wait for "the user has to act". Here (25 December 2026):

- Its sessions go the same way as an app's, from `DATA_ROOT\.system\USER\installs\N`; AndroDos writes `installer.txt` there for the users of Google's packages, and
  the engine starts `--install-from system:USER N`.
- The commit itself brings AndroDos's installation screen ("Google Play" asks), and the store hears only the end: installed, cancelled or refused.
- The permission counts only when the package's own permission file allows it, as on a device. microG's process gets no `installer.txt`: it installs nothing.

Check: `store_install` in `scripts/system-app-processes-windows-tests.py`, with the push fixture as the store: installed, cancelled, refused and not allowed. Passes on both servers (full gate [51773744955](https://github.com/4pdara/androdos/actions/runs/51773744955)). With Google Play itself it needs Google's files
(docs/GOOGLE-SERVICES.md). It does not see the apps that are installed (below), so it may offer to install them again.

## Rules

- Nothing is installed without the user's click in AndroDos, also not an update.
- The app needs `REQUEST_INSTALL_PACKAGES`, as on Android 8 and later. `canRequestPackageInstalls` then says yes: there is no second
  permission to give, because every app is asked about.
- Where nothing can install (the engine used without AndroDos) a new session is refused: "User restriction prevents installing".
- `getInstallSourceInfo` stays as it was: no app is said to come from a store.

Not here yet: the store sees only itself and the system apps, so it does not show what it installed as installed and does not offer
updates of it; removing apps; sessions that add a part to an installed app; several packages in one session; sessions that go on
after the store was closed (AndroDos still shows what it already got).

## Tests

`scripts/location-windows-tests.py`, runs `install` and `install-none`, with `samples/art-location/StoreActivity.java` and
`scripts/install-answer.py` in AndroDos's place. `tests/AndroDos.Tests`: the request, its bundle, its answer. The screen:
`install, another signer, asked by an app` in the accessibility pictures. The whole way with the installed
AndroDos.exe is a step of `scripts/combined-setup-windows-test.py` (`installed_by_an_app`, from the first gate whose bundle holds
`store-fixture.apk`): the fixture offers five real APKs, the installation screen says which app asks, the user agrees there, the
app hears it. Passes on both servers ([51750244608](https://github.com/4pdara/androdos/actions/runs/51750244608)); a real store's own app has not been driven.
