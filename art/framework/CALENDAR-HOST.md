# Calendar storage

A calendar app keeps its events in Android's own calendar database, through
`CalendarContract` (the provider `com.android.calendar`), not in files of its
own. An app here has such a database, and only for itself.

## What it is

The provider is Android's: `packages/providers/CalendarProvider` with
`frameworks/opt/calendar` (the repetition rules) and one class of
`frameworks/ex`, tag android-16.0.0_r1, Apache-2.0, pinned in
`calendar-inputs.lock.json`. `scripts/calendar-provider-build.py` builds them
into `runtime/boot/CalendarProvider.jar`; the engine stages it at
`/system/framework`. It is not on the boot class path: `HostCalendar` loads it
with a class loader of its own, since apps bring some of the same classes
(`com.android.calendarcommon2`). An engine without the jar behaves as before:
no provider, and the permissions stay refused.

Two lines of the original are changed at build time: a refused event was written
into the log with its times or whole, and now only the names of its fields are.
What differs in
an app's process is in `HostedCalendarProvider` (art/framework/calendar/java):

- its files are in the app's data, and the app is the only receiver of its
  broadcasts;
- it checks the app's permission itself: the original takes a caller with its
  own UID for itself;
- its alarms are listeners in the host's alarm manager (`HostAlarmManager`);
- a calendar is not removed because its account is unknown: nothing is
  synchronized here, so the file is the only copy;
- "only this event" works in a calendar without an account
  (`ACCOUNT_TYPE_LOCAL`). The original finds the occurrence to replace by the
  `_sync_id` that only a server's adapter gives, so on a phone the old
  occurrence stays. Here an event gets one (`androdos-<id>`) when it is made,
  and a deleted event is removed at once, not kept for an adapter.

`CalendarProvider2` asks `CompatChanges` about its caller, which needs the
service `platform_compat`: `HostPlatformCompat.Service` answers from the app's
own list of changes. The provider's one change (`ENFORCE_STRICT_QUERY_BUILDER`,
`@Disabled`) is added to that list, as a device has it from the provider's own
file; with it on, columns with an expression, which calendar apps ask for,
would be refused.

## Where the data is

`.androdos/calendar/calendar.db` in the app's data folder on this PC. It starts
empty, no other app sees it, nothing sends it anywhere, and it is deleted with
the app or its data. At the default log level neither the host nor the provider
writes an event's title, place, guests or times into the log. SQLite's own message
about a failed insert (a full disk) can have the values, as on a phone.

## The permission

`READ_CALENDAR` and `WRITE_CALENDAR` are not held until the app asks. If its
manifest names them, the request is answered with yes, without a question to
the user: behind them is only what this app wrote. The answer is kept in
`.androdos/calendar-permissions.txt`, for each permission alone.
`shouldShowRequestPermissionRationale` is false before and after. Without the
permission a query ends with Android's `SecurityException`. An app for Android
5.1 or older holds them from its installation.

## Reminders

`CalendarAlerts` rows and the `EVENT_REMINDER` broadcast come from the provider's
own scheduler. The app then shows the notification itself. Alarms live as long
as the app's process: while it runs, or in the background when its user chose
that (BACKGROUND-HOST.md). When the app starts, a reminder of the last day whose
event has not ended is given again, also when the app does not open its calendar.

## Limits

- There is no account and no synchronization: an app needs a calendar "on this
  device" first (Etar: Settings, Add offline calendar).
- `READ_CONTACTS` stays refused: guests are typed, not picked.
- A change of Windows' time zone or clock is seen at the app's next start.
- `EventDays.query` fails, as on Android 16: it asks for a column (`selected`)
  that the provider no longer has. The URI itself works.

Later options: one calendar shared between apps would need a store outside the
app's data and a question to the user, since an app would then see what another
wrote. Synchronizing with the Windows or Google calendar would need an account,
the user's consent and a network adapter, and changes the privacy policy.

## Tests

`scripts/apps-windows-tests.py`, two runs of `samples/art-apps/Calendars.java`
(`calendar_run`): the permission before and after the request, a local calendar
with colours, a one-time event in a batch (reminder, guest, extended property),
a weekly event over New York's clock change with `EXDATE`, `RDATE`, a moved and
a cancelled occurrence, days, search, an observer, `PROVIDER_CHANGED`, an alert
row; then a new run in which everything is still there, a reminder of the first
run arrives by itself, and the calendar is deleted with its events.
