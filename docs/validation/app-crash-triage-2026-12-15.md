# Triage of the matrix apps that crash in Java (15 December 2026)

Source: the matrix shards of run 49553061531 (main at da09d37), windows-2025,
read from their stderr/stdout logs. No new CI run was made for this triage.

Two of these "crashes in the app's own code" come from the host returning
null where Android always returns a value. A third looks environmental too:

| App | Crash | Cause found in the log | Fix for the next round |
|---|---|---|---|
| KISS (`fr.neamar.kiss`) | NPE `String.toLowerCase(Locale)` in `MainActivity.onResume` | it reads `Settings.Secure` `default_input_method` (logged `settings.call GET_secure default_input_method`); the host settings provider has no such key, so null | answer `default_input_method` with the host input method's component, as Android always does |
| Librera (`com.foobnix.pro.pdf.reader`) | NPE `String.getBytes()` in `LibreraApp.onCreate` | it reads `Settings.Secure` `android_id`; the host has no such key (no `android_id` anywhere in art/framework/host) | answer `android_id` as Android 8+ does: a 64-bit value per app signing key and user, kept in the app's host data so it is stable across runs and different per app |
| Olauncher (`app.olauncher`) | `NoSuchElementException` in `MainActivity.onCreate` | it asks `launcherapps.getLauncherActivities` for clock packages (`com.google.android.deskclock`, `com.miui.clock`, ...) and takes the first result of an empty list | check what Android returns there for a missing package, and what else `onCreate` reads; likely another empty host answer |
| Read You (`me.ash.reader`) | `IllegalArgumentException: Must provide Qz or Jz` in its Zcam palette | its dynamic colour palette gets an invalid seed colour; the `locale` service is also missing | check the dynamic colour inputs the host gives (wallpaper colours, the `system_accent*` resources) |
| Just Player (`com.brouken.player`) | `FileNotFoundException` for `files/positions` | the first run has no positions file; Android throws the same exception, so check whether this is the fatal exception or a caught one | read the full log once |

Also seen in every app: `sun.nio.fs.UnixNativeDispatcher` natives are missing
(java.nio.file), and the `netstats` service is missing. Neither was the
fatal exception here, but java.nio.file is widely used and should be
implemented.

## Fix (merged from branch ccr-c55602af-jrd5ji-gmsprep)

`HostSettingsProvider` now answers `default_input_method` and
`enabled_input_methods` with the host input method, and `android_id` with a
random 64-bit value per app kept in `.androdos/android_id` under the app's
data directory (read with FileInputStream, not java.nio.file). Evidence:
gate with the matrix 49607919329 at 24aeef6, green on windows-2022 and
windows-2025, every report passed:true: 40 of 50 apps pass everywhere (38
before). Librera now passes; KISS no longer crashes and now shows an almost
blank window (2 colours; it draws over the wallpaper).
