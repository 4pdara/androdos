# The device's sounds, alarms and the pages of Settings about them (23 December 2026)

A clock app said "Default alarm ringtone is silent" and marked a missing permission that nobody
could give. Both were ours: there was no default sound, no list of sounds, and
`canUseFullScreenIntent` always said no.

## The sounds

- **Files.** Six alarms, three ringtones, four notification sounds and four interface sounds of
  Android itself (frameworks/base `data/sounds`, Apache-2.0, 741,469 bytes), pinned with their
  SHA-256 in `sounds-inputs.lock.json`, fetched by `framework-native-sources.py --profile sounds`,
  shipped in `runtime/media/audio` and placed at `/system/media/audio` (`sandbox.cpp`), read-only.
- **List** (`HostSounds`). A sound's place in the list is its id in the media provider, and apps keep
  that id: new sounds go at the end. `HostMediaProvider` shows them as `content://media/internal`
  (with `is_alarm`, `is_ringtone`, `is_notification`, `title_key`, canonical addresses);
  `HostSettingsProvider` answers `alarm_alert`, `ringtone` and `notification_sound` and opens them.
  `RingtoneManager`, `Ringtone` and `MediaPlayer` are Android's own.
- **Defaults**: Cesium, Luna, Titan. The user's choice is kept per app in
  `<data>/.androdos/sounds`; "None" is a choice, and then the default is null, as on a phone.
- **Who plays a notification's sound**: ACTIVITY-HOST.md, "Notifications".

## Settings pages

`HostSoundPicker` is an activity in the app's process, as the document picker is. It is used only when
the app has none of its own for the intent. Hebrew, English and French; the texts of the list are
Android's.

| Intent | Answer |
|---|---|
| `ACTION_RINGTONE_PICKER` | The list, with Default and None as asked; a sound is heard when it is chosen; `EXTRA_RINGTONE_PICKED_URI` |
| `ACTION_SOUND_SETTINGS` | The three defaults of this app, each with that list |
| `ACTION_CHANNEL_NOTIFICATION_SETTINGS` | The channel's sound, once the app may show notifications; before that, as the next row |
| `ACTION_APP_NOTIFICATION_SETTINGS` | Not decided yet: the question. Decided: a toast that it is changed in AndroDos, in the app's details |
| `ACTION_REQUEST_SCHEDULE_EXACT_ALARM` | A toast "already allowed", `RESULT_OK` (`canScheduleExactAlarms` is true: they are exact) |
| `ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS`, `ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS` | A toast that there is no battery limit here and where an app is allowed to go on without its window, `RESULT_OK` (`isIgnoringBatteryOptimizations` is true) |
| `ACTION_MANAGE_APP_USE_FULL_SCREEN_INTENT` | `RESULT_OK` when the app holds `USE_FULL_SCREEN_INTENT`, a normal permission, and `canUseFullScreenIntent` says the same; else as any other page |
| Any other page of Settings | The toast that it does not exist, as before |

## An alarm, step by step

1. `setAlarmClock` or `setExact…`: `HostAlarmManager` waits, 20 seconds at most at a time, and looks at
   the clock again. An alarm whose time passed while the PC slept, or whose clock was set, comes
   within 20 seconds. A timer counts the time that the PC slept, once (`elapsedRealtime` counted it
   twice until now, and a timer would have ended early). A repeating one comes once for all the times it missed.
2. Its broadcast starts the app's service, the service its notification and its player.
3. The player sounds with usage ALARM also when the window is hidden or minimised. Its volume is the
   app's own times Windows'. There is no vibration.
4. The notification: with the app in front, the alarm's screen opens. Otherwise it stays with its
   buttons; opening the app opens the alarm's screen.

**What still keeps an alarm from ringing:** the app's process has to live. After the window is closed
it does only when its user switched that on (BACKGROUND-HOST.md); a PC that sleeps or is off does not
wake (there, "Its own exact alarms", planned); Windows' volume or its mute.

Not here: stream volumes are not applied to the mix; a sound that the host plays for a channel does
not know Windows' Do not disturb or its sound switch for the app; `ACTION_NEXT_ALARM_CLOCK_CHANGED`
is not sent; an app cannot add a sound to `internal` (as on a phone).

## Tests

`alarms_run`, the last run of `scripts/apps-windows-tests.py` (`samples/art-apps/Sounds.java`): defaults,
lists and titles; the sounds of a channel, of a `Ringtone` and of a `MediaPlayer` compared with
what Android's own decoder made of the same files on Linux; the answers of the pages; the picker and
the sound page; an alarm with the window closed, stopped by the notification's button and by opening
the app. A hosted runner has no sound device: that the sound is heard, how Windows shows the
notification, what a screen reader says and an alarm after real sleep need a PC. Passes on both servers (full gate [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)).

**Alarm and ringtone files go round by themselves.** They carry Android's mark `ANDROID_LOOP=true`, which the original player
obeys on every stream but the notifications' one: a `MediaPlayer` without `setLooping` that plays them never says that it is over, as on a
phone (NuPlayerDriver, `mAutoLoop`). The fixture's first version waited for that end and stopped there (gate 51451559059); it
now requires the going round, and the end from a notification sound, which has no such mark.
