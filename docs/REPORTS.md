# What was reported, and what came of it

Every fault the owner reported by the program, by a mark on an app or in the conversation (goal, item 8). One line each; the details are in the
documents named and in CODEX-HANDOFF.md. No user's words, logs or identifiers stand here.

The states, and nothing more than they say:

- **seen**: the app itself, or the reported behaviour, was run on Windows Server 2022 and 2025 with the correction.
- **cause corrected**: the cause was found and corrected, and a check that fails without the correction passes on both. The app itself was not run
  (it is not ours to download, or needs an account); its user has to say.
- **not ours to correct**: why is said.
- **open**: not solved.

## Reports and marks (numbers of 4pdara/androdos-reports)

| App | Reports | What it was | State |
|---|---|---|---|
| Wikipedia | 6 | a white screen: `rename` over a file that is open (`replace_file.hpp`) | seen (app matrix) |
| Fossify Calculator | 7 | the PC's number keys did nothing (`pad_run`) | seen (apps gate; the app opens in the matrix) |
| VLC | 16 | the television view | not ours: a setting VLC kept from beta 5; `tv_ui` in VLC's settings, or install it again |
| Etar | 19 (partly) | no calendar provider (CALENDAR-HOST.md) | cause corrected; the user first adds an offline calendar in Etar |
| Clock (DeskClock) | 3 (partly) | the mark names no fault that can be placed (`MISSING-NullPointerException`, beta 11) | open: it starts on both servers, in Hebrew, and goes through its first screen to its clock, which shows the time (51754968981, pictures); a letter of its developer's lies over it. Next: past the letter, to the alarms and a new alarm (steps "alarms", "add") |
| Metrolist | 24, 32 | the main thread's stack; `statusbar`; pictures did not come | seen: it plays its screens with pictures. Clips: below |
| Waze | 22, 40, the report of 24 December 20:21 UTC | the main thread's stack; a thread that ended without `DetachCurrentThread`; 5.9 GB of memory | first two: cause corrected (`main_stack`, `thread_ends`). Memory: open, the next report names it (`ANDRODOS_APP_MEMORY_LOOK`). **A recent search makes no route, and it says "offline maps"**: cause found and corrected; `names_run` passes on both servers ([51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)). Waze's server can switch its connections from the system's name lookup to Android's `DnsResolver` (off in the app itself). In the run of the morning they did not use it, and connections to Waze's servers for tiles, routes and more were open; in the run of the evening they did (the thread that takes its answers had started), AndroDos answered with an error, Waze has no second way there, and no connection to its servers was left. That a route is made can be seen only with Waze itself, by a user |
| WhatsApp | 21 | an activity-alias in a start | cause corrected. Registering a number: not ours, WhatsApp refuses after Play Integrity could not be asked |
| Leumi | 25 | RenderScript was missing (RENDERSCRIPT-HOST.md); boxes instead of letters (30 fonts) | cause corrected |
| Moovit | 26 | providers waited for each other; English | cause corrected; English: the installed file has no Hebrew part, and the install screen says so (BUNDLES.md) |
| Otzaria | 27, 29, 34 | hardware buffers; contexts on several threads; `inotify` | cause corrected, three times; the app itself was not run |
| Hopon | 31 | DataStore's file number | cause corrected; it still does not open: its copy protection asks Google Play for a licence, and that is not bypassed |
| MDY | 23, 45, 46 | 46: every video is one colour, with sound; and the memory grows from 2.6 to 5 GB in 20 seconds of it. 23: DataStore's file number. 45: "it opens but plays no lesson" | 23: cause corrected; with beta 15 and microG on it opens and fetches its lists (the report's log). 45: not ours: it asked for the page of 25 December at 01:24 that night, and the developer's own site then had lessons up to the day before. 46: ours, both causes in the log. Flutter's player makes an `ImageReader` of 1x1 and leaves the size to the decoder, as Android's do; ours scaled each picture to that one point. And the decoder went on as long as it had data: 1,927 pictures decoded, 715 shown, 3 MB each kept. Both corrected (MEDIA-HOST.md, "A decoder and its Surface"); `video_images`, which does what Flutter's player does, passes on both servers ([51701967282](https://github.com/4pdara/androdos/actions/runs/51701967282)). The app itself is for its user to try, in beta 16 |
| Galaxy Buds FE (`com.samsung.accessory.pearlmgr`) | 47 | "error in the app's code": `APK has no launcher Activity` | not a fault of the app nor of AndroDos: the APK is the earbuds' module of Galaxy Wearable and has no screen to open, on a phone too. AndroDos blamed the app's code; since beta 16 it says that the app has no screen of its own (`FailureKind.NoScreen`). Whether Galaxy Wearable itself (`com.samsung.android.app.watchmanager`) runs and finds the module was not tried. Sound and the earbuds' buttons do not need either app |
| Docs, Gmail | 4, 5, 10, 30, 36 | no crash: they ask for Google's services or an account and close | shared microG is the way (item 1); with an account: not tried |
| YouTube | 15, 38, 44 | `@CriticalNative`; Google's services missing; the file is a changed YouTube ("EXTENDED", not signed by Google) | first: cause corrected; second: as Docs. Its log also showed that every `java.net` socket for packets failed to open: the row below |
| Anker soundcore | 20, 33 | `mmap` over a library's pages; then its packer | first: cause corrected; packer: not ours, it works through the insides of a phone's ART and is not bypassed |
| AstroWings4 | 17, 39 | signals between threads; SIGABRT inside `libil2cpp.so` | first: cause corrected; second: **cause found (the owner's file and log) and corrected**; `java_threads` passes on both servers ([51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)); the game itself is for its user to try. The game's garbage collector stops every thread it knows with `pthread_kill`; Unity's main thread was started by Java, libc did not know such threads, and ends the process for a thread it does not know (`invalid pthread_t … passed to pthread_kill`). NDK-HOST.md, "Java threads in libc" |
| Block Blast! | 11, 37, the report of 24 December 20:28 UTC | `libnesec.so` ends the process itself (255) | not ours: the app's own protection |
| Chrome | 28, 35 | reserved address space; `F_GET_SEALS`; processes of its own | cause corrected (from beta 16 on): Chromium itself, x86-64, opens and scrolls sites on both servers (51679641132; BROWSERS.md). Google's Chrome is arm64 only and was not run here; its user has to say |

Marks "works" (2, 8, 9, 12, 13, 14, 18) need nothing. 1 was the relay's own test.

## Said in the conversation

| What | Where it is written | State |
|---|---|---|
| Digits typed in Telegram mixed up between two fields | WINDOW-HOST.md, "Text typed over two fields" | the mixing: corrected in beta 15. Forkgram, the same screens, then showed digits **lost** when typed at once (51754968981): cause corrected for beta 17, check: `pad_run` and Forkgram in 51773744955 |
| Wikipedia's lead picture; AntennaPod's covered player | WEBVIEW-HOST.md, "Views over the page" | cause corrected (web gate) |
| AntennaPod: streaming, notes over the screen before | CODEX-HANDOFF, beta 13 | cause corrected |
| The taskbar showed Windows' general icon while Setup updated AndroDos | this conversation, beta 14 to 15 | made again on both servers: the taskbar asks Setup's window for its icon, and a busy window that does not answer gets the general one. Setup's window class now has AndroDos's icon too (from beta 16's Setup on); checked with every update test. Seen: AndroDos's icon in all 25 pictures of an update on both servers (51657843307) |
| Metrolist: the window behind the account button is dark and empty (so its settings cannot be reached) | this conversation | **corrected, seen on both servers** (51660641417: the window with "Sign in", "Statistics" and the settings, in all four runs; `pad_run` as well). It reaches the owner in beta 16. Before that, made again on both servers with the graphics card's drawing (51657840038): the window was told that it is attached to a frame of no size, and its second layout gave it one pixel of width. Any app's dialog as wide as the screen could do the same (`HostWindowSession`; check: `pad_run` with the key D) |
| A press on Bluetooth earbuds does not stop the song | this conversation | corrected, from beta 16 on: AndroDos had no part in Windows' media controls (MEDIA-HOST.md, "The buttons of headphones and keyboards"). On windows-2025, as the owner's Windows, pause, play, next and stop reach the app (51673540255). Real earbuds: for the owner to try |
| Apps cannot open a `java.net` socket for packets (`DatagramSocket`, `MulticastSocket`): no search for a television, a printer or a game's players at home | seen in the log of report 44 | cause corrected, passes on both servers ([51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)): Android sets `IP_MULTICAST_ALL` to 0 on each such socket and AndroDos refused the option. Groups can be joined and left now, by `java.net` and by channels; a packet larger than the buffer is cut as on Linux. The first run on Windows (51673540255) opened them and then waited for ever after a packet to a closed port: corrected (`names_run`: "packets of java.net", "a group on the network") |
| AntennaPod: the pictures of episodes stay empty or come late | the report of 24 December 20:31 UTC | open. The downloads (HTTP/2, large pictures of one server) stop in the middle until they time out, and what was cut does not decode; from elsewhere the same pictures come in half a second. AntennaPod is pinned with that podcast (`diagnose_only=reported de.danoeh.antennapod`). 51662994160, on both servers: every picture came within 15 seconds, nothing failed. So it is not a fault of each download; and AndroDos is not slower than Windows itself: 20 MB through `java.net` and through Windows' own curl took 235 and 161 ms from near by, 5,741 and 5,722 from Japan, 2,502 and 2,286 from Australia (windows-2025; windows-2022 alike, 51677517847, `SPEED`). What stops them on the owner's PC is not found: the next report's log will say more |
| Metrolist: from clip to song takes long | this conversation | open. It looks for the song's version on the net, loads it, and lets it run beside the clip until both are at the same place. Not measurable on GitHub's servers: YouTube gives them no stream, so nothing plays there (51669065921, step "song-later"). Needed: a report from the owner's Metrolist, sent just after a slow change; its log has the times |
| Any app could end without a word when its first secure connections began together | seen in our own ads gate (51669065921, windows-2022), not reported as such | cause corrected, in beta 16: the first use of a lock by several threads (`thread_locks.c`). Such an ending also tells its place in the log now |
| Clips in Metrolist: low quality, "cannot be played" | CODEX-HANDOFF | not ours: its own choice by speed and window size (its settings have 1080p), and YouTube's answer to it |
| The picture stretched while a window changes size (Candy Crush) | WINDOW-HOST.md, "A window's new size" | seen (`resize`, `resize-gpu`) |
| Bank Hapoalim installed twice; ended by `System.exit(1)` | CODEX-HANDOFF | the first: cause corrected; the second: open, it says no reason |
| Angry Birds does not start | ARM-TRANSLATION.md, "Next" 4 | not yet: 32-bit libraries only, refused with the reason |
| Search suggestions in Lightning are gibberish | CODEX-HANDOFF | not ours: Lightning reads another encoding than Google sends |
| Ads in apps; kinds of sites | branch `claude/blocking-research` | beta 16 |
