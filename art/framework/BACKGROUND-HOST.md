# Background work

An app whose window the user closed goes on, when its user chose that: its
services, alarms, jobs and notifications continue, and it stands in the
notification area (the icons beside the clock, behind the taskbar's arrow)
with its own icon and name. By default the X ends the app, as before.

Milestone 1 (below) keeps the app's process alive. A message for an app that is
closed starts it ("Woken by a message"). The rest of milestone 2 (the last
section) is a design only: nothing of it is built.

Messages that a sender pushes through Google (FCM) come through microG, when the
user has it on with an account (MICROG-HOST.md).
Nothing runs while the PC sleeps: an alarm whose time passed then fires when
it wakes.

## The user's choice

`DATA_ROOT\APP_ID\background.txt` holds `close=background\n`. No file, or
anything else in it, means that the X closes the app. The manager writes it
(`AppBackground` in AndroDos.Core; `AndroDos.Cli background ID [on|off|open|close]`); the
app cannot. The engine reads it at each X, so a change holds for an app that
runs. The manager offers the switch only for an engine whose `doctor` says
`"background_apps":true`; for an older one it is disabled and says so.

## Who does what

| | process | file |
| --- | --- | --- |
| the icon, its menu, the choice, the forced end | the engine, outside the AppContainer | engine/src/background.cpp |
| what is plain logic (file, texts, names) | the same, tested on every host | engine/src/background_text.cpp |
| hiding and showing the windows | the app's process | framework_surface.cpp (`compositor_background`) |
| what the app sees | the app's process | HostBackground, HostTask |
| the switch, the list, Open and Close | the manager | AppBackground, MainWindow.Background.cs |

The icon belongs to the engine's process, which already shows the app's
notifications: a program in an AppContainer cannot be trusted with an icon
whose menu ends it, and an app that hangs or crashes must still be closable.
There is one engine process per running app, so one icon each.

The host opens a channel with `background open` on the desktop pipe
(engine/src/app_channel.h). The app's messages:

    size                                          -> <pixels>
    identity <name bytes> <size>\n<name><RGBA>    -> ok | failed
    closing                                       -> background | close
    returning                                     -> ok | failed
    ending                                        -> ok

and the engine's events: `open`, `close`.

**Untrusted.** The name and the pixels come from the app. The name is the one
the manager wrote (`app-name.txt`); only without it is the app's own used, cut
to 64 characters and without control and direction characters
(`notification_text`). The icon is raw pixels of the size the engine named,
from which the engine makes the icon itself; no image file is parsed. The menu
holds only the engine's words. No name is logged.

**Never hidden without an icon.** `closing` answers `background` only when the
choice is on and Windows took the icon. Any failure (no taskbar, no channel)
closes the app as before. The icon goes only when a window of the app is
on the screen again, which the engine looks for itself. `returning` is taken
only within ten seconds after the user opened the app or clicked one of its
notifications, so an app cannot leave the background by itself.

**Names others can use.** While the app runs, the engine holds three events in
the user's session, `Local\AndroDos.App.<hash>.open`, `.close` and `.hidden`
(the last is set while the app is in the background). `<hash>` is FNV-1a over
the UTF-16 path of `DATA_ROOT\APP_ID` with A-Z made small. The manager, also
one started later, lists and controls background apps with them; they end with
the engine's process, however it ends. An AppContainer has a namespace of its
own and no access to these.

## What the app sees

As behind another app on a phone. It is the state of a minimised app
(WINDOW-HOST.md, "Minimising") with another place for the task,
`HostTask.Place.HIDDEN`; a window closed while it is minimised only changes the place.

1. The windows leave the screen and the taskbar at once. They stay, hidden, so
   that the app comes back in the same one.
2. The activities pause and stop, top first; none is destroyed, except one with
   `noHistory`. An app's own `finish()` still works, and an app without
   activities stays, too.
3. `onTrimMemory(TRIM_MEMORY_UI_HIDDEN)`, then `TRIM_MEMORY_BACKGROUND` five
   seconds later, and one garbage collection. After minimising the first was
   sent already and does not come again.
4. `getRunningAppProcesses`, `getMyMemoryState` and `getUidProcessState` say a
   foreground service, a service or a cached process instead of the top one.
5. Services, alarms (HostAlarmManager; looked at every 20 seconds, because a
   wait in Windows stands still while the PC sleeps), jobs (HostJobScheduler), broadcasts,
   sound and notifications go on.
6. It cannot open a window by itself: `startActivity` answers `START_ABORTED`
   (as since Android 10 for an app that is not on the Recents screen: the user
   closed it), and a waiting caller gets `RESULT_CANCELED`. A minimised app's
   start waits for the user instead (WINDOW-HOST.md). This
   holds for full screen intents: a notification that stays is shown (an
   alarm's with Windows' alarm scenario), and the user decides: a button of it,
   or opening the app, which then shows the alarm's screen (ACTIVITY-HOST.md). For ten seconds after the user clicked its notification or Open it
   may.
7. Devices: the camera is off. The microphone and the location go on only when
   they were in use as the window closed; a new use is refused until the
   window is open. The engine enforces this (DEVICE-ACCESS.md). The clipboard
   is closed to an app that is not in front, as before.

Back at the first activity does nothing, as before. `moveTaskToBack` minimises
(WINDOW-HOST.md) and does nothing for an app that is hidden.

**Opening again** resumes the top activity in the same state, in the same
window, at its size and place, also when it was minimised before. Without any activity the launcher activity starts anew.

## Situations

- **Icon.** A click, Enter or Space opens the window. The right mouse button
  and the menu key show Open and Close, in the manager's language, right to
  left in Hebrew.
- **Close** (icon or manager) ends the activities as the X does and then the
  process. An app that has not ended ten seconds later is ended with its job,
  WebView's processes with it; that is a normal end, not a crash
  (`"closed_unanswered":true` in the run's report, exit code 0).
- **Opened a second time** from the manager, a shortcut or an APK file: the
  second engine finds the events, sets `open` and ends with
  `"opened_running_app":true`. If the first run was just ending, it waits and
  starts the app, as before.
- **A click on a notification** sends its intent; if that opens an activity,
  the window comes back with it, in front.
- **Removal, clearing the data** while it is in the background: the manager
  closes it first (it asks for the removal anyway). An app with an open window
  must be closed by the user, as before.
- **Update of the app**: the running one keeps its files; the manager closes a
  background run after the update, so the next opening is the new version.
- **Update of the engine or AndroDos**: refused while an app runs, as before;
  when only background apps run, the manager offers to close them. Setup
  run by hand asks Windows to close the engine's processes, which reach the
  icon's window as `WM_ENDSESSION`.
- **Sign-out, shutdown**: `WM_ENDSESSION` closes the app, for at most three
  seconds. Its activities were stopped before, so what it keeps in `onPause`
  and `onStop` is kept.
- **Explorer restarts** (`TaskbarCreated`): the icon is added again.
- **The app crashes**: the icon goes with the engine's process and the manager
  tells of it, as for an open app.
- **The manager is closed**: background apps go on; their icons are there.

Known limits: an app that ended all its activities and stayed gets its first
screen again when it is opened. The windows of a system app (Google's, microG's)
that the app opened are processes of their own and do not hide with it.

## The dot (24 December 2026)

The owner asked for Android's notification dot: a mark on the icon of an app
that has a notification nobody dealt with yet. It is in three places: on the
app's button in the taskbar (`ITaskbarList3::SetOverlayIcon`), on its icon in
the notification area while its window is closed, and on its icon in AndroDos's
own window.

- **Which notifications.** The host says it with each one (`show`, the third
  number): the channel allows a badge (`canShowBadge`) and there are words in
  it, as Android's launcher asks. Not one that only says that something goes on
  (ongoing, a service in the foreground), which Android's launcher does count:
  there is nothing in it to deal with, and the dot would never go.
- **Until when.** It comes with a new notification or with one that alerts
  again. It goes when the notification is dismissed or taken back, when the
  user opens the app (its icon, the manager, a click on the notification) and
  while the app's window is in front. A button of the notification leaves it,
  as the app stays where it is. On Android it stays as long as the
  notification does, also after the app was opened.
- **Who draws it.** The engine, from the app's own pixels and a circle it
  computes (`draw_notice_dot` in background_text.cpp): the app sends only the
  number. The manager reads the event `notice` beside `hidden` and `open`.
- **Windows 10's taskbar** (and Windows Server 2022's) showed no mark in the
  gate, while Windows 11's (Server 2025's) did: the documentation wants the
  call from the process whose window it is. Where the call is refused the dot is
  drawn into the window's own icons (`WM_SETICON`), one of which the button
  shows, and they go back with the dot. The log says the error once. The large
  icon alone was not enough (51593429583, Server 2022: the button kept its old
  picture): both are changed now, and the title is set again, after which the
  taskbar looks at them. **Not seen on Windows yet.**
- **Not by colour or shape alone.** The icon's text, the taskbar button's
  description and the app's description in AndroDos say "New notification".
- **Limits.** Windows shows no marks on small taskbar buttons, nor when its
  user turned off "Show badges on taskbar apps". An app that is not running has
  no notifications in Windows, so it has no dot.

## Memory

Five and sixty seconds after the window went, the engine writes

    ANDRODOS_BACKGROUND_MEMORY after_s=5 app_working_set_mb=… app_commit_mb=… job_processes=… job_working_set_mb=… job_commit_mb=… engine_working_set_mb=… engine_commit_mb=…

`job` is the app with WebView's processes. The gate records the lines
(`background.memory` in its result); a beta needs them measured, with a real
app too, not only with the fixture.

## An app that never opens

An app can wait for ever before its first window: on 24 December 2026 a real one did, on the owner's PC, inside
its first provider. `BackgroundBroker` knows an app only once its code runs, so nothing showed it and nothing
could close it, and because an engine still ran, AndroDos could not be updated. `RunWatch`
(engine/src/background.cpp) is there from the first moment of the app's process:

- `Local\AndroDos.App.<hash>.stuck` is set when the app has shown no window for 60 s and used less than half a
  second of processor time in the last ten, or for four minutes whatever it does. A window resets it.
- `.end` ends the app's job at once. Whoever sets it is a program of the user, as for `.close`.
- A second launch of a stuck app ends it and starts anew. The manager lists it with the apps in the background,
  with its Close button, and closes with `.end` what does not answer `.close`.
- An update names every app that runs, with a window or without, and closes them when the user agrees.

Not for the processes of system apps, which have no window. Test: `stuck_run` in scripts/apps-windows-tests.py
(fixture `Providers.java`). Passes on both servers (full gate [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)).

## Tests

- engine/tests/background_tests.cpp: the file, the name in the icon, the
  events' names.
- tests/AndroDos.Tests: the choice, the same names from C#.
- scripts/windows-smoke.py: the switch, the list of what runs in the background
  (made-up apps) in both themes and three languages, their accessibility, and
  the choice through AndroDos.Cli.
- scripts/apps-windows-tests.py, `background_run`: the X with the choice on,
  hidden window and living process, two alarms and a notification while hidden,
  a refused start, the icon's messages as Explorer sends them, the same
  activity after opening, a click on the notification, a second launch, the
  icon's menu, Close, a window closed while it is minimised and one in full
  screen, an app that hangs, the end of the session, a minute in the
  background with its memory, and the X once the choice was taken back (by
  default it ends every other run of that script). Fixture:
  samples/art-apps/Background.java. It needs a taskbar and starts Explorer on a
  runner without one.
- Passes on both servers (full gate [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)).
- What only a person sees: the icon's look, where Windows puts it (a new icon
  usually goes behind the arrow; the user can drag it out), and the menu with a
  screen reader.

## Woken by a message

The user's own choice, off by default: microG then runs without an app
(SYSTEM-APPS.md, "Apps that wake others"), and a message for a closed app starts
that app as `run-app ... --start-hidden`. Its application and the message's
receiver run, no activity, and its icon is beside the clock from the start. An
app that already runs is left as it is. When it has shown no window, it ends 60
seconds after it has nothing more to do: no notification of its own that waits,
no job, no foreground service. Opening its window (the icon, its notification,
AndroDos) makes it an app like any other.

The program that starts it is the manager's, not the engine: `AndroDos.exe
--root ROOT --wake APP_ID` reads the user's settings again, checks the APK's
hash as for any run, passes the same choices (graphics, language, window) and
keeps the run's log, named `-woken-` where a run of the user's is `-launch-`:
the "last used" order does not count it, a problem report brings it.

## A link that comes back

A sign-in that an app opens in the user's browser ends with an address of the
app's own kind (`com.example.app:/signed-in?code=...`), by which a phone goes back
to the app. So it does here:

1. The app finds a browser as on a phone (`HostDesktop.resolveInfo` says that it
   takes every web address; libraries such as AppAuth look for that), and its
   link opens in the user's browser after the engine's question.
2. While the app runs, Windows knows the kinds of address it takes
   (`AppLinks.Sync`, from the manifest's VIEW and BROWSABLE filters, in the user's
   own registry). A kind that a program of the computer has, and those of the web
   and of Windows, are never touched. With the app's end they are forgotten; what
   an app left that ended with the computer goes when AndroDos opens, when such an
   address is opened, or with the uninstaller (`HKCU\Software\AndroDos\Links` lists
   them).
3. The browser asks its user and starts `AndroDos.exe --root ROOT --link ADDRESS`.
   Only these four arguments, in this order, are obeyed. The address goes to the
   running app that takes its kind and host (of several, the one that opened the
   browser last), in `DATA_ROOT\APP_ID\link.txt`, and the event `link` tells the engine,
   which reads the file, deletes it, checks the address again (`app_link`) and
   sends the app `link <address>`.
4. The app starts its screen for it (exported, BROWSABLE) **before** its window comes
   forward. In the other order the screen that waits would resume without an
   address, which AppAuth and others take for "the user cancelled".

No address is ever logged.

**Not possible this way:** an app whose sign-in ends with an address of the web
(`https://...`, Android's App Links). Windows gives such an address to the browser and
no program of ours can take it; an app that has both ways uses the first. An app
that insists on Chrome itself, or on a browser it knows by signature, finds none.
Windows' browsers hand over about 2,000 characters.

## Milestone 2, the rest: an app's own alarms (design, not built)

Both choices are off by default and offered only for an app whose X already
keeps it in the background.

**Its own exact alarms.** `HostAlarmManager` would tell the engine the time of
the app's next alarm that is exact and may wake the phone (`setExact…`,
`setAlarmClock`), over the same channel: `alarm <unix ms>` or `alarm none`. The
engine, not the app, keeps one Windows task per app
(`\AndroDos\<app id>`, the current user, no elevation, no waking of the PC),
which starts the engine through a small file of the run's arguments that the
manager wrote. A task's time is bounded: at most one start in fifteen minutes,
none more than a year ahead. The app starts without a window
(`--start-hidden`): its application and the alarm's receiver run, no activity,
and the icon is there from the start. Since a pending intent cannot be kept
across processes, only alarms whose intent is explicit and holds no binder can
be sent again; for the others the app gets `BOOT_COMPLETED`, as after a
restart of a phone, and sets its alarms anew. `BOOT_COMPLETED` goes only to an
app that holds `RECEIVE_BOOT_COMPLETED`.

**Starting with Windows.** One entry of the manager in the user's `Run` key,
which starts the engines of the apps the user chose, one after the other, with
`--start-hidden`. Windows' own list of startup apps can turn it off, and the
manager must then say so.

**Before it is built**: the removal of an app or of AndroDos must remove its
task and entry (Setup's uninstaller, too), and an app that fails to start
twice in a row must not be started again until its user opens it.
