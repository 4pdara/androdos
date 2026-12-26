# AndroDos — handoff to Codex

## 26 December 2026, morning: beta 20 is released from main

- Published 07:29 UTC as [v0.2.0-beta.20](https://github.com/4pdara/androdos/releases/tag/v0.2.0-beta.20) by [51915586374](https://github.com/4pdara/androdos/actions/runs/51915586374), from edd25086; the files' digests match the pins, and the update address serves 0.2.0-beta.20. Its evidence is in the list on beta 20 in the next section.
- **Next: the final version, 1.0.0** (RELEASE-STEPS.md, "The final version"), with the same engine 0.2.0.19 if the owner's tries find nothing. The owner was asked whether to start it now or after their tries. What is left before it: the texts (release notes, READMEs, date of the terms, update-notes/1.0.0), the numbers, `windows.yml`, identity and accessibility of its own Setup.
- **On the branch, prepared and not for main yet:** 1.0.0 with its numbers, the terms' date (26 December, in the final's text only), `docs/RELEASE-NOTES-1.0.md`, the READMEs without the betas, `update-notes/1.0.0`. `installer-windows.yml` has a new input, `desktop_run`: it installs that run's own `AndroDos-Setup-VERSION-x64.exe` and holds it to the thresholds of STABILITY.md, because the goal asks for two hours on the final Setup file. 112 of 112 unit tests pass. Order: `windows.yml` on the branch, pictures and accessibility, then `installer-windows.yml` with `desktop_run` and 120 minutes. **Publishing 1.0.0, and moving it to main, wait for the owner's answer** (their question of 26 December).
  - **The candidate's build [51916164283](https://github.com/4pdara/androdos/actions/runs/51916164283) (7c9b5be0) passed on both servers**: Setup `537251b6…`, engine Setup `12cc2cf2…` as pinned. Looked at: 1.0.0 / 1.0.0.0, AndroDos and the rights in the files and the removal entry; the icons; AndroDos's icon in all 24 pictures of the taskbar during an update; no word of a beta in the window, the list of changes and the terms (Hebrew, English, French). Axe: 55 screens, only the named exception.
  - **Two hours of stability on that Setup itself passed on both servers**, [51918232894](https://github.com/4pdara/androdos/actions/runs/51918232894): 60 of 60 clean opens; 6,543 / 6,524 texts typed, none unseen; the window always answered; response 46.7 / 53.1 ms in the median; memory +4.5 / +4.3 MB, handles 0 (STABILITY.md). **Next step, only after the owner's word to publish:** merge to main, `windows.yml` there, identity and accessibility of that file, `installer-windows.yml` with `desktop_run` of that build and 120 minutes, then RELEASE-STEPS.md from step 10.
  - **After that: the keyboard pass with a real screen reader** (`scripts/screen-reader-windows-tests.py`, `installer-windows.yml` with `desktop_run` and `screen_reader=true`): NVDA in Hebrew with a silent voice reads the installed product, only real keys are pressed, and its words are compared with docs/ui/ACCESSIBILITY-MANUAL-PASS.he.md. The first pass on the candidate ([51932195397](https://github.com/4pdara/androdos/actions/runs/51932195397)) found faults that Axe and the walk had not: the app list of the report window said the inside of the record (hashes and all); the text in fields was black on black when high contrast was turned on while AndroDos was open; the store's switch was squeezed to two letters a line with large text; "no folder was chosen" was said beside a chosen folder; brackets and sizes stood the wrong way in Hebrew lines. Later passes found three more: the message that a store app was installed was replaced at once by a general one; a field whose page was hidden when high contrast came on stayed black on black (WPF keeps the colour a text was measured with: `TextBoxHelper.FollowsTheme`); a result that came together with a new focus was once not read (`Announcer` waits until the focus rests). **All are proved on Windows now**: [51945003219](https://github.com/4pdara/androdos/actions/runs/51945003219), 20 of 20 steps on both servers. Not covered: how a voice sounds, Narrator, the announcement of an app that crashes, a scale of 200%.
  - **The candidate now is build [51942683009](https://github.com/4pdara/androdos/actions/runs/51942683009)** (a6f5277c), Setup `726f778d…`, in place of `537251b6…`; same engine Setup. All its jobs passed, Axe too (56 screens). Looked at on both servers: 1.0.0 / 1.0.0.0, AndroDos and the rights in Setup, the program and the removal entry; the icons of the files, the shortcut, the window and the taskbar during an update. **Two hours of stability on it passed on both servers**, [51945708066](https://github.com/4pdara/androdos/actions/runs/51945708066): 60 of 60 clean opens; 6,547 / 6,542 texts typed, none unseen; the window always answered; response 46.4 / 48.5 ms in the median; memory +4.6 / +4.5 MB, handles +1 / 0 (STABILITY.md). Nothing is running now. The next step is the one named above, only after the owner's word to publish.
- Waits for the owner: tries of MDY, Waze, Metrolist, AntennaPod, Galaxy Buds and Angry Birds with a report after a failure; a real Google sign-in with microG and a notification to a closed app. Waits for Google: item 9 of the goal.

## 26 December 2026, night: beta 19 is released from main

- Full gate 51855856695, engine Setup with 40 minutes of stability 51870084840, program and Setup [51878211052](https://github.com/4pdara/androdos/actions/runs/51878211052): all green on both servers. Published 01:55 UTC as [v0.2.0-beta.19](https://github.com/4pdara/androdos/releases/tag/v0.2.0-beta.19) by [51880333997](https://github.com/4pdara/androdos/actions/runs/51880333997); the files' digests match the pins, and the update address serves 0.2.0-beta.19.
- The first Setup ([51875828587](https://github.com/4pdara/androdos/actions/runs/51875828587)) passed too, and was not released: its list of changes said that the log's lines should no longer be cut, and the gate's logs still had about six. The list says "fewer" now, and the Setup was built again.
- Identity looked at on both hosts: name, version, publisher and rights in the three files and the removal entry, the icon of Setup and the program, and AndroDos's icon in all 24 pictures of the taskbar during an update. Axe: 55 screens, only the named exception.
- Cut lines: none by the four corrected writers (`APP_GL`, `WEBVIEW_BRIDGE`, OpenSL ES, `GPU_SELECT`). About six others remain in the whole run. They have two causes: `ANDRODOS_IMPLICIT_NULL_CHECK` (`resource_diagnostics.cpp`) writes past the C runtime from a fault handler, and the engine's own process writes to the same file while the app's process is in the middle of a line. They touch only the log.
- **On the branch after beta 19 (not in it):** the engine passes on whole lines of the app's log and writes them in turn with its own (`StreamDrain`, `sandbox.cpp`; its logic was tried on Linux with 20,000 lines from each side, none cut), and the null-check line takes the shared lock. **The first half is seen on Windows:** [51881656106](https://github.com/4pdara/androdos/actions/runs/51881656106) (diagnosis, apps gate, engine of 550411a6) passed on both servers with no cut line in its logs; the gate before it had one in the same logs, so this agrees with the correction and is no proof of never. The null-check line is native code of the framework and comes only with the next full gate. (51880600056 failed for its own reason: `diagnose_fixture` without `font_probe` builds test APKs without the fonts.)

- **The program can be a final version** (on the branch, after beta 19): what calls itself a beta follows the version's name (RELEASE-STEPS.md, "The final version"). 112 of 112 unit tests pass as 0.2.0-beta.19 and as 1.0.0. The settings' text about Google was out of date (it said that signing in and notifications are not there; microG gives them) and is corrected. **A trial of 1.0.0 passed on both servers**, [51883782757](https://github.com/4pdara/androdos/actions/runs/51883782757): no "beta" in the pictures of the window, the first screen and the terms (Hebrew, English, French), 1.0.0 / 1.0.0.0 in both files and the removal entry, an update offered over it, Axe 55 screens with only the named exception. It is not published.
- **Beta 20** (engine 0.2.0.19) is these two things. Its engine gets the **120 minutes**, so that the final version can carry the same engine if the owner's tries find nothing; then only the numbers and `windows.yml` remain.
  - Full gate [51886114774](https://github.com/4pdara/androdos/actions/runs/51886114774) passed on both servers: 60 gate reports; 32 regression, 11 reported and 7 arm64 apps; 14 of 17 32-bit apps (Wesnoth's graphics-card pass, HoloPlay and KOReader as before, not required). The first pictures of 67 passes per server were looked at. Cut log lines of our own in the whole gate: 5, 8 in beta 19's; none by the null-check line any more. The rest come from two C libraries writing in one process.
  - The program's build on the branch, [51886116428](https://github.com/4pdara/androdos/actions/runs/51886116428), passed. Merged on main as b4394dea; 690d27e7 corrects one sentence of the release notes.
  - Engine Setup with **120 minutes of stability**, [51899694045](https://github.com/4pdara/androdos/actions/runs/51899694045), on main: all thresholds met on both servers (60 of 60 clean opens; 6,494 and 6,540 typed texts, none unseen; median 55.0 and 51.2 ms; memory trend +3.3 and +4.5 MB; handles 0). Pinned on main in 6d8b6c21.
  - Program and Setup [51913215270](https://github.com/4pdara/androdos/actions/runs/51913215270): green on both servers. Identity looked at on both: name, version, publisher and rights in the three files and the removal entry, the icon of Setup and the program, AndroDos's icon in all 24 pictures of the taskbar during an update. Axe: 55 screens, only the named exception. Pinned in release-alpha.yml; published from this commit as [v0.2.0-beta.20](https://github.com/4pdara/androdos/releases/tag/v0.2.0-beta.20).
- Beta 19's page on GitHub still says that log lines "should no longer be cut"; the program's own list is right. The page is changed only with the owner's word.
- Open faults (REPORTS.md) were gone over once more: each waits for a log of the owner's PC or for others, none can be made again here.

## 25 December 2026, night: beta 18 is released from main

- Full gate 51819172338, engine Setup with 40 minutes of stability 51832713047, program and Setup [51838559069](https://github.com/4pdara/androdos/actions/runs/51838559069): all green on both servers. Published 20:07 UTC as [v0.2.0-beta.18](https://github.com/4pdara/androdos/releases/tag/v0.2.0-beta.18) by [51841000463](https://github.com/4pdara/androdos/actions/runs/51841000463); the files' digests match, and the update address serves 0.2.0-beta.18.
- Identity looked at on both hosts: name, version, publisher and rights in the three files and the removal entry, the icon of Setup and the program, and AndroDos's icon in all 24 pictures of the taskbar during an update. Axe: 55 screens, only the named exception.
- On the branch, not in beta 18: an app's own fault while it closes is no longer shown as a crash. Seen on both servers in [51841295599](https://github.com/4pdara/androdos/actions/runs/51841295599) (b843c436): `faults_run` closing ends 0 and is in the log, open still ends 1 as a crash. The Clock's pictures there show the saved alarm, the timer and the stopwatch running (whether the alarm rings on time was not checked).
- In the same run Open Grind (a reported app, not required) failed once on windows-2025 with `KeyError: 'save_errors'`: a line of the log was cut by another (`ANDRODOS_GPU_SHADER_CACHE=` by `ANDRODOS_WEBVIEW_BRIDGE`). Seven lines in that run's logs were cut so. The cause: four writers did not hold the C runtime's stderr lock, as the others do (`app_gl.cpp`, `opensles.cpp`, `gpu_select.cpp`, and the WebView bridge, which has a C runtime of its own and now takes msvcrt.dll's lock). Corrected in the writers, the test is unchanged. The lock itself was tried under Wine, where the cut does not happen even without it, so the proof is the next full run on Windows: no cut line of these writers.

## 25 December 2026, afternoon: work for beta 18 on the branch (not in beta 17)

- **Beta 17 is out** (next section). What follows is for beta 18.
- **Where it stands, 19:20 UTC:** the full gate [51819172338](https://github.com/4pdara/androdos/actions/runs/51819172338) and the program's build [51819174974](https://github.com/4pdara/androdos/actions/runs/51819174974) passed on 0abd8871 on both servers, and the pictures were looked at. Merged on main as 199c99c1 (the same tree). The engine's Setup with 40 minutes of stability runs: [51832713047](https://github.com/4pdara/androdos/actions/runs/51832713047). Then RELEASE-STEPS from step 7 (engine 0.2.0.17).
- **On the branch after beta 18 (not in it, not run on Windows yet):** an exception of the app while it ends, after the user closed its window, is in the log and no longer shown as a crash (`HostTask.endAfterFailure`, `ANDRODOS_CLOSE_EXCEPTION`; the tests of apps still fail on it). Check: `faults_run`. The Clock's steps go on to the saved alarm, the timer and the stopwatch.
- The Clock's mark "partly" is explained (REPORTS.md): corrected since beta 13's list, seen on Windows in the gate above.
- All 17 real 32-bit apps open and draw (51810254008, pictures). Eleven of them are required in the gate now (`--require-regression`), each with a step that must change the picture; the steps passed on both servers in 51816966216.
- sudokunst's pass with the graphics card had failed for the test's own reason: a file the app made read-only stayed from the pass before (`remove_data` in `framework-windows-tests.py`; the program's `FileTree.Delete` could always do it).
- One environment for Java and the app's native code: the original libc.so copied the variables when it started, and `Os.setenv` after that did not reach it, nor its `setenv` Java (`guest_environment.cpp`, `app_native.cpp`). Checks: `PROBE environment shared` (passes under Wine in 32 and 64 bits), `ndk_environment`.
- `chmod` run as a command is answered in the app's process (`owned_files.cpp`): KOReader's start needs it. Check: `chmod_command`.
- **On Windows with these (51801920606, both servers, with and without the graphics card):** KTrip draws its whole first screen (its pictures were looked at), Router Keygen passes, KOReader runs `chmod` and draws its Quickstart Guide. KOReader still "fails" the matrix's rule about who draws the frames: it draws all of its window itself, so the framework draws no frame at all. The rule is not changed. Its `chmod 755 ./sdcv` answered 1, because the command looked from "/" and not from the folder that KOReader had changed to; corrected after that run (`AndroDosArtVmGuestWorkingDirectory`).
- **sudokunst** then gets as far as its pictures and stops on an instruction: `crc32b` in Thumb, in the system's `libz.so`, which dynarmic knows only in ARM's encoding. Any 32-bit app that reads a PNG through the system's zlib would stop there, **in beta 17 too**. Corrected in `dynarmic.patch`; 44,375 instructions compared with QEMU, no unexpected difference (that comparison now has CRC32 in Thumb, and VQSHL, which its table reader skipped for a blank before a comma). Not run on Windows yet.
- Router Keygen's step in the 32-bit list opens the settings page instead of the nearly empty form (0.0095 of the picture changed, 0.01 is asked; the threshold stays).
- **sudokunst and KTrip (Qt), the cause:** a 32-bit app's `ino_t` has 32 bits, and NTFS file numbers have 64 (the reuse count is in the top 16). bionic's `realpath` keeps the number in an `ino_t`, compares it with the 64-bit `st_ino`, and answers ENOENT for every file. Qt then has an empty plugin folder. Seen in diagnosis 51800309633 (the folder is opened and read, and nothing follows), proven under Wine with NTFS-like numbers: without the correction `realpath` fails, with it it answers. Corrected in `bionic_arm32.inc` (`arm32_stat`). Check: `PROBE realpath`. The two apps have not run on Windows with it yet.
## 25 December 2026, evening: beta 17 is released from main

- Full gate 51788126473, engine Setup with 40 minutes of stability 51803606590, program and Setup [51809744288](https://github.com/4pdara/androdos/actions/runs/51809744288): all green on both servers. Identity: name, version, publisher and rights in the three files, the icon of Setup and of the program, of the removal entry, and AndroDos's icon in all 24 pictures of the taskbar during an update.
- Published 16:14 UTC as [v0.2.0-beta.17](https://github.com/4pdara/androdos/releases/tag/v0.2.0-beta.17) by 51812577619; the update address serves 0.2.0-beta.17 with the same Setup digest. The first try (51812530294) refused, rightly: a document outside `docs/` had changed after the tested commit.

## 25 December 2026, noon: beta 17's gate runs again, with 32-bit ARM in it. Read this first

- **[51754968981](https://github.com/4pdara/androdos/actions/runs/51754968981) (38f49567), the first full gate of beta 17, failed in one place:** the system apps' processes gate, part "push-closed-app", because of the
  test itself. Its earlier runs leave a read-only file there now (the module a system package unpacks), and `shutil.rmtree` cannot delete one on Windows. The program can (`FileTree.Delete`). Corrected in the script, and data that stays is
  a failure now. Everything before it passed: microG, system store installs, modules, the reported, arm64 and regression apps.
- Its picture of Forkgram showed **a fault of ours**: of twelve digits typed at once one arrived (WINDOW-HOST.md, "Text typed over two fields"). Corrected in `HostInputMethodManager`; `pad_run` has such fields now.
  In 51773744955 all twelve arrived in the wrong order. The cause (diagnosis 51786847787): Telegram's screen sets `FLAG_ALT_FOCUSABLE_IM`, and our typing stayed with the country code's connection.
  Corrected in fdd94d14; **full gate 51788126473** runs on it, with the 32-bit corrections (cb01c716). Beta 17 is released from that commit only if Forkgram's picture shows +972 501234567. **It does**, in all four pictures (both servers, with and without the graphics card). 14 of the 17 32-bit apps now draw properly; KTrip (empty), sudokunst and KOReader are open (ARM-TRANSLATION.md). The gate itself was still running at 14:25 UTC.
- 51765760312 (32-bit ARM build) failed: CI had no Rust library for armv7. Added.
- 51768917537 (the same, dd0c4012) failed in the build: two 32-bit libraries of our own had the checkout's path in their build ID, so the pins from another folder did not match. The path is out; two folders give the same bytes.
- **Full gate [51773744955](https://github.com/4pdara/androdos/actions/runs/51773744955) on 93001c3d passed on both servers**, with all of it (only Forkgram's picture was wrong, above, so it is not released): the 32-bit gates are required there, the 17 real 32-bit apps are a report. `windows.yml` 51768920673 passed on dd0c4012.
- **If the 32-bit gates or apps do not do well:** revert the program's part (6150db0c) for beta 17; the engine's part does nothing without it.
- Next: merge on main, the engine's Setup with 40 minutes, and the rest of RELEASE-STEPS.md.

## 25 December 2026, morning: beta 16 is published (51753128034). Read this first

- **[51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495) (06cb0f1c): everything passed on windows-2022 and windows-2025**: all gates, 50 real apps (32 regression, 11 reported, 7 arm64), the blocking of ads and sites, videos, media buttons, names and packets, threads, fences.
- main is at 7d7c9aa2: exactly that tree. Next, by RELEASE-STEPS.md: the engine's Setup with 40 minutes of stability (51712561341), its pins, `windows.yml` on main, identity, the release.
- The engine's Setup and its 40 minutes passed (51712561341, STABILITY.md). `windows.yml` on main (51718800427) **failed in the single Setup on both hosts**: the
  new question about ads came over a file opened by a double click (a real fault, corrected in `MainWindow.Ads.cs` and `MainWindow.OpenFile.cs`), and the tests of the
  update and the store did not answer it (they do now, and check the answer). Next: `windows.yml` on the branch, then the same commit on main and `windows.yml` there.
- **Corrected and passed**: `windows.yml` on the branch (51747763014) and on main (51750244608, c326c740; its Setup is the one people download). Identity looked at on both hosts:
  icon of the file, the program, Start, taskbar (also Setup's own button during an update) and the removal entry; name, version 0.2.0-beta.16 / 0.2.0.16, publisher and rights. Released with `release-alpha.yml`.
- On the branch for beta 17: the home and first screens say what microG adds; a window leaves out overdue pictures on a slow PC (MEDIA-HOST.md; Linux only so far).
- Report 47 (Galaxy Buds FE): a module without a screen of its own; the program says so now (REPORTS.md).
- The owner asked why betas wait for the 40 minutes, and decided on 25 December to keep them for now.
- Lines that said "not run on Windows yet" about what this gate checks now say so.

## 25 December 2026, night: videos of one colour, decoders without end, and three faults of the gate (25 December, 00:15 UTC)

- **MDY's videos (report 46; its file came from the owner and is only in the session):** two causes of ours, both corrected. A decoder that draws into an `ImageReader` gives the pictures the video's own size
  (`HostSurfaceProducer::size` in `media_jni.cpp`); it was scaled to the reader's, which Flutter's player makes 1x1. And a decoder's pictures are limited: 12 out, or 20 together with the frames
  in the decoder (`picturesEnough`, `giveKept` in `media_codec.cpp`), as Android's few output buffers make it wait. This touches **every app that plays video**. Checks: `video_images` (`VideoImages.java`) on Windows, and
  `media-codec-reference --pace` on Linux in the build job. The latter runs in the session too, without waiting for Windows: `framework-native-sources.py --profile mediacodec`, `art-memmap-fetch.py`, `media-codec-build.py --target linux`.
  It found that a first form of the limit could stop a video for good (all four input buffers tied to frames that the decoder was still putting in order).
- **[51701967282](https://github.com/4pdara/androdos/actions/runs/51701967282): the whole app patterns gate passes on both servers**, on the build of beta 16's present full gate 51698852495 (06cb0f1c). In 51690243351 (884d36c4), everything but that gate passed on both servers, the ARM and ads gates too.
- 51694810680 (both servers): the fences, the groups and the media buttons are right now; only the first form of the video limit was not (44 pictures).
- **51677517847** (683596c5) failed the app patterns gate on both servers, which beta 16's gate 51684879107 would do as well:
  1. `ndk_fences`: after a success of our own, an error of ANGLE's was told as none (`set_error` in `app_gl.cpp`). Corrected.
  2. A group on the network: the check was wrong (Android's `new InetSocketAddress(port)` is `::`, which an IPv4 channel refuses there too), and beside it a real fault: a channel as `DatagramChannel.open()` makes it could not join an
     IPv4 group. Both corrected.
  3. Media keys on windows-2022: not ours. That server gives them to no player, Windows' own included (trial 51694388890, MEDIA-HOST.md). The check presses the buttons through Windows' controls there; on Windows 11 and later the keys
     themselves must work. Real Windows 10: not checked.
- **The ARM gate** failed on both servers in 51674712225: `java_threads`, `pthread_kill` answered 38 (ENOSYS). A thread was known to senders of signals from its first system call on, and on arm64 a Java thread that only computes makes none.
  `ensure_thread` makes it known at once now (NDK-HOST.md "Java threads in libc").
- `SPEED` came: an app downloads as fast as Windows' own curl, near and far (20 MB from Japan 5.7 s and 5.7 s, from Australia 2.5 s and 2.3 s, windows-2025). So AntennaPod's pictures are not held up by the network's speed in AndroDos.

## 25 December 2026, night: an app that ended without a word (24 December, 23:30 UTC)

- **Found through the ads gate's failure on windows-2022 (51669065921):** the app ended with 3 and wrote nothing, at the moment four secure connections began together. `CRYPTO_MUTEX_lock_*` of BoringSSL calls `abort()` when the lock
  gives an error, and winpthreads 11.0.1 gives one (EINVAL) to a thread that uses a declared lock (`PTHREAD_RWLOCK_INITIALIZER`) for the first time while another thread makes it (`rwlock_static_init`).
  Reproduced under Wine with 4 threads: 58,000 failures in 20,000 rounds before, none after, three times. That this was the ending seen on windows-2022 follows from the code and the moment; the log itself names no place.
  It could touch any app whose first connections begin together. **Corrected** in `art/windows/java/thread_locks.c`, linked into every native module of an app's process (`scripts/thread_locks.py`), and into beta 16.
- **Such an ending now tells its place:** `ANDRODOS_ENGINE_FAULT code=abort ...` and the calls before it (`tell_abort` in `framework_probe.cpp`), which the program's reports and `crash-symbolize.py` already read.
- **A processor's core that a waiting thread took** (Chromium's ninth run; BROWSERS.md): corrected, and `threads-rest` and `file-times` passed on both servers (51682110084). In beta 16 too.
- The quick check has `first-locks` now. A new full gate of beta 16 follows; 51677517847 (683596c5, without all this) goes on, to find other faults early.

## 25 December 2026, night: four corrections before beta 16's gate (24 December, 22:50 UTC)

- **51673540255** (test app, both servers) found three faults, and the C library's quick check 51675525103 a fourth. All are corrected here. The fourth is seen right on both servers (51677202995, green: normal, full page heap and relative paths); the first three run in **beta 16's
  new full gate 51677517847** (`claude/blocking-research` at 683596c5):
  1. **`DnsResolver` with no network named** ended in "refusing to instantiate NETID_UNSET": `android_getprocdns` answered "none", where netd answers with the active network (`connectivity_host.cpp`, `ndk_net.cpp`). All other
     lookups passed on both servers (records, no such name, taken back, on the active network as Waze asks).
  2. **A `java.net` socket for packets waited for ever** after one of its packets reached a closed port: Windows tells that in place of a packet, `poll` said "there is one", and the read after it waited. Linux tells a connected
     socket only, and so does AndroDos now (`tell_unreachable` in `owned_sockets.cpp`); `DatagramSocket.disconnect()` did nothing and works now. `packets()` in Names.java checks before, while and after connecting.
  3. **Media keys on Windows 10** (windows-2022): the app's window kept them (MEDIA-HOST.md). On windows-2025 every button works.
  4. **A native thread that ends** worked on its Windows stack before the stack's bounds were put back, so a deeper call there ended the process (seen under full page heap only, on both servers; `finish_child` in `bionic_runtime.cpp`).
- **AstroWings4's correction, the C library's half, is seen on both servers:** `java-threads` passed in 51675525103 (stopped by `pthread_kill` thousands of times and ended). The app itself can only be tried by the owner.
- Disk of each app is read in 51669065921 (reported and arm64 apps so far; A6-PERFORMANCE.md once the regression apps are there).
- 51674712225 (4e02e07e) cannot pass for the first two. It goes on until its build is ready, for Chromium's ninth run.

## 25 December 2026, night: beta 16 takes everything (24 December, 22:15 UTC)

- **Beta 16's full gate is 51674712225** (`claude/blocking-research` at 4e02e07e: that branch with all of this one up to 0e00102f). The gate before it, 51669065921 (f4b4d176), cannot pass: `media_run` of the test app stopped with
  a TypeError of its own (`wait()` answers True, not what it waited for), after Windows had shown the song and that it plays, on both servers (seen in 51660641417). As a new gate was needed anyway, the two corrections below went in.
  If they break something, 690c3b11 is beta 16 without them.
- **51673540255** runs the test app of 51669065921's build with that check corrected: the buttons, Waze's way of looking up names, java.net's packets, `SPEED` (AntennaPod).
- **AstroWings4** (the owner's file, 2.2.11): cause found. Unity's collector stops each thread with `pthread_kill`; threads that Java started were not in libc's list, and libc ends the process for an unknown one. They are in the
  list now and end as `pthread_exit` ends a thread (5816a8f2; NDK-HOST.md "Java threads in libc"; checks `ndk_java_threads`, `java_threads`). `ld-android.so` changed on purpose: its hashes are recorded for both processors
  (built twice with the same result for x86_64; the arm64 one built once, in the session). **Not run on Windows yet.**
- **The C library's quick check** (`bionic-libc-windows.yml`) had not run since 14 December and did not build any more. It does now, and stops and ends threads that libc did not start (`java-threads`).
- **Chromium, the eighth run** (51669791500): first screen in Hebrew on both hosts, then an empty `eglCreateSyncKHR`. EGL fences are made now (BROWSERS.md, `egl_fences.h`, check `ndk_fences`). **Not run on Windows yet**; the
  ninth run is `diagnose_only=browsers` on the build of 51674712225.
- **Metrolist's account window** is whole on both servers (51660641417, all four runs; REPORTS.md).
- **App files for checks** never go to GitHub: the owner's rule. They stay in the cloud session. Aptoide's public service answers without a key, but has old versions, and its YouTube is not signed by Google: compare the signer first.
- **Next:** read 51673540255 and the quick check; when the build of 51674712225 is ready, Chromium beside it; then RELEASE-STEPS for beta 16.

## 24 December 2026, night: where things stand (21:10 UTC)

- **Beta 16's full gate: 51665519195** (`claude/blocking-research` at 46cdb1ef, a superset of this branch). 51660641417 (0bff4b47) is the same without the resolver work and tells of the rest earlier. The section below names
  older runs; 51657967521 was stopped after its build.
- **Seen on both servers:** the taskbar keeps AndroDos's icon through an update (25 of 25 pictures, 51657843307). X hides the manager next to the clock, and the icon, its menu and a second start work
  (51661165941; its last step, ending with Windows, was the test's fault: Windows' own Restart Manager asks now, and every step passed on both servers, 51663773780). Reported apps 51656171690: 10 of 10.
- **Written, waiting for that gate:** a dialog as wide as its parent (Metrolist's account window was one pixel wide, `HostWindowSession`, 5fc20dcb); the buttons of headphones and keyboards
  (`engine/src/media_controls.cpp`, `media_run`); Java's `DnsResolver` and the descriptor listeners of `MessageQueue` (e0c09173, `names_run`), which Waze uses.
- **Java sockets for packets did not open at all** (found in the log of report 44, YouTube, 24 December, 22:00 UTC): `IP_MULTICAST_ALL` was refused, so each `DatagramSocket` ended in a SocketException. Corrected with multicast
  groups (`owned_sockets.cpp`, `os_more.cpp`, `bionic_runtime.cpp`); `names_run` checks both. Gate 51665519195 (46cdb1ef) was built without it and must fail in `names_run` for that reason; the gate after it, 51669065921 (f4b4d176), has it.
- **Waze's missing route: cause found** (24 December, 21:40 UTC; REPORTS.md). Its server can switch Waze's connections to `DnsResolver`, with no second way when that fails. The owner's log of the morning shows
  connections to its servers and no `DnsResolver`; the log of the evening shows its answering thread and no connection left. The correction is e0c09173. The gate 51665519195 asks without a network named; a step with
  Waze's exact question (`onNetwork` in Names.java) came after its build and runs in 51669065921. A route itself can be seen only by a user with Waze.
- **AntennaPod's pictures** (the owner's report, 20:31 UTC): on their PC downloads stop in the middle (HTTP/2 streams time out). On both servers the same podcast shows every picture within 15 seconds (51662994160). `names_run` now
  measures how fast an app downloads beside Windows' curl, near and far (`speed` in the report, no condition). Next: read it; if AndroDos is slower, find where; if not, the pictures (up to 2.7 MB each) and the line.
- **Beta 16's manager passed whole:** 51663773780 (d8376e5d), both servers: manager, single Setup, update, store, and the accessibility audit (55 screens in each of three languages, none with a finding). Its
  artifact AndroDos-0.2.0-beta.16-windows-x64 is not the release: the engine's gate comes first.
- **Waze's file:** the owner uploaded it into the session of 24 December; it was read there and is lost with that session. This session may not make releases in androdos-reports, so Waze did not run on Windows here. It is only for a check: never into this public repository or an artifact of its runs, which others can download.
- **Chromium, the seventh run** (51663954886): its own window with its toolbar is made now; it ended at Android's surface control, which it is told to leave alone since (BROWSERS.md). The eighth starts beside the gate when its build ends.
- **microG on disk:** about 108 MB, once for all apps, and its data; turning it off deletes both.

## 24 December 2026, late evening: where things stand (20:10 UTC)

- **Beta 15 is published** (24 December, 19:35 UTC; the section below).
- **Beta 16 = branch `claude/blocking-research`** (numbered 0.2.0-beta.16, engine 0.2.0.15): the blocking, everything of this branch up to d0c59a82, and a setting for X (hide the manager next to the clock,
  `Services/ClockIcon.cs`, `scripts/close-to-clock-windows-tests.py`). **Its full gate 51657967521 (7e165f0c) runs**; beside it, on its build, Chromium. The manager with the new setting: 51658461965.
  Left after a green gate: installer with 40 minutes, pins (`pin-windows.py` pins the store fixture too), manager run, identity with `taskbar-*.png` of the update test, release.
- **Setup's icon in the taskbar** (the owner's picture, update 14 to 15): made again on both servers (51657194222: a window that does not answer gets the icon of its class, and without one the general icon);
  corrected in `packaging/androdos.iss`, watched by `scripts/setup_windows.py` in the update test; first run 51657843307.
- **Browsers:** the sixth run 51655220351 ended in `AndroidBitmap_lockPixels`; corrected in d0c59a82 (BROWSERS.md), needs a new build (the gate above has it).
- **Metrolist** (the owner, 24 December): the window behind the account button is dark and empty; and from clip to song takes long. 51657840038 presses both (`diagnose_only=reported com.metrolist.music`
  runs one app alone). Metrolist's code: the content of that window fades in (`PopupMotion.kt`, alpha from 0 to 1 in the layer).
- **Written, not run on Windows before that gate:** sign-in in two steps (57076bc8), a store app that installs another (12fd6af1).
- **Reported apps with Clock and Forkgram:** 51656171690.
- **Disk of each app:** the matrices write it from 5ace0f1 on (`disk` in report.json: with one APK as installed, and with two as before beta 13). Read it in the next full gate.
- **Open with the owner:** whether "sects" gets a switch without a list to rely on (asked twice; not to be asked again unprompted).
## 24 December 2026: beta 15 as it ships

Published by 51653929549, tag at 769da0e; the update is offered to the managers. Full gate 51625691797 (5292d8c) green on both hosts; engine Setup 0.2.0.14 with 40 minutes 51643540339 (docs/STABILITY.md);
manager, single Setup, update, store and the accessibility audit (49 screens in each of three languages) 51651012239 at 85deea5. Identity in the files and in pictures of
both hosts: the icon of the Setup and of AndroDos.exe, 0.2.0-beta.15 / 0.2.0.15, publisher AndroDos, (c) line, removal entries.
Not checked: a real Google account, a real push from Google, Windows' own Hello box, joining a real Wi-Fi network, and the reported apps themselves
except Metrolist's pictures; the owner tries them on their PC. Browsers made from Chromium do not work in it (the branch has their corrections, for beta 16).

## 24 December 2026, afternoon: for beta 15, on the branch, not run on Windows yet unless it says so

- **Blocking: approved by the owner on 24 December** (tasks 15, 19): the plan's five recommendations; kinds adults, gambling, dating, violence, drugs, fraud and malware,
  sects, crypto, and **ways around (VPN, proxy sites, secure DNS), which the owner first left open and added later that day**; no explicit word names the first kind, which is "adults" everywhere. Work stays on
  `claude/blocking-research`. Stage 1 (ads) is written there at 66fcb03, with beta 15's corrections merged in; its first Windows runs are 51608429025 (gate without the
  reported apps) and 51608433031 (the program). The program's run failed on 2022 for one thing: the check's list of screens lacked the question about ads (corrected, 132e0bf, run
  51609443033). Written since: the ads gate (`scripts/ads-windows-tests.py`, `diagnose_only=ads`, needs `diagnose_fixture=true`),
  and **stage 2, whole** (362b350): kinds of sites, my sites, Cloudflare only after agreement, the pages that say why, safe search, the privacy text, the sites gate
  (`scripts/sites-windows-tests.py`, `diagnose_only=sites`); how it works is in that branch's `docs/SITES.md`. Running: the full gate of both stages (51614877224 stopped at the ads fixture: the checksum of an empty library was that of another repository; corrected and started again) and 51614873399 (the
  program). "Sects" has no switch: no list can be answered for, the owner decides. **Stage 3 is written too** (ff2a524, 2f34ceb): browsers, VPN apps and chosen apps are not added and not opened, and the lock is written by reg.exe under HKLM after Windows' approval; the program with pictures runs in 51617765895. The settings of stage 2 passed on both hosts (51614873399). The real lock passed its test on both hosts there. The ads check first stopped before it ran an app (51617154790: the fixture's line ends on Windows; corrected in 0c309ce): **51618856391: passed on 2022** (four kinds of Google's test ads come without the blocking, none with it, the app goes on; pictures looked at); on 2025 Google sent
  an ad with a video, which asks for OpenGL, and the check had not staged ANGLE as the product has it: the app ended (exit 134). Corrected in 1a599c9. **51608429025 fails its WebView gate on both hosts**, where
  beta 15's own gate passes it: something of the branch's ad checks in the page; 51620463918 (`ads,webview`) told: **the ads gate passed on 2025 too**, with OpenGL;
  in the WebView gate the ads were refused, but the check had filtered the lines that say so out of the log. Corrected in 740d74e; 51622546133 passed on both hosts. **Beta 15's gate 51612424991: the location gate
  failed on both hosts** in its store run only: `install-answer.py` wrote its answer with a CR, which the manager (`AppInstalls.cs`) does not, so "cancelled" was read as something else. The location, Wi-Fi and Hello
  runs were right. Corrected in 292a835 (a check's file only), run alone in 51623497915: passed on both. **Its microG gate failed on both hosts at the map only** (51624354489): the class path fix works, microG's map library loads now, but the check had
  not staged ANGLE as the product has it (`eglGetDisplay failed`). Corrected in 5292d8c, run alone in 51625664250: **passed on both, the map is drawn with its streets, names and marker** (pictures looked at); **beta 15's full gate is now 51625691797**. All its app matrices (regression, reported, arm64) passed on both. The blocking branch's sites gate failed on 2025 in 51618882976; 51628561718 ran it alone: by the lists, by Cloudflare and with Cloudflare cut off the sites are refused, safe search and YouTube's restricted mode are on;
  the check itself had three faults (the native library not loaded, English titles where the app is in Hebrew, a page's request that cannot tell a refusal from an answer). Corrected in bbdd343; **51629307761 passed on both hosts**, and the pages of a refusal were looked at. The blocking's full gate waits for beta 15's release: then main is merged into
  the branch, the version becomes beta 16, and one gate runs for all three stages. Beta 15's older gate 51612424991 has ended: nothing but the two corrected checks failed on either host.
  Browsers run again on that build in 51630952675. The system apps gate (accounts, push, refusals) passed on both in 51612424991. 51608429025 (stage 1 alone) was cancelled, a later gate replaces it. The manager of the blocking
  branch passed again on both hosts in 51620750211, and the pictures of the locked settings were looked at. The full gate of all three stages, 51618882976, has neither correction and is used for
  its build. The program with the lock: 51617765895 passed on both hosts; 51620750211 has clearer words in "My apps". Next: read these runs; stage 4 (silence in sound ads) is only to be looked at. The microG gate failed too in 51593429583.
- **Read this first (15:20 UTC): the gate 51593429583 (f12da79) is read to its end.** Passed on both hosts: reported apps, ARM apps, the 50 regression apps, window modes. Its last two
  faults are explained and corrected, not run: (a) **maps of microG in an app** (`unwrapTyped` missing): run-app gave the runtime the app's APK as `java.class.path`, so the runtime's own
  class loader knew the app's classes, and microG's module loader (`FilteredClassLoader`) got the app's `ObjectWrapper` in place of its own. The path is `.` now, as in a phone's
  process (`framework_probe.cpp`; check `as_android_class_loaders`). The rest of the microG gate passed. (b) The filtered gate: all the app's checks were right; the proxy counted
  connections, and an open one carries several requests; it counts requests now. Beta 15 needs a new full gate, started after this was written.
- **Earlier (14:40 UTC): what the gate 51593429583 (f12da79) said.** The memory work holds: the reported and the ARM apps passed on both hosts. The gate is red for four
  things, so beta 15 needs another full gate, which then also carries the pictures. Corrected, not run: (1) WebView gate: the site of the redirect check
  (`www.iana.org/domains/example`) now goes over http and back to https; the engine told the app rightly, the check knew one address only; it now asks the site itself.
  (2) App patterns on Server 2022: the dot was not on the taskbar button; both window icons change now (BACKGROUND-HOST.md). (3) Location gate: a store app was refused
  `REQUEST_INSTALL_PACKAGES`, because its level is signature and only an app op stands for it on Android; the manifest's request counts now (`HostPermissions.requestsInstalls`).
  (4) The filtered gate failed on both hosts; its log is there only when the job ends. `diagnose_only=location` exists now.
- **Metrolist's missing pictures: corrected and seen on both Windows versions** (51612424991, reported apps, with and without the GPU: the home screen has its pictures). To add to beta 15's lists of changes in the pin commit
  (`docs/update-notes/0.2.0-beta.15.*.txt`, last line; `docs/RELEASE-NOTES-0.2.md`). The clip that cannot be played is still open. How it was found: Seen on Windows too (51589038497, 2022: texts of the
  web, no picture). `ImageDecoder` of a file answers "Not supported on Windows" in Android's own source, and the app's picture library (Coil 3) reads its cache that way; the
  same for content addresses, and `BitmapRegionDecoder` of a descriptor. `windows/images_check.cpp` `AndroDosGuestFileData` reads the file now; still to write: a check in
  `samples/art-apps` (a file, a part of a file, a content address, `decodeFileDescriptor` twice on one descriptor, a region). **Not in the gate 51593429583** (f12da79),
  so not in beta 15 unless that gate has to run again. Its owner's other two complaints (clips of low quality, "cannot play the clip") are not explained by this.
- **Read this first (13:40 UTC): the memory work of 1b17eb8 and aee4793 broke the start of every app's runtime, and is corrected.** Seen in 51580185400 on both hosts.
  (1) The compiled boot image was refused in every process, so apps ran without it (`ANDRODOS_BOOT_IMAGE loaded=0`; `mprotect ... failed`): the memory ledger allowed no
  code in a range of which a part was given back. (2) An app whose dex files are stored uncompressed ended at once (`Check failed: !IsReadOnly()`: OpenGrind, Chromium).
  (3) Both halves of the heap were still taken for a moment, so every app's peak read 844 MB. (4) `ndk_seals`: a write inside a memory file with sealed size was refused.
  (1) and (3) are reproduced and corrected under Wine with `memory-probe` (72 checks; 1 failed before); (2) and (4) are corrected from the source, not run.
  The gates 51586841812 and 51588663750 carried these faults and were stopped. **Beta 15 is now the commit of the new full gate, with all work up to it**; what is said
  below of 5a76c75 as beta 15's commit no longer holds.

- **Manager and Setup with the account switch: passed** on both hosts (51554859240 at 71c7abd). The full gate 51554859680 at 71c7abd was running when this was written.
- **Notifications of closed apps** (8b833ff engine and host, f57e280 manager and Setup). The third switch under the Google account, off by default. The whole
  way: microG stays (`stays` in the manifest) -> a pushed message for a closed app -> the hub runs `AndroDos.exe --wake APP_ID` -> `run-app --start-hidden` ->
  the message is delivered -> the app ends 60 s after it has nothing to do. `AndroDos.exe` has a `Program.Main` of its own now with `--wake`,
  `--background` (the value in the `Run` key) and `--end-background` (Setup, uninstaller). Checks: `push-closed-app` in the system apps gate (the engine's half, with a
  launcher of the test), step "notifications of closed apps" in `combined-setup-windows-test.py` (the program's half; its start of an app is checked only
  once the Setup carries an engine with `wakes_apps`, and the step's record says so).
- **A sign-in in the Windows browser returns to the app** (BACKGROUND-HOST.md "A link that comes back"): engine event `link`, `HostTask.link`, `AppLinks.cs`.
  Checks: run `link` in `apps-windows-tests.py`, the registry in the manager's unit tests on Windows, an address of an app that ended in the Setup's test.
- **The dot** of a notification that waits, on the taskbar button, the icon beside the clock and in AndroDos (766f945; BACKGROUND-HOST.md "The dot").
- **Fonts of the world's scripts** (5630942): the owner's report of "NO GLYPH" boxes in Bank Leumi's list of languages. The language was Amharic; most scripts
  had no font. 30 more fonts, 41.7 MB. What they cost at an app's start and in memory is **not measured**.
- **Three faults the owner saw on their PC** (24 December): Wikipedia's lead picture and AntennaPod's covered player are written (WEBVIEW-HOST.md "Views over
  the page"; checks in the web gate, not run yet). **Moovit in English:** the installed file had no Hebrew part (install record of report #26: 35 APKs, parts `en`
  and `fr` only; "Metro Language" inside Moovit is the language of the stops' names). The install screen now says so before the installation, and parts for all
  languages of Windows are kept (BUNDLES.md). Where a file with Hebrew can be had is not known.
- **Ads, adult sites and sound ads** (tasks 15, 19): at the owner's word (24 December) all of it is on the branch `claude/blocking-research`, also the blocking
  by names that was written (3ce3d41, taken back here). The owner gets a plan first and decides; nothing of it comes to this branch before every check passed on
  Windows, with a check that the apps that worked still work.
- **Item 6 of the goal, first half, written after the gate's commit (5157be2):** a picture file in the webcam's place, for one app (`CAMERA-HOST.md`; App details,
  Camera, "Choose a picture"). Unit tests on Linux; the camera gate puts a picture in and takes it away while a preview is on, and the smoke run decodes a
  sideways photo, a see-through picture and a large one: neither has run on Windows yet.
- **Item 6, second half, also after the gate's commit:** the PC's Wi-Fi for apps that set up smart devices (`art/framework/WIFI-HOST.md`): the network's name, a
  scan, joining a device's network after the user's Yes and going back, Windows' list of networks for `ACTION_WIFI_SETTINGS`; and `privateNetworkClientServer`,
  without which apps did not reach devices on a home network that Windows calls private. The location gate has the runs `wifi` and `wifi-denied` with made-up
  networks. **Windows' own part cannot run on a hosted runner: the owner's PC with Wi-Fi and a device is the only proof.**
- **Item 3, written, not run on Windows:** apps trust the certificates that somebody added to this PC's Windows and use Windows' proxy, exceptions
  and scripts (`art/framework/FILTERED-NETWORK.md`). AndroDos brings no filter's certificate. New gate: `scripts/filtered-windows-tests.py`
  (`diagnose_only=filtered`), with a filter of its own.
- **Item 5 of the goal, written after the gate's commit (5157be2):** an APK that is a split, or a base without the parts it asks for (`isSplitRequired`,
  `requiredSplitTypes` against `splitTypes`, as Android does), is refused with words that say what to download; the warning about another signing key shows for
  every file, not only for one from a site, and a file with another key than the installed app's cannot be confirmed. Unit tests on Linux; the
  screen itself has not run on Windows. AndroDos knows the developer's own key only for IzzyOnDroid's apps: for WhatsApp and the like there is nothing
  to compare with before the first installation.
- **Setup's test failed** at 1851783 (51564194644, both hosts): the test looked for the engine in the wrong folder (`engine\` was missing), also in the check
  that the uninstaller removes it, which therefore checked nothing. Corrected; what comes after that step has not run yet.
- **Telegram, digits typed quickly are mixed up** (the owner, 24 December): each typed character now goes to the field that has the focus at that moment
  (WINDOW-HOST.md "Text typed over two fields"; check at the end of `pad_run`). Cause read from the code; not run on Windows yet.
- **Metrolist on the owner's PC** (24 December): no picture from the web is shown (artists, albums, player) while music plays; the owner has **no** internet filter.
  Clips look like 360p; its "automatic" quality is at most 720p and follows the speed it measures (from 2 Mbit/s 720p, below that 480p); "לא ניתן לנגן את הקליפ" is its
  own message. Cause not known. Metrolist 14.1.0 (IzzyOnDroid) is in `app-reported.lock.json` with the internet: run 51563668342 is to show whether the pictures come.
  **Quality, found in its source (24 December, evening):** automatic is also bound by the size of the app's window (`getDeviceDisplayMaxVideoHeight`: below 1280 pixels on the long side
  480p), as in a small window on a tablet; AndroDos tells the window's true size. The user can set "Music video quality" in its settings to 1080p. Not tried on Windows.
  **"לא ניתן לנגן את הקליפ", from its source (24 December, night):** the app says it when YouTube gives no stream with a picture, when its search for the clip failed, or when
  preparing it failed (`AndroidVideoModeController`). Before it asks, it answers YouTube's own bot check in a page without a window, in its service `PoTokenService`
  (17 s to start, 35 s in all). Such pages work in AndroDos (WebView gate, `detached_*`); whether this one passes is between the app and YouTube, and AndroDos does not touch
  that check. The app writes no reason to its log in a release build, so the cause of one failure cannot be told from a report.
- **Item 3's first Windows run found a fault** (51573066661, Framework gate, both hosts): where Windows has added certificates the app could not read the folder with
  them (no ACL for it), and then trusted nobody: every HTTPS address failed. Fixed after 33d854b; gates 51573066661, 51577159241 and 51579967636 fail there.
- **Item 7, Chrome, written, not run on Windows** (`art/framework/BROWSERS.md`): the crash of report #35 is `F_GET_SEALS`, now there; Chromium's one-process mode by
  its own switches file. Test: `diagnose_only=browsers` + `app_reported`, Chromium's own x86-64 build. Needs a build with this code (not 51568594879).
- **microG's sign-in page did not open** (51577960563, 51579470956, both hosts): the page redirects, the bridge stopped that for `shouldOverrideUrlLoading`, the app
  let it go on, and the load asked for then never started. **This holds for every app with a WebViewClient and a page that redirects.** Corrected (4be680b): such a load
  waits for the stopped navigation's end, and is asked for again when it does not start (WEBVIEW-HOST.md "Navigation"). **Seen on both hosts:** Google's own page, in
  Hebrew, loads to its end (51581154822: `stopped error=14 waiting=1`, then `finished http=200`), and the web gate with its new check `redirect` passed
  (51581169390). The microG gate itself still failed there on a wrong measure of the test's (the page against what is under it: both white); it now looks for
  Google's own blue, for the end of the loading, and types a name into the page. Nobody has signed in: that needs an account, the owner's.
- **Beta 15 is numbered** (e612053, engine 0.2.0.14, lists of changes in three languages). Its manager run is 51584935265, at
  that commit; its first full gate, 51584932023, was stopped for the three corrections of the filtered network gate (5a76c75), and the full gate at 5a76c75 is
  **51586841812**. `installer-windows.yml` and the merge take 5a76c75; later commits of the branch are the version after. When both pass: RELEASE-STEPS.md from step 5. The lists promise only what the gate checks; what fails in it comes out of them first. The older
  gates 51568594879 and 51580185400 fail on faults that are corrected since; they are read for their other results (51573066661 and 51577159241 were stopped).
- **Push to a closed app and system apps in processes of their own passed on both hosts** (51568594879, step "Run system apps in processes of their own").
- **Item 9: file descriptors between processes, written, not run on Windows** (19e1880, SYSTEM-APPS.md): files, pipes, socket pairs and SharedMemory go along in a
  call to a system app and back. The checks `fd_*` of the processes gate show it; it needs a build with this code.
- **Item 9, the same way: maps of microG in an app** (50639a5: a system app's native libraries lie beside its APK in the shared `/system`, unpacked once by
  the engine; checks `package_code` and `map`), **addresses given between packages** (a13f5a1; checks `address*`), and **no second hash of a system package at
  each start** (about 0.5 s with microG). Build and gates of 50639a5, without the last two: 51588663750. None of it is in beta 15.
- **Browsers and Metrolist's pictures** on the build of 51580185400: 51589032082 and 51589038497.
- **The microG gate passed on both hosts** (51583239823): Google's own page opens in Hebrew and a name typed into it is there. Memory with the sign-in screen open:
  microG's screens 378-384 MB working set and 1.2 GB committed, its service process 254-258 MB and 1.08 GB (before the memory work of 1b17eb8).
- **Waze's crash is the one found** (#40): the new check `thread_ends` ended the app on Windows with the library from before the correction, with the same two lines of
  thread.cc as in the report (51583107659, a diagnostic run on an older build). That it passes with the correction, the full gate has to show.
- **The app patterns gate's first run with the new parts** (51568594879, both hosts): links that come back, inotify, the typing order, the dot on the icon and
  Windows 11's taskbar passed. It failed on: the dot on Windows 10's taskbar (Server 2022; the call is refused there, now drawn into the window's icon,
  BACKGROUND-HOST.md); **the address of a link in the host's record**, so in a run's log and a report (HostLog keeps no more of a link than scheme and host
  now); and two faults of the test's (8 activities, a screen that waited for its user). Corrected, not yet seen on Windows.
- **Reports read:** #32 Metrolist: the crash is of an older engine (the stack of 984 KB), the app shows its own crash screen once more at the next start. #37 Block Blast:
  `libnesec.so` (NetEase's protection) ends the process itself with 255; an app's own protection is not bypassed. #38 YouTube "EXTENDED" (a changed
  YouTube): wants Google services, `Failed to fetch kids onboarding status, finishing the App`; to be tried again with the shared microG. #39 AstroWings4 (arm64, Unity):
  SIGABRT inside libil2cpp.so, cause not known. #33 Anker soundcore: the file is packed (`s.h.e.l.l.A`, `libexec.so`); its protection puts the real code
  in place through the insides of a phone's ART, and here the empty constructor stays, which the verifier refuses: not bypassed. #34 Otzaria (Flutter): crash
  at address 8 inside libflutter.so right after `inotify_init1` was refused as missing. **inotify is written now** (`bionic_inotify.inc`, check `ndk_watch`, the
  check itself passes on Linux; not run on Windows yet); that it cures Otzaria is a guess until its file is run. #35 Chrome 159 (arm64): SIGTRAP, a check of
  its own in libchrome.so fails in the browser process: with goal 7. #36 Docs: no crash; wants Google services (`SERVICE_INVALID`) and closes itself: with the
  shared microG. Telegram: no report came.
  **#40 Waze** (arm64, beta 14; it reached the map and the trip's screen): a thread of Waze's own ended without `DetachCurrentThread` and ART ended the process. On
  a device ART's check never runs (it keeps itself in a slot of bionic's TLS, not in a thread key). Such a thread is now detached at its end
  (`leave_java`, app_native.cpp; check `thread_ends`). Not run on Windows yet. Waze also took 5.9 GB of memory (working set 5.1 GB) in 72 seconds: cause not known.
  Its Java heap was small (35 MB live), and its log does not say what the rest is. Since 24 December the engine writes `ANDRODOS_APP_MEMORY_LOOK` when an app
  passes 2.5 GB and each GB after it: kinds, sizes and counts of its memory (app_memory.cpp). The next report of Waze will show it.
- **Item 4, memory: 1,143 MB committed for an app before, 289 MB after (median of 32 real apps, both hosts, A6-PERFORMANCE.md); disk not measured yet** (1b17eb8, aee4793, 1ca740b; A6-PERFORMANCE.md "Memory of every app"): the Java heap takes memory as it is
  needed and is no longer written over at every collection, the boot image's vdex files are shared, an app's libraries are unpacked once and not at every start. Before:
  1,104-1,210 MB committed, 604-717 MB peak working set (51554859680). Gate 51574833989 (at aee4793) stopped in the build: the list of verified
  patches in `art-vm-windows-java-build.py` lacked the new `memory` group; added. After: the next gate. Then: install sessions.
- **Windows Hello, written, not run on Windows** (`art/framework/HELLO-HOST.md`): `BiometricPrompt` through Windows Hello as a weak sensor, no keys. Runs `hello` and
  `hello-windows` in the location gate, with a made-up user; **Windows' own box can only be seen on a PC with Windows Hello, so on the owner's.**
- **Manager run 51573070087 (ea511aa) passed on both hosts:** 47 screens in 3 languages without a finding, the Setup test whole, the unit tests with item 5's messages.
  Item 5's exact words have pictures from the next manager run on (screens "install, a part of an app", "install, another signer, asked by an app").
- **Installing from a store app, written, not run on Windows** (`art/framework/INSTALL-HOST.md`): sessions and the older way end on AndroDos's installation screen.
  Runs `install` and `install-none` in the location gate, unit tests for the manager's half (109 pass on Linux). Missing: the store does not see what it installed.
- **No real Google sign-in was done by anyone yet.** The account chooser was checked with made-up accounts; whether Google's page shows is not known (the test's picture could not
  show WebView2; corrected in 17bdc45, its first run 51573356892 stopped earlier because the old build lacks the new fonts). To be run again on build 51568594879. The owner
  asked for a picture of a real sign-in: that takes a real account, so the owner's own PC with the beta.
- **32-bit apps:** the owner asked for them on 24 December (Angry Birds: `x86` and `armeabi-v7a` only). Task 18; the way to examine first is in
  ARM-TRANSLATION.md, "Next" 4. Nothing is written yet.
- Next: the full gate at the branch's head, its pictures (`background-dot-*.bmp`, `processes-choose-*.bmp`, `shared-*.bmp`) and microG's memory, then beta 15.

## 24 December 2026, midday: shared microG for beta 15

Branch `claude/kind-galileo-0s7kix`. Reports were read first: none new.

Done, and checked only on Linux (host Java compiles, manager builds):
- **Accounts:** an app that asks for "the account" of several gets Android's chooser (`HostAccounts.choose`), also for one it does not see yet.
- **Before the user agreed:** `addAccount` is refused, and the app's window says for 7 seconds where to turn it on (`HostAccountManager.Added`).
- **Time limits** for microG's requests to Google: 20 s to connect, 45 s to read (`HostMicroGNetwork`). What microG sends is not changed; its
  registration holds phone details that it makes up, and the agreement and the privacy policy say so.
- **Engine:** `etc/microg.xml` in a system folder, capability `microg_settings`.
- **Manager:** `MicroG.cs` writes a version 2 manifest and microG's settings file, and turns an existing installation into it without a download; the
  switch "חשבון Google והתראות" (off by default, own agreement, only while no app runs, turning off deletes the accounts from the PC).
- **microG gate:** the refusal, then microG's sign-in screen opened directly and Google's page photographed. Nobody signs in.
- **Privacy policy and the texts in the program**, three languages, dated 24 December 2026. The new screen is in the accessibility walk and the smoke run.
- **Files between processes are not needed for this version:** microG's font provider asks for `Roboto-Regular.ttf`, which our /system does not have, so
  it gave no fonts in beta 14 either.
- At the owner's word two rules were deleted from the documents (24e3e1c and after): about a claimed telephone, and about Play Integrity.

Next, in this order:
1. `MICROG-HOST.md` (still describes one copy in each app; the code names its section "Google account and push", which is to be written),
   `SYSTEM-APPS.md` ("microG uses it" of version 1; Limits), item 1 of `NEXT-SESSION.md`.
2. One full gate. Look at `processes-choose-*.bmp`, `shared-not-agreed.bmp`, `shared-google.bmp`, the memory of microG's process, and in the manager's run
   `*.settings-microg-account.png` and the dialog of the agreement.
3. Beta 15 by `RELEASE-STEPS.md`. A real sign-in with a Google account can only be tried by the owner; whether Google accepts it is unknown.

## 24 December 2026: beta 14 as it ships

Full gate 51511075723 (f22636a) green on both hosts; engine Setup 0.2.0.13 with 40 minutes 51525946984 (docs/STABILITY.md);
manager, single Setup, update and store 51533638274 at d49c874. Identity in pictures and in the files on both hosts: the icon of the
Setup and of AndroDos.exe, 0.2.0-beta.14 / 0.2.0.14, publisher AndroDos, (c) line, Start menu link, removal entries.
Not checked: the apps of the reports themselves (Leumi, Moovit, Otzaria, Candy Crush); the owner tries them on their PC.

## The video gate, read again from the logs (24 December 2026)

Until 69d51e2 (23 December) the MediaPlayer step had `continue-on-error`, so its green mark proves nothing in older runs. The results it printed do: in
all 16 full gates from 51251449856 to 51511075723, on both hosts, the CPU and the GPU pass have no failures. 51234057699 passed as well; between it and
51251449856 came 51236357157, a build whose runtime did not start, so no video played there. Many of the 16 were red for other tests, 51268842965 too (the ARM matrix).

## Where it stands (24 December 2026, 09:40 Israel)

- **Beta 14 is published** (publishing run 51536536330, tag on 301cce2) and offered inside the program (checked from outside). Its content is f22636a.
  Nothing runs. The work goes on in a new conversation: docs/NEXT-SESSION.md.
- What follows on the branch is for the next beta. The gate before, 51488938201 (f2889d2), had failed in the `windows` jobs; these
  corrections passed on both hosts in 51504476884 (93b66d5: everything in it passed but the window modes, whose check lacked ANGLE, corrected in 8247beb):
  - `HostSoundPicker` crashed as it opened: `RingtoneManager.getCursor()` asks again at every call and starts before the first row. One cursor now.
  - Android's account chooser (new in beta 14, first run on Windows) was a dialog without a screen under it: drawn 48 pixels off, over the window's edge, and
    clicks missed it. It is a page now (`HostAccountScreens`). In its picture there the first account lies under the title bar;
    corrected after f22636a (no title bar, the title above the accounts), **not run yet: look at `processes-choose-account.bmp` in the next gate**. No user of
    beta 14 gets to this screen: nothing keeps accounts before the shared microG. The same fault remains for any app whose first screen has a dialog theme with a shadow
    (`HostWindowSession.relayout`, `parent == null`: the frame is the whole window, but the surface starts `surfaceInsets` before it). **To do**: such a
    screen needs a desktop window with an empty surface under it, as a child of which it is placed.
  - A sign-in screen that the user closed by its window never answered the app that asked for an account. `HostTask` answers now with "cancelled".
  - The framework window on the GPU, 2 of 4 runs on 2025: the fixture's sound check was still in `AudioTrack.write` when the runtime was destroyed. Only that
    test destroys it; an app's process ends without. The fixture's checks end with its activity now (`ResourceActivity.onDestroy`).
- **A window's new size** (owner's report with Candy Crush and beta 12, other apps too): for about a second the picture was stretched or squeezed.
  The desktop scaled the presenter's swap chain, and the compositor a surface's old frame, with different factors for width and height; and
  `ANativeWindow_fromSurface` gave a new window for the same Surface, so engines rebuilt their EGL surface. Now a picture of another size is fitted with one
  factor, black beside it, and held until the app has drawn (1 second at most): WINDOW-HOST.md "A window's new size". Runs `resize` and `resize-gpu` in
  `window-mode-windows-tests.py`, passed on both hosts in
  51509977308 (only this check, with the build of 51504476884): every picture kept its proportions, the new one after about 0.6 s, which is how late the
  fixture is on purpose. Gate 51493873985 had run them without ANGLE. Left: a game that takes long is seen in its old size at the side for a moment, and the
  desktop may stretch for a refresh or two before our first present.
- **Report #31** (24 December 2026, Hopon, beta 12): the crash (`Bad file descriptor` in `NativeSharedCounter.nativeTruncateFile`) is the DataStore fault of
  report #23, corrected for beta 14. The app itself will still not open: its copy protection (com.pairip) asks Google Play for a licence, finds none and
  shows its licence screen, as with MDY; that is not bypassed.
- **Legal texts in the program** (owner, 24 December 2026, for beta 14): no word there of a lawyer's approval, the rights are named once, in the window's
  footer, and the text is a laid-out document (`LegalDocument.cs`) and no longer a text box with a caret. The text can no longer be selected there.
  The translations still say that the Hebrew text binds. Only the program changed, so the engine's gate stays valid; windows.yml proves it.
- **Beta 13 does not go out by itself; everything of it is in beta 14.** Its gate 51470344631 (e42ddcb) failed on both hosts in two places; the reported,
  ARM and regression apps passed as far as they had run. A gate for each beta would cost the same hours twice. The two faults, corrected in 5a2ba85:
  - The framework's window on the GPU ran out of its 512 MB. The 8 MB of stack for an app's main thread (Waze) is the program's size, which Windows takes for
    every thread, and ART and the ELF runtime commit a thread's whole stack: 6 to 7 MB more for each thread, about 70 MB for a small app.
    `art/windows/vm/thread_stack.h` now says what a thread was made with, for both. `thread_probe.cpp` checks it with the program's size.
  - The sounds check: the fixture used request code 61 twice, so the answer of the battery page reached the speech check. What comes after it
    (the picker, the alarm behind a closed window) has not run on Windows before.
- **Beta 14** (engine 0.2.0.13, program 0.2.0.14): code, version, notes and lists of changes are written, on the branch. In it:
  - An update is told in a window that opens by itself, again after three days (`UpdateNotice`, `MainWindow.Updates.cs`), and an offer
    found earlier is shown at the next start too (`updates/offer.json`, its signature checked again).
  - Updates of the store's apps are told outside the store (`MainWindow.StoreUpdates.cs`, STORE.md): a daily look once the store was opened, a number
    beside "חנות", a mark on the app, "עדכן הכל".
  - An app's own icon whose files have no ending (Chrome: `res/ima` is a WebP): `ApkPresentation.IsPicture` reads the first bytes.
  - Apps' providers start by `android:initOrder` (Moovit, report #26, waited for itself for ever).
  - An app that never shows a window is known and can be closed, and an update closes the apps that run
    (BACKGROUND-HOST.md, "An app that never opens"). A report of "the app is still running" brings the running one's log.
  - `android_dlopen_ext` into reserved address space (Chrome, report #28; NDK-HOST.md). **Chrome still does not work:** it needs processes of its own.
  - RenderScript on the processor (Leumi, report #25; `art/framework/RENDERSCRIPT-HOST.md`; check `renderscript`).
  - Hardware buffers of images and bitmaps, EGL images of them, `Bitmap.Config.HARDWARE` that is not blank (Otzaria, report #27; GPU-HOST.md,
    "Hardware buffers"; checks `hardware_images`, `hardware_bitmaps`, `ndk_image_textures`, `flutter_image`).
  - ANGLE: contexts of one display that are current on several threads (Otzaria on beta 12, report #29, a crash in libGLESv2). The state kept for D3D11 is
    one for the display; `source_patches` in `angle-inputs.lock.json` give it a lock and apply it again when another context drew last. The new check
    `contexts_on_threads` failed with the old library on Windows (run 51478025276); run 51478152929 passed it with the repaired one.
  None of the reported apps themselves was run; the owner tries them.
  **Running for it since 24 December 01:08 UTC:** full gate 51479570002 at 7d29855 (nothing but documents and a check of the program came after it);
  the program: 51478699009 failed only in the check of an app's menu (it expected a hidden entry), run again as 51479758464 at bf444c4.
- **The session after this one** starts from [NEXT-SESSION.md](NEXT-SESSION.md); the steps of a release are in [RELEASE-STEPS.md](RELEASE-STEPS.md).
- **microG in its own process:** account chooser and the sign-in screen's WebView (11a291a, 6a2fafb), not run on Windows yet.
- The owner decided on 24 December: apps are not made to look installed as programs of Windows. They open from AndroDos.

### As written at 01:20

- **Beta 12:** full gate 51431738767 green on both hosts (Bluetooth, classic too, against the simulated device); merged to main (dde5bc9). Setup with 40
  minutes of stability: run 51460534238. **Next:** `pin_windows` values into windows.yml on main, windows.yml on main, identity in pictures, pins in
  release-alpha.yml, docs-only commit, publish, then see that the job `offer` signed and opened the update (its first real run).
- **What people who run Android apps on a PC ask for most** (public user reports, read 24 December; compared with our code, no app of the list was run):
  1. Filtered internet: apps must trust Windows' certificates and use Windows' proxy (task after microG; the owner is asked whether to do it first). A store that the
     filter blocks must say so and not look broken.
  2. Paying in a cheque with a bank app: a camera that reads the cheque, a picture file as the camera's source, and for some banks a level (we have no
     sensors: `SystemSensorManager` lists none). A laptop's real accelerometer through Windows' sensor API is the truthful source.
  3. Pairing smart-home devices (air conditioners, vacuums): the list of Wi-Fi networks and a change to the device's own network.
     Ours: `HostWifiManager.startScan` answers false, a request for a certain network is not acted on.
  4. An APK that is only the base of a split app opens and closes at once. Ours: `HostPackageInstaller` refuses this for sets only; a single APK runs
     (SPLIT-APK.md, Limits). The program should say that parts are missing, before installing. Small.
  5. An app's saved data can be read by any other Windows program of the same user. Another product moved its data to a protected folder in an
     upgrade and users' apps disappeared: never move data without a migration that is tested from the previous version.
  6. Copies of bank apps that were signed again by someone else are in circulation: say who signed, and warn on an app whose known signer differs.
- **Beta 13:** full gate 51460369613 (e8ec5d3) failed on both hosts, so did 51451559059 (13b3a72) before it. What was found and changed:
  - `Framework-threads-quit`: since the quick end (6f85328) the framework's own preferences thread, which stays 10 s for the next file, was
    counted as left. `HostActivityLauncher.restPreferences` lets it end at once.
  - WebView gate, page without a background: the test kept the handle of a window that had rightly been replaced. It finds the new one.
  - Apps gate, sounds: the fixture waited for the end of an alarm sound that goes round by itself on Android too (SOUNDS-HOST.md). The host's player
    of a notification's sound was kept open while the notification stayed; it is given back.
  - Added: file names with `* ? " < > |` or a dot or space at the end (NDK-HOST.md, `file_names` in the apps fixture). Probably
    what YouTube needs (it names a database `<account>||.entitystore`); YouTube itself was not tried.
  - Apps gate, `package_lists`: the alias added in 6f85328 is the sixth activity; the fixture still expected five.
  - **Metrolist** (report #24, beta 11): first `StackOverflowError: stack size 984KB`, which beta 13's main stack should answer as for Waze; then
    `TileService.requestListeningState` met no `statusbar` service. The host now has `statusbar` (no system UI is connected: a tile never listens, adding
    one answers NO_STATUS_BAR_SERVICE), `consumer_ir` (no emitter) and `slice` (`HostSmallServices`; fixture check `services`). Metrolist itself was not run.
  Nothing else failed in the apps gate on either host. **Running since 24 December 00:30 UTC:** full gate **51470344631** at e42ddcb. Beta 12: engine Setup 51460534238 green
  with 40 minutes on both hosts, pinned on main (5c7de2e), the complete Setup is run 51470478361 on main; then identity, release pins, publishing. The program: 51464111144, green on both hosts.
- **Beta 13's sites in the store:** `windows.yml` 51461659255 and 51463004476 failed in the new check: a second download was
  denied without a word (fixed, 8b85401), then the check itself did not wait for the browser to forget its last click (6bed099).
  Both hosts passed the check in 51464111144 (against two small servers, not the real sites); its Setup jobs are still running.
- **Docs** (report #30, beta 12): no crash. It found no Google services, asked for an account (`addAccount: bind failure`) and finished. Waits for the shared microG.
- **After beta 13 (owner's decision, 24 December 2026): Google account sign-in and push notifications through microG.**
  Today microG runs inside each app (`MICROG-HOST.md` "Limits"): no sign-in screen, no push, nothing shared. Plan:
  1. microG as a system app in its own process (`SYSTEM-APPS.md` version 2): one account and one push connection for all apps.
  2. What version 2 lacks for it: account chooser and access dialogs, file descriptors between processes, broadcasts to
     an app that is closed (with the background work of beta 12).
  3. A fixture for each on both hosts. A real sign-in is the owner's to do.
  microG stays off by default, its attestation services stay removed, the install source stays true.
  To settle in it: the pinned microG has its device registration off, so sign-in and push need a switch the user agrees to; its waits
  for Google need a time limit and a message; apps load microG's map code into their own process.
- **Gaps found in our own code on 24 December 2026.** Order agreed with the owner: beta 12 and 13; shared microG together with (2);
  (1) before a wide release; (3); then (5) and (4). (1) apps trust only Android's own certificate list
  (`sandbox.cpp`, `cacerts`) and know nothing of Windows' certificates or proxy, so behind a filter that signs HTTPS itself they
  probably have no network (not tried); (2) a sign-in that an app opens in the Windows browser has no way back into the app;
  (3) memory is committed when it is reserved (`memmap/backend.cpp`), about 1.1 GB per app, more than it uses; (4) install sessions
  from a store app that runs in AndroDos; (5) `BiometricPrompt` through Windows Hello, as a weak sensor only.
- **Sites in the store** (docs/STORE.md, "Sites inside the store"): merged. APKPure on, APKMirror off by its switch in `SiteRecord` until its whole signed
  permission was seen. WebView2 shows the site, AndroDos takes only app files and checks them. Passed on Windows against small local servers, never on the real sites: the search
  addresses and file domains are from memory (`SiteStore.cs`); the owner tries them in beta 13.

## 24 December 2026: beta 12 as it ships

Full gate 51431738767 green on both hosts; engine Setup 0.2.0.11 with 40 minutes 51460534238 (docs/STABILITY.md);
manager, single Setup, update and store 51470478361 at 5c7de2e. Identity in pictures and in the files on both hosts:
the icon of the Setup and of AndroDos.exe, 0.2.0-beta.12 / 0.2.0.12, publisher AndroDos, (c) line, Start menu link,
removal entries. This is the first release whose in-app update is signed by release-alpha.yml's second job.
Not measured: the memory of a real app that goes on behind its icon (only the small fixture, 233 to 238 MB).

## 23 December 2026, evening: beta 12 (engine 0.2.0.11), how it was made

Asked for by the owner on 23 December, written by three agents, joined on the branch; checked on Linux and partly under
Wine first. **First full gate 51414713592** (cdd441e): on both hosts Low Energy, the background, minimising and the sound
did what they should; two steps failed on expectations of their own tests (the apps fixture has five activities now; a
Bluetooth permission the user has given stays given on a PC without a radio), corrected; the apps gate then passed in
the quick run 51428392661. Classic Bluetooth was merged after that. **Next:** the full gate at this head, on both hosts.
Memory of the small fixture off the screen: 233 to 238 MB working set after 5 and 60 s; a real app is still to be measured.

- **Bluetooth Low Energy** (central): a broker in the engine, fourth decision `bluetooth`, contract
  `art/framework/BLUETOOTH-HOST.md`; simulated device `ANDRODOS_BLUETOOTH_TEST`; the "Bluetooth gate" step. Classic
  (RFCOMM client sockets, search, pairing, which paired headphones are connected) is in since the first gate. Bluetooth goes on when the app is off the screen.
- **Apps in the background** (`art/framework/BACKGROUND-HOST.md`): for each app, the X can leave it running behind an icon in the
  notification area; off by default (`DATA_ROOT\APP_ID\background.txt`). Alarms, jobs and notifications go on while the PC
  is awake. Waking an app that does not run is a design only. The memory has to be measured before the beta (promised to the owner).
- **Minimised and hidden are one state** (`HostTask.Place`; WINDOW-HOST.md "Minimising", DEVICE-ACCESS.md "Off the screen"): the app
  is paused and stopped, the camera is off, the microphone and the location only go on. `moveTaskToBack` minimises. A full-screen
  window can be minimised and has a bar at the top edge (Ctrl+Alt+Home).
- **Sound** goes on in the next output device after one is lost (`ANDRODOS_AUDIO_TEST`, MEDIA-HOST.md).
- **Only a real PC can show**: a radio and pairing, headphones, the icon behind the arrow, Win+M, a screen reader on the icon's menu.
- **For beta 13** (owner's report, beta 11, a clock from F-Droid): there are no system sounds at all (default alarm, ringtone and
  notification URIs, internal MediaStore audio, ringtone picker), so an alarm may be silent, and every `android.settings.*` screen
  ends in one message. Being written; known limit in beta 12's notes.
- **Owner's reports of 23 December, 23:20-23:30 (beta 11):** Docs opens, finds no Google account and finishes itself without a word:
  the manager now says so (`LaunchOutcome.NeedsGoogle`, beta 12). Wikipedia showed a white page: OkHttp replaces a cache entry
  that another request still reads, and `MoveFileExW` refuses that (`AccessDeniedException` in the log). `replace_file.hpp`
  renames with POSIX semantics, for Java and for native code, with the check `replace_open_file` in the apps fixture:
  **engine change, for beta 13, not run on Windows yet**. Text typed in a field started lower and further in than its
  example (Padding counted twice, `Controls.xaml`): fixed in beta 12, measured by `AccessibilityAudit.Fields`.
- **Beta 12 is merged from e4b352b plus later docs only**: the engine sources after it (replace_file.hpp) are not in the tested engine.
- Privacy policy, section 9, says all of it in the three languages (new paragraphs, dated 23 December).

## 24 December 2026: beta 13

Run 51446997731 (7b7c6f2) was cancelled for the fixes below; the full gate of beta 13 starts again with them.

- **YouTube and every app with `@CriticalNative`** (report #15): such a native gets no `JNIEnv`, but the entry thunk swapped its
  first argument for the shadow table, so `UpbArena.jniFuse(JJ)` crashed in `libgoogle3.so`. `adr_entry_env` swaps it only when it is
  this thread's real `JNIEnv`. Check `ndk_critical`. More may follow in YouTube after this.
- **AntennaPod, streaming** (every Media3 player): `getDevicesForAttributes` answered null. Check `audio_devices`.
- **AntennaPod, notes over the screen before** (every WebView with a transparent background): the page's window is a real child
  window and cannot show what is behind it. It gets the colour that is behind its middle (WEBVIEW-HOST.md). Check `transparent_composed`.
- **Logs** (owner: they stay full, for finding faults, but personal details must not stay in them): `LogPrivacy.cs` covers mail
  addresses, passwords, tokens, cookies, the query of web addresses, phone and card numbers and positions as each line is
  written, and in reports; the logs go after 14 days (when the program opens) and with their app. Policy and settings say so.
- **Installing what is installed** (owner's report, Bank Hapoalim): the same file is not installed again, the program offers to open
  the app; another file of the same version asks before it replaces. Another version installs as before.
- **Gmail closes on Back** (report #10): no crash. Gmail itself finished its first screens, so Back closes the last one.
- **VLC in its television view** (report #16): VLC keeps `tv_ui=true` in its own settings since beta 5, when AndroDos had no
  touchscreen; the engine now answers touchscreen yes, leanback no. The owner turns it off in VLC, or removes and installs it.
- **AstroWings4** (report #17, Unity 2019, ARM, IL2CPP): `pthread_kill failed at suspend`. Its garbage collector stops the other
  threads with a signal (SIGPWR) and waits in `sigsuspend`; signals to another thread are not delivered (NDK-HOST.md). It concerns
  every game with the Boehm collector. **Next engine work, after beta 13's gate starts.**
- For the list of changes (Hebrew): צלילי שעון מעורר, צלצול והתראה; בחירת צליל; ויקיפדיה; "אפשר להקליד מהמקלדת במחשבונים ובמסכי קוד שיש בהם רק
  כפתורים. Enter הוא ="; YouTube; הזרמה והערות פרק ב-AntennaPod; פרטיות היומנים; אפליקציה שכבר מותקנת לא מותקנת שוב. The known
  limits "no alarm sound" and Wikipedia go.

- In it, besides beta 12: the device's sounds, the sound picker, answers to Settings pages and alarms (`art/framework/SOUNDS-HOST.md`),
  `replace_file.hpp` (Wikipedia), and the keys on an app's own number pad (3ca9d00 of the fixes session, merged). None of it
  has run on Windows before that gate.

- **Also for beta 13, in the program only** (none of it run on Windows before `windows.yml` at this head): an app that opens
  comes in front of the program (`AppWindow.cs`; the engine shows its window without activating it); a click on the app's name in
  its page copies it; **clear cache** and **clear data** in the app's page, in the right-click menu of its icon and in the card's More
  menu (`AppFiles.ClearCache`; data is not cleared under an open window); "פועל כעת" goes with the app's last screen
  (`ANDRODOS_ACTIVITY_STAGE=App-ran-and-closed`), not with the end of its engine up to 20 seconds later.

- **Store:** IzzyOnDroid is the second source, in the same list, each app once (`docs/STORE.md`). On 24 December the real lists gave 6,048 apps
  after 481 duplicates went; an app was downloaded and matched the signed list on Linux; the installation waits for `windows.yml`. An agent
  writes APKPure's and APKMirror's sites inside the store (one search row after the results); **APKMirror stays out of a release until the whole
  signed permission was seen** (only its top part was).

## 24 December 2026: beta 13 and 14 become one beta 13 (engine 0.2.0.12), written, not run on Windows

Both engine parts go out together: their commits are mixed on the branch, and beta 12 is still on its way. Version number, notes and lists of changes are written.

- **Signals between threads** (1f25e6d): AstroWings4 and every game with the Boehm collector. Checks `ndk_stop_threads`, `stop_threads`.
- **mmap with MAP_FIXED over a loaded library's own pages** (report #20, Anker soundcore: libexec.so packed with UPX got ENOMEM and ended
  with SIGTRAP). Checks `ndk_own_pages`, `own_pages` (`samples/native/own_pages.h`). Its protection may still refuse; it is not to be bypassed.
- **An app ends about a second after its last screen** when its threads only rest (it was always 20 seconds; Fossify Clock's log).
- **A start by an activity-alias's name** (WhatsApp, `ClassNotFoundException` for `TextAndDirectChatDeepLink`).
- **Waze** (report #22, `StackOverflowError: stack size 984KB`): an app's main thread had Windows' 1 MB of stack instead of Android's 8. About 840 frames,
  each layout inside another, no endless recursion. More may follow in Waze after this. Check `main_stack`.
- **A file Java opened, used by native code through its number** (report #23, MDY דף יומי: androidx DataStore's shared counter, `ftruncate` gave EBADF).
  Java's files (`owned_files.cpp`) and native code's (`bionic_runtime.cpp`) had two tables that did not know each other. Now Java's numbers start at 32768
  and every call of native code takes them (`java_slot`); closing one closes it for both. Sockets and pipes of Java are still not reachable that way,
  nor native code's own numbers from Java. Check `ndk_java_file`. The same report: Dart's `Platform.operatingSystemVersion` threw without
  `ro.build.display.id` (Supabase in every Flutter app). **MDY itself will still not open:** its copy protection (com.pairip) asks Google Play for a
  licence ("wrong installer", no licensing service) and shows its licence screen; that is not to be bypassed. It opens only with Google's services or
  from an APK its makers give without that protection.
- **Calendar** (report #19, Etar): Android's own calendar provider for each app (`art/framework/CALENDAR-HOST.md`; new build step and jar). Etar 1.0.59
  made an offline calendar and an event under Wine; the check `calendar_run` waits for Windows. In Etar the user first adds "יומן לא מקוון".
  For the list of changes and the policy: events stay in the app's data on this PC and go with the app (do not promise that an app with network access keeps them).

**Not ours, found in the owner's reports:** Lightning's search suggestions are gibberish in Hebrew because Google answers windows-1255 and Lightning
always reads UTF-8 (another suggestion engine in its settings helps). WhatsApp refuses to register a number: its log shows
`CustomRegistrationBlockActivity` after Play Integrity could not be asked. WhatsApp's first screen is
"link as a companion device" in phone and in tablet windows alike (logs of 23 December, 22:30 and 22:40 UTC), so not because of the window's size;
most likely because a PC has no telephone (no telephony feature, no SIM); linking by QR code is WhatsApp's own
way for such devices and was not tried yet.

## 23 December 2026, night: the fixes session's one fix (3ca9d00, merged; its branch may be deleted, this session cannot do it: GitHub, Branches; faults are reported in the development session again)

- **The PC's keys on a number pad of the app's own** (owner's report on Fossify Calculator 1.4.0, beta 11). The app has no code
  for keys, so on a phone with a keyboard it does nothing either; beta 11 delivers the keys and the app leaves them. Now
  a key the app did not handle touches the button with that character, for every app that shows a whole pad 0 to 9 (views
  and Compose); Enter is "=". Rules and limits: `art/framework/WINDOW-HOST.md`, "Keys on a number pad".
  `HostKeypad.java`, `framework_input.cpp`, `typed_by` in `framework_surface.cpp`. **Engine change: needs a new engine and
  the full gate.** It is not in beta 12's tested engine.
- Checked on Linux only: both C++ files with MinGW (syntax), the host class against Android 16's framework, and the finding and
  the touch under Robolectric (Android 16's own views and input stages; Fossify's own layout, a Compose pad, a calendar, a covered pad).
  That harness is not in the repository. **Not run on Windows:** `pad_run` in `scripts/apps-windows-tests.py` (fixture `Pad.java`,
  CPU and WARP), the keyboard layouts through `ToUnicodeEx`, and the calculator itself on the owner's PC.
- For the lists of changes of the version that carries it: "אפשר להקליד מהמקלדת במחשבונים ובמסכי קוד שיש בהם רק כפתורים. Enter הוא =".

## 23 December 2026: beta 11 (engine 0.2.0.10), full gate 51386475921 green on both hosts

Beta 10 is offered inside the program since 23 December (the relay serves 0.2.0-beta.10).
**Beta 11 as it ships:** engine 0.2.0.10 from 51408159397 on main (Setup `2099cb6b...`, 40 minutes of stability met on both
hosts, STABILITY.md), manager and single Setup from 51420249150 on main at 8b29158, green on both hosts (Setup
`7954da82...`, zip `6a911446...`, sources `9e87662f...`). In the gate all 32 regression apps, the reported apps and the 7 ARM
apps passed on both hosts. Identity seen in the files and in the pictures of 51420249150: icon of Setup, exe and window,
AndroDos, 0.2.0-beta.11 / 0.2.0.11, publisher AndroDos, (c) line, Start menu link, removal entry. Published as
v0.2.0-beta.11 by run 51423585760 at 51a942b; the published files match the pins. Offered inside
the program since 23 December 22:45 (signed on the owner's PC; the relay serves 0.2.0-beta.11, file and signature checked). **From beta 12 on** the owner wants the update signed in
GitHub after each release, with no approval click: job `offer` in release-alpha.yml, environment `update-signing` (main only,
services/report-relay/README.md "Updates"). The owner set it
up on 23 December; run 51440211198 on main: all four secrets work, and 51439928992 shows that GitHub refuses another branch. It
also removes older Setups from R2 (all but the offered one and the one before). The job itself first runs with beta 12. The
engine's own Setup had no copyright line in its Properties; beta 12 adds it.
Beta 11 is what the owner's PC showed with beta 9, each fixed for every app:

- **Time zone**, the process start (`HostProcessStart`), the default uncaught exception handler and
  its line in the log, `primaryCpuAbi`: ACTIVITY-HOST.md, "What a process has before the app's first
  line". Native methods in a library that the app's library needs (YouTube), names in
  `/proc/self/maps` (Anker soundcore), the serial of the property area: NDK-HOST.md, "As on a device".
- **A WebView whose activity another one covers** (Wikipedia's grey page): WEBVIEW-HOST.md. Fixture `covered_page`.
- **Services** answer as a phone: ACTIVITY-HOST.md, "What every phone answers"; the battery is the PC's.
- **Manager**: reports are sent again (the form's names were not quoted, so the relay refused all of
  them), an app that ends itself or is 32-bit only gets a sentence that says so, an interrupted
  removal is finished at the next start. 79 unit tests pass.
- **App files open from Windows** (owner's request, 23 December): Setup registers .apk, .apks, .apkm and
  .xapk for the user (`packaging/androdos.iss` `[Registry]`; a default the user or another program has is
  not touched), `AndroDos.Core/OpenRequests.cs` hands the file to the AndroDos that is open, and
  `MainWindow.OpenFile.cs` opens an installed app at once or shows the file with "install and open".
  Tested by real double clicks in `scripts/combined-setup-windows-test.py`, step 5.
- **Languages**: the manager, Core, Setup, the engine's questions and the
  host's dialogs in Hebrew, English and French. Texts: `src/AndroDos.Core/Languages/Strings*.cs`, the three side by
  side (docs/ui/DESIGN.md 6.1); `LanguageTests.cs` finds a text left in one language. Windows' language until the
  user chooses (`Language` null in desktop-ui.json); settings that say "he" keep Hebrew. The switch is at once. The
  engine gets `ANDRODOS_UI_LANGUAGE`; an older engine ignores it, and without it a newer one follows Windows. The
  legal texts are translations and say that the Hebrew binds. Lists of changes: also VERSION.en.txt and VERSION.fr.txt; the signed manifest
  has `notes_en` and `notes_fr` beside the Hebrew `notes`, which older managers read. Proven on
  both hosts: every screen in the three languages in windows.yml 51389238505, the engine and host parts in the gate.
- **Gate 51367308583** (775fc3a) failed once on windows-2025, "Restored state not shown"; the pictures show why: the
  part of the window past the runner's small screen was left white by the first paint. Fixed in the engine
  (WINDOW-HOST.md, "A window that reaches past the screen"); the test is as it was. Gate 51386475921 (36cdfcc): the
  whole gate is green on both hosts, the ARM apps, the reported apps and the regression apps included.
- **Marks are sent by themselves** (owner, 23 December: every mark, "works", "partial" and "broken", without a click
  each): `AndroDos.Core/MarkReports.cs`, `MainWindow.Marks.cs`. The first mark asks once (law and policy: a new use
  needs consent); after a yes every mark goes 4 seconds after it was made, and what could not go waits. No queue: what is
  pending is every mark that `compat\marks-sent.json` does not have. `SendMarks` (null: not asked) in desktop-ui.json,
  a switch in Settings. "broken" and "partial" carry `failure`, the code of the last failure. Never in smoke runs.
  **Relay deployed** on 23 December with the owner's word: b342530 is version 6496e94c-7204-42ed-b98e-53a548ea6d2d (before it
  9087af63-5038-44ba-9e39-0702941a09b8), from C:\dev\tools\relay-b342530 on their PC. It takes "broken" and refuses a
  bad code; the list (48) and the update (beta 10) answer as before. No real mark was sent yet.
- **Relay**: `readForm` also reads the reports of older managers (deployed with the marks).
- **Store**: a server that goes silent for a minute is retried like any other failed download (e5210af). windows.yml
  51389238505 is green on both hosts: screens and accessibility in three languages, Setup, the real store.
- **Next, after beta 11: Bluetooth** (owner, 23 December). Today apps are told that there is none (no feature, no
  adapter). Plan: Windows' Bluetooth through the broker outside the sandbox, with a permission question as for the camera
  and the microphone (DEVICE-ACCESS.md); first BLE (scan, GATT), then classic (RFCOMM). CI has no radio: a simulated device
  there, and a real one on the owner's PC. Check too that sound goes on when Bluetooth headphones are connected or taken
  away while an app plays: the mixer (`audio_flinger.cpp`) does not open its output again after an error.
- **After Bluetooth: background work** (owner, 23 December). Closing the window ends the app, and its alarms and jobs with
  it (`HostAlarmManager`, `HostJobScheduler`), so no message or reminder comes. To design first: what stays running or
  wakes the app at its time, a switch for each app, the memory it costs, starting with Windows, and how the user sees and
  stops what runs. Other gaps the owner was shown, not decided: game controllers, HEVC, OBB, contacts, sensors, Vulkan.
  With it (owner, 23 December): an app can be minimised to the notification area (the icons behind the taskbar's arrow):
  its own icon and name there, a click opens it, a menu with Open and Close, reachable by keyboard and screen reader.
- **Minimising, found while answering the owner:** a full-screen window (`WS_POPUP`) has no `WS_MINIMIZEBOX`, so neither a
  button nor a click on its taskbar button minimises it; `moveTaskToBack` returns true and does nothing. For the beta after 11.
- **Reports are gone over every week** (owner, 23 December): a scheduled task on the owner's account, Sundays 10:23
  Israel time, reads the marks and the problem reports, fixes on its own branch and sends the owner a summary. It never
  publishes, merges, deploys, or closes reports. Two trial runs of its access passed on 23 December.
- Under Wine the app patterns fixture passed except what Wine lacks (no network, no icu.dll, no
  memory counters). Proven on Windows by the full gate above.
- **Bank Hapoalim** ended by `System.exit(1)`: most likely Crashlytics after an uncaught exception
  (a missing `AndroidCharacter.getMirror`). Tried on the owner's PC with beta 11: it
  opens, and then asks to be installed again from the store. That is the bank's own check: documented in
  APP-COMPATIBILITY.md, not worked around.
- **First full gate** 51324712682 (d82b518): every beta 11 fix passed on Windows (time zone, a library
  of a library, the covered WebView, services, battery). One check failed and was wrong: java.util.prefs
  belongs in `/.java` (user.home is empty), which no app can write on a device either; the fixture now
  names its own folder, as apps that use it do. Installer run 51335577792 (16f29a6) is green with the
  double clicks.
- **One APK on the disk** (owner's question): `place_library_apk`, ACTIVITY-HOST.md. In the full gate above.
- **Back** (owner, 23 December): swipes are mirrored in Hebrew as in Chrome, a Back button in the title
  bar (59101e1). In the full gate above; run 51340878830 was stopped while still building, so
  that one gate carries all of it. A real touchpad only the owner can try. 
  Gate 51346267185 (31b3dca) was stopped before any test: Ubuntu's mirror stalled while the fixtures were
  built. The next gate carries the languages too, so they are part of beta 11.
  That gate is 51348864974 (74f723e): swipes, the button, keys and pages went back and forward
  the right way on both hosts in Hebrew and English; two checks failed. The button went back when it was let
  go outside without a move before it (fixed), and the check that a page sees nothing of us counted
  `window.chrome.webview`, which every WebView2 has. Read with `diagnose_only` (run 51356104308: one
  gate on an existing build, minutes instead of an hour).
  Gate 51357888714 (58bf7cb) has both fixed; the Framework probe failed on windows-2025 only, and again
  alone (51365168160): the button was made before the window's first paint, so the comparison of the
  window's pixels asked too early and waited 17 seconds. Now the app's first picture comes before the
  button, and the comparison asks once there is a paint (775fc3a). Gate 51367308583 must prove it.
  In 51357888714 also one ARM app (Open Surge, GPU pass, windows-2025) failed its pause step: the game
  paused, but the picture had only the part of the window on the runner's 1024x768 screen. The runner of
  the app jobs now asks for a screen that holds the window (`SCREEN_ROOM`); being proven alone with
  `diagnose_only=arm64` (run 51371489997, on the build of 51357888714).
- **The languages on Windows**: windows.yml 51353719325 (4bdbfab) is green on both hosts: every screen in
  Hebrew, English and French (names, contrast, focus, cut texts, the switch), Setup in each language and
  the file menus that follow it. Cards in a row: as many as the measured words need (`NeededCardWidth`).
- Next: full gate, installer with 40 minutes, main, pins, beta 11; then the apps above on the owner's PC.

## 23 December 2026: state of the runs (beta 8 and beta 9)

- **Beta 8 is published** (run 51264202224, v0.2.0-beta.8, the assets match the pins); next section
  but one. Its full gate 51234057699 is the first of the three full green runs in a row for the
  video goal.
- Gate 51215869231 (739ddc4) failed on both hosts in one step only, the Framework probe; the
  MediaPlayer, recording, speech, system apps, regression and reported apps were green. Cause: the
  test app's own network check waits two seconds when there is no network, and outlived the runtime
  that this probe destroys. Not the host's network watch, as 739ddc4 says. Fixed in 5d7ecf3; the
  Framework probe passed on both hosts in the diagnose run 51234043115.
- Desktop run 51214892041 (6c42816): green on both hosts with the Setup.
- **Beta 9** (the branch from 1eeb591): ARM-only apps by translation (docs/ARM-TRANSLATION.md), the
  shared runtime copy (next section), the store offers ARM-only apps to an engine that translates
  (369 more), and a broker whose thread Windows holds no longer ends the engine
  (engine/src/broker_pointer.h). First full gate 51236357157: MSVC builds
  it, then every app gate stopped in the test harness (an argument lost in a merge) and the
  shared-runtime test at one reason text; both fixed in e51e1b0. Diagnose run on that build:
  51242449198 (line endings of the ARM lock, the ARM fixture not uploaded, two shared copies made
  within one clock tick: fixed in db2a3d2), then 51243746788:
  - **ARM on Windows, both hosts**: the ARM gate passed (CPU, WARP and the crash run). In the ARM app
    matrix all seven ARM-only apps opened and drew. Five passed all their steps (Box Smasher, Turns of
    War, Freedoom, Open Surge, SimpleX Chat). CrossWords and Meshtastic stopped at a step of the test
    list that was wrong for a fresh install in Hebrew.
  - Every app run was still marked failed by one check: the tests' JIT code dump was written beside
    the runtime, which the shared copy moved. The dump now goes to ANDROID_DATA.
  - Location gate, windows-2022: the coarse run raced its own first question; the fixture asks
    nothing it already holds.
  All fixed in e47a8ae. **Second full gate 51251449856: green on both hosts**, with the MediaPlayer
  reports (the second of the three full green runs in a row) and the seven ARM apps. Launch to first
  frame 0.6 to 0.8 s with the shared copy there, 2.5 to 3.4 s when a run makes it. Then to main; the
  engine installer with two hours of stability, and a third full gate on main's commit.
- **Third full gate 51268842965** (d69be59): the MediaPlayer reports passed on both hosts, the third
  in a row. One job failed, the ARM app matrix on windows-2025, by a fault of the test and not of the
  product: Open Surge's key press had no length (docs/ARM-TRANSLATION.md, "Status"). Its earlier
  passes showed only the menu. Fixed in the test (the key is held, the shares are higher); on that
  same build the ARM matrix then passed on both hosts, all seven apps, CPU and GPU (51284754875; its
  "windows" jobs stop at the owner bundle, which a run without resource_probe cannot assemble).
- **Beta 9 is published** (run 51301253100, v0.2.0-beta.9 at 8911c92, the assets match the pins): engine run 51268839568 (0.2.0.9, two hours of stability, all
  thresholds met on both hosts). Desktop run 51293584643 stopped on both hosts at the store test
  while F-Droid answered 502 now and then; the store now tries again (docs/STORE.md) and the test
  says what the manager told the user. The branch run 51296932105 and main's 51299196045 are green
  on both hosts. Identity checked in the files and the pictures: icon, AndroDos, 0.2.0-beta.9 /
  0.2.0.9, publisher AndroDos.
- The MediaPlayer gate decides the job again (69d51e2): the third full gate in a row passed.
- **Beta 10**: branch run 51302105974 and main run 51304036133 green on both hosts (Setup
  `07d5d8a7...`, zip `4b51500f...`, sources archive `c5f96306...`); identity seen in the pictures
  of 51304036133 (icon of Setup and exe, name, 0.2.0 beta 10, (c) line). Published by
  release-alpha.yml from main at the commit that adds these lines.
- **Owner's PC, beta 9, 23 December** (opened from their own manager; pictures of each window):
  Telegram (phone number screen), Gmail (first screen), AntennaPod, Organic Maps, K-9 and VLC open and
  stay open; first frames after 1.9 to 3.2 s (6.2 s the first time after the update). Open
  problems: YouTube (a patched build, 21.50.524-EXTENDED) ends with UnsatisfiedLinkError for a
  native of BlocksRuntimeProxy$CppProxy; Docs ends without a window ("The provider doesn't
  support UTC", then ProxyLaunchActivity finishes); Block Blast's protection library ends the
  process (exit_group(-1)); Angry Birds has only 32-bit libraries (x86, armeabi-v7a), which the
  engine does not run; VLC shows its television screens in the phone window.
- **The owner says the lawyer approved the drafts (23 December); do not ask again.** Beta 10 (manager
  only, the engine stays 0.2.0.9 with its two hours of stability): the approved wording is in the
  policy, the statement and LegalTexts.cs; the release carries the source archive
  (SOURCES_SHA256 in release-alpha.yml, from the desktop run's artifact); the library shows the store's icon for
  an app whose own file has none that can be shown (StoreService.KeptIcon).
- **Next**: the owner's PC (WhatsApp, Telegram, YouTube, Gmail, Block Blast, Organic Maps' voice)
  with beta 9; the in-app update offer for beta 9 needs their PC's signing key and their word.
  Waiting on others: the letter to Google, the manual accessibility pass.

## 23 December 2026: for beta 9, apps open faster (one runtime copy for all apps)

The owner saw 2 to 12 seconds before an app's window. About 2.4 of 3 seconds in CI passed before
the VM started: each run copied, hashed and protected the whole runtime (380 MB) for itself, and
each system app's process did so too. Now `DATA_ROOT\.runtime` has one read-only copy for all apps
and runs, checked whole at each start; design, requirements and tests: engine/SHARED-RUNTIME.md.
- `ANDRODOS_START_TIMES` in each app's log splits the start into its stages. Ask for the owner's
  log before optimizing further.
- Apps get one more capability (AndroDos' own, read access to that copy). The proof has
  `runtime_shared`.
- On Windows: the ctest `shared-runtime`, the Framework gate and every app gate passed on both hosts
  in run 51251449856. Before that, under wine with a stand-in for AppContainer and without ACLs: an app alone, with system processes, two apps at once, an update
  while an app ran, a copy that could not be started.
- The first start after an update makes the copy and is slower than the ones after it.

## 23 December 2026: beta 8 as it ships

- Commit 5d7ecf3, on main since 4e7c9fd. Full gate 51234057699, engine installer with 40 minutes
  51252365488 (docs/STABILITY.md), desktop run on main 51262130362 with the Setup
  `07a61396…`: all green on windows-2022 and windows-2025.
- Identity, from the files themselves and the pictures: the icon of Setup, program, window and
  uninstall entry; name AndroDos; version 0.2.0-beta.8 (file 0.2.0.8); publisher AndroDos.
- Seen only on the owner's PC so far, so not proven for beta 8: Telegram, WhatsApp, YouTube,
  Gmail, Block Blast.
- The in-app update is not offered: that needs the owner's key and a word of its own.

## 23 December 2026: beta 7 is published

**Beta 7**: published with the owner's word (run 51195538450, tag v0.2.0-beta.7 on 3a0ba85).
Gate 51144452926, installer with 40 minutes of stability 51167882851, desktop 51181164327.
Not offered inside the app yet (needs the owner's PC key and a word of their own).

**Beta 8** (branch claude/peaceful-meitner-wgr9xz) adds to beta 7:
- The network (docs/APP-COMPATIBILITY.md, "The network, since beta 8"): every app was told that
  there is none. Telegram's spinner after the phone number is its likely effect; Telegram itself
  was not tried since. Small services: netstats, usagestats, storagestats, game and others.
- `ApkVerifier`: a signing block entry that comes twice counts once, the first, as on Android.
  The official WhatsApp has one; the manager refused it. Its first screen was seen under wine only.
- Speech: the wait for Windows' voices called `wait_for` twice; polls now (speech_windows.cpp).
- NDK functions YouTube looks for (`ATrace_*`, resolver, choreographer, shared memory, liblog).
- The apps list: order and icon grid (below). The store: search and filters stay above the list
  while it scrolls, unless they would take more than 40% of the page's height (`PlaceHead`).
- The video recording, accessibility and MediaPlayer work of 22 December.

Windows evidence so far: desktop run 51208396606 (6f13607), green on both hosts with the Setup;
its pictures of the order, the icon grid and the scrolled store were looked at (light theme,
windows-2025). Engine: short gate 51208431385 (b96bae9) runs. The gate of ad16af0
(51198274522): MediaPlayer, app-reported and the closing of a system app's screens are green on
both hosts; the speech gate failed (fixed since), and so did the system apps gate's part with two
apps, where the test wanted a window for a covered screen (test corrected, SYSTEM-APPS.md).

## 22 December 2026: for beta 8, the order of the apps and the icon grid

The owner asked to order the apps list by installation date, name and more, and for small
icons as on an Android device. Both are in the manager only; the design is in
docs/ui/DESIGN.md 4.1, the update note in docs/update-notes/0.2.0-beta.8.he.txt.
- `AppOrder.cs` (Core, unit tests): the order, the lenient settings values, the arrows of the
  grid. `apps.json` has a new optional `FirstImportedAt`: an update no longer changes the
  installation date (the details page shows both dates).
- The last use is kept by the manager when it opens an app (`desktop-ui.json`, deleted with the
  app). The names of the launch logs are read once for the time before that; the CLI's launches
  after it are not counted.
- Sizes are counted in the background and only while the list is ordered by size.
- `FocusKeeper` now goes to the app that takes the place of a removed one.
- An app that opens under the order by last use moves to its new place, and the page scrolls
  there with the focus.
- windows.yml runs the checks: the menu, the orders and the grid with keys, 200 icons in under
  two seconds, light and dark pictures (`*.sorted.png`, `*.icons.png`, `*.icons.dark.png`).
  Green in run 51208396606.

## 22 December 2026: towards beta 6 (the owner's findings in beta 5)

Branch claude/peaceful-meitner-wgr9xz, one agent. Goal of the owner: every
finding of the beta 5 test on their PC fixed, and beta 6 ready to publish; the
owner publishes.

| Finding | Cause and fix |
| --- | --- |
| Links, share, chooser end the app (Organic Maps) | HostDesktop and the engine's desktop_request (ACTIVITY-HOST.md, "The Windows user's desktop") |
| "Save as" shows only the app's storage (AntiSplit M) | Windows' Save dialog, same place |
| BookLibrary hangs on "חילוץ הספר" | a WebView outside any window starts by itself (WEBVIEW-HOST.md); BookLibrary itself was not changed |
| Large windows | the automatic mode opens a phone (WINDOW-HOST.md) |
| VLC does not open again right after closing | run-app waits for the previous run of the app (AppRun in sandbox.cpp) |
| Second window, hang (AntennaPod); popup in a dialog (Easter Eggs) | one desktop window per app |
| Telegram, YouTube, 2048, Webmini, Open Grind, Block Blast | missing natives, component lists, /proc (NDK-HOST.md, MEDIA-HOST.md) |
| Found by comparing the framework's natives with the build | GLUtils (pictures of Java games), Process.killProcess, SharedMemory, MemoryFile, writable mmap, animated GIF/WebP, PdfDocument, Debug memory figures, debuggable APKs; bitmap memory is now RGBA (GPU-HOST.md) |
| Boxes for emoji (Match Three) | fonts (SYSTEM-FONTS-WINDOWS.md) |
| Playing PC files in VLC | manager: "העתקת קבצים מהמחשב לאפליקציה…" |
| Removing an app keeps its data | the manager deletes the app's data and APK copy |
| Store progress, touchpad scrolling, Back and Forward, engine icon | done |
| No way back in an app without an arrow (beta 9) | the swipe is mirrored in Hebrew, also works over web pages, and every title bar has a Back button (WINDOW-HOST.md, "Back") |

New in the gate: the app patterns gate (scripts/apps-windows-tests.py) and, on
request, `app_reported` (docs/APP-COMPATIBILITY.md, "Reported apps").
Windows evidence: desktop run 50968893992 (2cbae59) green on both hosts, still
with beta 5's engine. Diagnose run 50975031156 (968a586 on the build of
50968890400), both hosts: framework probe, MediaPlayer, split APK, file pick,
microG, system apps, window identity and window modes passed; the app patterns
gate ran to its end for the first time and found that no descriptor could be
duplicated (Os.dup, ParcelFileDescriptor.dup; fixed since).
Runs 50975080864, 50977593554 and 50980332368 (full gates of 968a586, e7d8dae,
752a2f8) and diagnose run 50985233497 (12e4cfd on the build of 752a2f8) then
found, all fixed since:
- Os.write to a pipe gave EBADF (owned_files.cpp only wrote files);
- Open Grind's own error page: its Content-Security-Policy blocked our
  JavaScript interface calls (WEBVIEW-HOST.md, "JavaScript");
- the WebView test on windows-2025: the desktop's picture of a 1280x800 window
  lacks what a 1024x768 screen does not show. The test reads the window's own
  picture; it passed so in 50985233497.
- In 50985233497 the framework probe's window run on windows-2025 faulted once
  at DestroyJavaVM, after every check of it had passed
  (art::GenericJniMethodEnd, by the backtrace: a thread that is in native code
  when the VM is freed). Apps whose threads all ended closed the same way. An
  app's process now ends without destroying the VM (`process_ended`). The
  fixture's runs still destroy it, so this fault can return there, rarely.
**Full gate 50987100665 (d68594c): green.** Both Windows jobs, app-reported (7 of
7), app-regression (32 of 32) and the engine installer passed on both hosts, MediaPlayer included (its log read: no failure in the
CPU and GPU passes). Desktop run 50987105031 (same commit) green on both hosts,
with beta 5's engine.
MediaPlayer, since the clock starts with the sound (2cbae59): 6 of 64 passes
over the limits (both hosts, CPU and GPU). Changed on 22 December 2026, not yet
run on Windows: the decoders' input and sound buffers were temporary files,
one each (now memory; both decoders stood still for 60-500 ms in 4 of the 6);
the sink's start limit could end without the sound's anchor; the audio output
opened only with the first sound; NuPlayer's thread priorities were dropped
and its timed waits rounded to 15.6 ms. `art/framework/MEDIA-HOST.md`,
"Pictures late at the start", has the evidence, how sure each cause is, and
the diagnostic lines to read if it fails again.
A diagnose run is no release evidence: input `diagnose_build` (a run id) runs
only the Windows jobs of the branch on that run's build artifacts, and
`diagnose_fixture` builds the test APKs again from the branch.
The MediaPlayer step is `continue-on-error`: it is green even when its gate
failed, so read its log or report.json, not the step's result.

**Beta 6 is published** (22 December 2026, run 51030583028, tag on 8249fa7) with the
owner's word: engine installer run 51021857422, stability run 51009497177, desktop
run 51027161574. Its update
is signed and offered since 22 December 12:53 (Israel time): the relay's manifest
verifies against the manager's key and the Setup it serves has the pinned digest;
not tried: updating an installed beta 5 to it on a PC. The upload from the owner's
PC took three tries (10 minutes were not enough, then the Wi-Fi dropped). The owner says that a lawyer approved everything on 22 December;
the texts and LAUNCH-CHECKLIST.md on the branch say so, what beta 6 shows does not yet
(its store and microG sections are still marked as drafts).

**Beta 7 on the branch, 22 December 2026, none of it run on Windows yet**
(written by separate agents):
- Merged: the user's decision per app and device (art/framework/DEVICE-ACCESS.md),
  old apps (v1 signature, permissions held from installation, StrictJarFile;
  scripts/old-app-windows-tests.py), location (art/framework/LOCATION-HOST.md),
  app notifications as Windows toasts, the clipboard both ways
  (art/framework/ACTIVITY-HOST.md) and web page dialogs (WEBVIEW-HOST.md). On a
  hosted runner read `windows_took_them` in the report: a green run alone does not
  prove that Windows showed a toast.
- Merged too: the microphone (MEDIA-HOST.md, "The microphone"): AudioRecord,
  MediaRecorder (AAC only, no AMR) and OpenSL ES; test source
  ANDRODOS_MICROPHONE_TEST=1. OpenSL ES recording and the question for apps for
  API 22 or older have no gate.
- Merged too: the camera (art/framework/CAMERA-HOST.md): Camera1, Camera2 and
  ImageReader from the PC's webcam, shown as a back and a front camera. Test
  source ANDRODOS_CAMERA_TEST=1.
- Video recording (CAMERA-HOST.md, "Recording video"): MediaRecorder and
  MediaCodec over Windows' own H.264 encoder, and AAC through MediaCodec; no
  codec is bundled. Written and run on Wine with a stand-in encoder only: Windows'
  encoder is proven by the recording gate and its job `recordings`, which have not
  run yet. Test sources ANDRODOS_CAMERA_TEST=2 and ANDRODOS_MICROPHONE_TEST=2.
- Merged too: LocalSocket and AF_UNIX sockets inside the app, Activity.recreate(),
  NativeActivity (its gate runs in CPU and GPU modes) and PdfRenderer over PDFium
  (6.6 MB; security critical: move its pin when AOSP updates it).
- All six parts are merged; the first full gate of beta 7 starts from this commit.
- Licences: packaging/THIRD-PARTY-NOTICES.txt (105 components) is on the branch, in
  both installers and behind a button on the terms screen; betas before 6 have
  no such list. After changing a dependency: edit
  packaging/third-party-notices.lock.json, then
  `python3 scripts/third-party-notices.py --pin --cache DIR` and `--build --cache DIR`;
  windows.yml fails while a lock file names a source that the text does not cover.
  A copy of the GPL, LGPL and FDK-AAC sources beside the releases is recommended.
- org.apache.http.legacy: added for apps for API 27 or older and apps that name it
  (SPLIT-APK.md); checked under wine only, the old app gate must confirm it.
- First full gate of beta 7 (51034296975): the build, location, MediaPlayer, microG
  and the reported apps passed; WebView, app patterns, camera, microphone, old app
  and native activity failed. One engine fault (an intent for a screen that an alias
  started made a second screen: a clicked notification); the rest were in the gates
  (fixtures not uploaded or with CRLF, one request code used twice, a variable).
  Camera, old app and native activity have therefore not run on Windows yet.
  The privacy text for beta 7 is in PRIVACY-POLICY.he.md and LegalTexts.cs.
- Second full gate (51050820886, 9ff6fdc): on both hosts WebView, native activity,
  location (one garbled log line on 2022), MediaPlayer, microG, split APK, system apps
  and the reported apps passed; app patterns, camera, microphone and old app failed,
  each for one or two reasons, the same on both hosts. Engine faults, fixed:
  - MediaExtractor.setDataSource(path) could open no file of the app: FileSource
    opened the guest's name as a Windows one (MEDIA-HOST.md, "App paths");
  - ImageReader refused JPEG: the PublicFormat functions linked are libs/hostgraphics',
    which map nothing, so no app could take a photo (image_reader.cpp has the mapping);
  - ClipboardManager.getPrimaryClipDescription lost the mark of a sensitive text.
  Gate faults, fixed: ANGLE was not staged for the camera gate; a dismissed test
  notification left its file; an app changed after signing is refused with
  INSTALL_PARSE_FAILED_UNEXPECTED_EXCEPTION (as on Android; the message now has the
  cause); Camera2 tells about another open camera through onError, not by throwing;
  and the engine's log lines were written in pieces, between which the app's could land.
  Under wine, with the engine's real camera and microphone brokers around the app
  process and their test sources, every camera and microphone check passed since,
  except the two previews in a TextureView (no GPU there) and the question itself.
- Third full gate (51071867158, 1f7e072): green on both hosts, every job. The camera
  gate's four previews (SurfaceView and TextureView, back and front) have the right
  colours, Windows took the test notifications, MediaPlayer's own report passed, and
  32 of 32 regression apps passed on each host. This is beta 7's gate. Its engine
  installer is 0.2.0.6 (previous version for the upgrade test: 0.2.0.5); on the branch
  (51087870112) install, upgrade, rollback and uninstall passed on both hosts.
  Not tested: a real camera, a real microphone, real Windows location.
- Beta 7 is built and pinned, not published. Engine installer run 51097986831 and
  desktop run 51099811198, both on main and green on both hosts (single Setup, store,
  update, install and removal); stability met (docs/STABILITY.md). Icons, names,
  versions and screens were checked in the files themselves.
  Next: the owner's test of the Setup on their PC (real microphone, camera, location,
  notifications), then their approval to publish: release-alpha.yml from main, the
  Setup to the relay and the update signed on the owner's PC, as for beta 6.
- List of changes, asked for by the owner after installing that build: it opens once
  after every update (all versions since the one before) and from Settings, "שפה
  ועדכונים". The texts are docs/update-notes/*.txt, inside AndroDos.Core
  (ReleaseHistory.cs); WithCulture="false" there is needed, or ".he" makes .NET put
  them into a satellite assembly. Manager only: the engine and its pins stay. If it
  goes into beta 7, windows.yml runs again on main and release-alpha.yml gets new pins.
- **The owner's test of beta 7 on their PC (22 December 2026) and the fixes, on the
  branch only.** The full gate of all of it is run 51130709336 (6ab3241) and the
  desktop run 51130714573 (green, and again with pictures of the crash banner and the
  report: 51132555900). In the engine's run the app patterns, camera, microphone, location,
  MediaPlayer, file pick, old app, native activity, microG and system apps gates passed on
  both hosts; the WebView gate failed: a page with a base address without a slash had no
  content (WEBVIEW-HOST.md, `loadDataWithBaseURL`). Fixed at f15a76e; its full gate is run
  51144452926: **green, every job on both hosts** (WebView, camera, microphone, location,
  file pick, app patterns, MediaPlayer's own report without a failure, 32 of 32
  regression apps and 7 of 7 reported apps on each host, the engine installer). This is
  the rebuilt beta 7's gate; with the owner's word it goes to main, then: engine
  installer 0.2.0.7 on main with 40 minutes of stability, pins, windows.yml, release pins.
- **Beta 7 is on main, built, tested, pinned and published (22 December 2026).**
  Engine installer and 40 minutes of stability: run 51167882851, all thresholds met on both
  hosts (STABILITY.md). Setup from main: desktop run 51181164327, green on both hosts, Setup
  `3e62786a…`. Identity read from its own files and pictures: icon of Setup, program and
  windows, name AndroDos, version 0.2.0-beta.7 (file 0.2.0.7), publisher AndroDos, the same
  in the uninstall entry. **Published** with the owner's word ("תפרסם אותה
  מאשר", 22 December, 23:15 UTC): run 51195538450, tag v0.2.0-beta.7 on 3a0ba85, digests
  read back. The update inside the program is not offered yet: the signing key is only on
  the owner's PC (scripts/owner/publish-update.py). Seen only on the owner's PC so far: YouTube, Telegram, AntennaPod, Block Blast.
- **Owner's decision, 22 December 2026:** the final version includes everything, also
  ARM-only apps (translation to x64) and the official Google services ("אני רוצה כולל
  הכל"), and every step of progress gets a beta ("בכל התקדמות אתה בונה לי בטא").
  Publishing: since 23 December 2026 the owner approves in advance every version that passes
  all the tests it needs ("כרגע אני מאשר לך לפרסם כל גרסה שעוברת את כל הבדיקות שצריכות");
  the agent starts release-alpha.yml. Anything else sent out still needs their word. The Google part needs a
  licence and files that only Google can give (GOOGLE-SERVICES.md).
- **The owner's goal, 22 December 2026 (their `/goal`), each point to be proven:**
  1. beta 7 on main, its Setup tested, 40 minutes of stability;
  2. every fault reported in beta 7 fixed, or why it cannot be without bypassing a protection;
  3. the MediaPlayer gate passes every round in three full runs in a row on both hosts,
     no check or limit weakened;
  4. recording video with sound, tested on Windows;
  5. at least five real ARM-only apps work on Windows, the support in the installer;
  6. the request to Google drafted, the product ready to take the official files;
  7. an automatic keyboard and screen reader test of every screen, a short manual list;
  8. the sources that licences require packed, the new privacy wording ready for the lawyer;
  9. two hours of stability of the final Setup on both hosts;
  10. the product's identity checked in screenshots.
  Agents in parallel, one full run for all; a beta with a list of changes at every step.
  main may be moved once every test passed, without asking again. No publishing and
  nothing sent out without the owner's word each time. When only the owner, Google or
  the lawyer can go on: stop and give the owner the list.
- **For beta 8, begun 22 December 2026 by separate agents, each in its own worktree and
  not pushed yet:** translation of ARM code (plan and prototype), the MediaPlayer
  gate's late pictures, keyboard and screen reader in the manager, recording video with
  the camera, the archive of sources that licences require, processes and intake for
  Google's official packages (own fixtures only). They are merged after
  beta 7 is on main, then one full gate runs for all.
  On the branch so far: the sources archive; the manager's accessibility (desktop run
  51171053280 green on both hosts: 31 screens, no problem found, real Tab keys; nobody has
  listened with a screen reader yet, docs/ui/ACCESSIBILITY-MANUAL-PASS.he.md); the fix for
  libraries that decrypt their own code (Block Blast, NDK-HOST.md "Libraries that keep data
  in their code"); the MediaPlayer fix (MEDIA-HOST.md "Pictures late at the start"). Recording
  video with camera and sound (CAMERA-HOST.md "Recording video") joined them, checked under
  Wine with a stand-in encoder only. One full gate runs for all of it; run 51173420515 was
  cancelled when recording joined.
  Run 51175150876 (b581362) is that gate. After it started, the Google part joined:
  system apps with manifest version 2 run in processes of their own through a hub
  (SYSTEM-APPS.md); the manager imports Google's packages against
  `art/google/gms-inputs.lock.json` and shows nothing while that list is empty; what to do
  on the day the files arrive is in GOOGLE-SERVICES.md. Proven under Wine with our own
  fixtures only. A shorter gate (no real apps) checks it on Windows.
  Then text to speech (SPEECH-HOST.md): the owner found Organic Maps silent on beta 7
  (22 December), there was no speech engine at all; now Windows' voices speak through a
  broker in the engine. Proven under Wine with test voices only.
  Gate results so far: run 51175150876 passed the camera, microphone, location, file,
  WebView, app patterns (`packed_code` ok), MediaPlayer (no late picture, 13 to 24 ms of
  drift) and the other gates on both hosts; it failed on two expectations of the new
  tests (line endings of the recorder fixture, the AAC encoder's old name) and on a
  second log line per library that the loader wrote (KeePass' check); all three fixed.
  Its 32 of 32 regression apps and 7 of 7 reported apps passed on both hosts.
  Diagnostic run 51189014274: recording video passed on both hosts (CAMERA-HOST.md); the
  Google part passed but for a sign-in window left after its app closed, fixed at ad16af0.
  **Beta 8's full gate is run 51198274522 (ad16af0)**; run 51192310268 (6fe32ed, no real
  apps) is the first Windows run of text to speech; desktop run 51198333238. Then as for
  beta 7: main, engine installer 0.2.0.8 with 40 minutes, pins, windows.yml, release pins.

  | Finding | Cause and fix |
  | --- | --- |
  | Saved files are not in Windows' Downloads | copied to Downloads\AndroDos\<app name> without a dialog (ACTIVITY-HOST.md) |
  | YouTube ends at its start | sysconf and Android's own constants (NDK-HOST.md); more may follow |
  | Telegram ends after the number | telephony answers; services missing |
  | AntennaPod: playing ends the app; a link question for 127.0.0.1; no pictures in search | MediaSession's queue and pictures in a parcel; the WebView's own loads; pictures: perhaps the closed sockets, not reproduced |
  | Camera: a strip; blocking it freezes the app | picture scale; black pictures while blocked, and it comes back |
  | No copying with the mouse | right mouse button (ACTIVITY-HOST.md) |
  | Every crash is "exit code 1" | LaunchFailure.cs: kinds of failure in Hebrew with a short code |
  | Report too large, sending failed | LogDigest.cs (at most 256 KB of a log, the failing run and the last one); the reason of a failed sending is shown. Which reason the owner's had is not known |
  | Angry Birds | the file has 32-bit libraries only: refused at installation, with the reason |
  | VLC in its TV view | remembered from beta 5: clear its data |
  | Block Blast | its protection library ends it (scudo: corrupted chunk header) before the first picture. Not understood; the next log names the place |

  Also found: no app could accept an incoming connection (NDK-HOST.md).
  The owner agreed (22 December 2026): these fixes and the list of changes go into beta 7
  and to main once every test passes. Publishing still needs their approval.
  Next: gate green, engine 0.2.0.7, installer on main, pins, windows.yml, stability,
  identity check, then the owner's test and their approval to publish. The privacy text
  does not mention the copies in Downloads yet: docs/legal/DRAFT-FOR-LAWYER-2026-12.he.md
  has the wording for the lawyer.
- Version numbers, RELEASE-NOTES-0.2.md, update notes and the READMEs on the branch
  say beta 7 since 22 December. They describe the new parts as working: the second
  full gate (51050820886, 9ff6fdc) must confirm each before main gets them, and the
  section "מה עובד" of the notes still has beta 6's numbers. The engine pins are
  beta 6's until beta 7's engine installer exists.
- main must get beta 6's pin commits only, on top of 7bdcc1e, not this branch.

**For beta 7** (the owner asked for them on 22 December 2026): old signatures,
microphone, location, then camera. Old (v1, JAR) signatures: written on the
branch, manager only (JarSignature.cs), not in beta 6. Same signer as
apksigner for four real F-Droid apps; no v1-only app has run in the engine on
Windows yet, and an app for an Android before 6 expects its permissions at
installation, which the host has not been checked for.

Not in beta 6: v1-only (JAR) signatures, location, microphone, camera, ARM
translation, a full CJK font, PdfRenderer, NativeActivity, ImageReader,
LocalSocket and HardwareBuffer. Block Blast, Telegram and YouTube themselves were
not run again: their APKs are not in CI. Automatic sending of crash reports was
offered to the owner as an opt-in; without an answer and a privacy policy
update nothing is sent without a click.

## 21-22 December 2026: towards beta 5 (updates, microG, store, stability)

Branch claude/peaceful-meitner-wgr9xz (main at 57c779a merged in); one agent.
Goal of the owner: beta 5 ready to publish; the owner publishes.

1. **Relay deployed** with updates (version 9087af63-5038-44ba-9e39-0702941a09b8,
   from 529128e): `/v1/update` answers 404 until a release is offered, 401
   without the token; `/v1/compat` still 48 entries.
2. **In-app updates: done**, desktop run 50901868768 green on both hosts
   (scripts/update-windows-tests.py presses the installed manager's buttons:
   forged manifest refused, changed file refused, update installed and
   reopened). Signing key only on the owner's PC
   (%USERPROFILE%\androdos-update-signing-key.pem; the owner should keep a
   copy offline). After publishing: `python scripts/owner/publish-update.py
   --tag v0.2.0-beta.5` in an up-to-date main on that PC.
3. **microG** (art/framework/MICROG-HOST.md): off by default, downloaded from
   microG on the user's click, attestation services removed by the engine.
   Its gate (scripts/microg-windows-tests.py) runs in art-dex-windows. Run
   50901872777, both hosts: microG 0.3.19 installed, Google's client library
   answers SUCCESS, the advertising-ID service answers over Binder, all four
   attestation services refused; the gate itself was red only for reading
   the report wrongly (fixed in e75ce19, required by run 50911238620).
4. **Store** (docs/STORE.md): F-Droid only. Desktop run 50902630057: an app
   from the real F-Droid installed on both hosts; 50904895176: the same
   through the installed manager's window, with the real icons.
5. **Stability** (docs/STABILITY.md): thresholds fixed before measuring;
   installer-windows.yml, input stability_minutes (120 before a release).
6. **Beta 5**: version stated once in Directory.Build.props, checked by
   scripts/version-identity-check.py; engine 0.2.0.4. Still to do: full gate
   with app_probe on main, installer run, new pins in windows.yml and
   release-alpha.yml, identity check of the built files.

Also: APK Signature Scheme v3.1 in ApkVerifier (the owner's YouTube 21.50.524
was refused); button text contrast. The engine gate without app_probe had an
8-minute limit that cancelled runs 50885476938 and 50896597831 (now 60).
Not in beta 5: saving to the user's Windows folders (asked by the owner,
after the file pick gate passes), ARM translation.

**File pick on Windows** (run 50901872777, both hosts): the app got exactly
the bytes of the file chosen in Windows' Open dialog, its Hebrew name and
size, could not write to the copy, and Cancel gives RESULT_CANCELED. Red only
because the test did not expect the engine's own result.txt (fixed e75ce19).

**Names and icons** (Core ApkPresentation, IconDrawing; Desktop
ApkIconLoader): the library shows the app's own label (Hebrew when it has
one) and icon from resources.arsc, splits included; adaptive and vector icons
are drawn; library entries still named after their installation file are
renamed once at start (LibraryService.NameAppsAsync), a chosen name stays.
WebP pictures need Windows' WebP codec (Windows 11 has it, Server does not).

**Beta 5 order**: full gate on this branch (50911238620, all probes with
app_probe, no app_matrix): green on both hosts, file pick, microG, app
regression and installer included; merged to main with the owner's consent -> the owner allows the merge to main ->
installer-windows.yml on main with that gate and stability_minutes=40 (owner's decision, docs/STABILITY.md) ->
pins in windows.yml -> windows.yml on main -> pins in release-alpha.yml.
**Beta 5 engine**: installer 0.2.0.4 (`5b513d5c…`) from main at 68e2e0d, run
50928769062, green on both hosts with the 40-minute stability measurement
(docs/STABILITY.md). Attempt 1 of "Installer on windows-2025" failed: Windows
registered its own packages Microsoft.SecHealthUI and Microsoft.VCLibs.140.00
during our install and the test counts every new entry; neither is ours. The
test was not changed; the failed job was run again on the same installer and
passed (attempt 2). Pinned in windows.yml with gate 50911238620.

**Beta 5 is published** (22 December 2026, by the owner, run 50941309340 at
85ea614; assets match the pins) and offered through the relay
(publish-update.py, run on the owner's PC at their request; signature and file
checked from outside). Manager run 50939629724
on main at 0163c07 is green on both hosts (Setup, identity, .apks bundle,
update from the manager's window, store with a real F-Droid install). Pinned in
release-alpha.yml, TAG v0.2.0-beta.5. The steps, for the next version too: run "Publish the beta
pre-release (manual)" on main; then on the PC, in an up-to-date main,
`python scripts/owner/publish-update.py --tag v0.2.0-beta.5`. Beta 4 has no
updater, so beta 5 is installed by hand once.
Not verified: beta 5 on the owner's PC and on Windows 10/11, the taskbar icon by
eye, YouTube, BookLibrary and AntiSplit-M themselves, two hours of stability.
Open: lawyer for the store and microG texts, a manual keyboard and screen
reader pass, an offline copy of the update signing key.
**After beta 5**: v1-only (JAR) signatures and saving to the user's Windows
folders, then ARM-to-x64 translation.

## 21 December 2026 (night): Windows' Open dialog for apps; AntiSplit-M

- **Owner reports** (screenshots): BookLibrary's "בחירת קובץ ספר" opened
  HostDocumentPicker over the app's empty shared storage, not the PC's
  files; AntiSplit-M 2.3.4 (GitHub) was refused "Ambiguous or unsafe APK
  entry name".
- **AntiSplit-M**: case-distinct resource names (`res/2F.xml`,
  `res/2f.xml`). The owner's manager was 0.2.0-beta.3 (10:03); the fix
  (9068868) is in beta 4. Checked here with main's Core: `ApkFiles.InspectArchive`
  passes, `verify` gives one signer f9500baf…, Java only, minSdk 19. Owner
  to install beta 4 and retry; whether it runs is not known.
- **Files of the Windows user** (branch claude/peaceful-meitner-wgr9xz,
  a81e90b, not merged; ACTIVITY-HOST.md "Files of the Windows user"):
  engine `file_pick.cpp` (C++, the owner's decision: the app sends no data),
  `framework_file_pick.cpp`, `HostWindowsFiles`, picker and provider
  changes, fixture `samples/art-picker`, gate
  `scripts/file-pick-windows-tests.py` in art-dex-windows. Compiled here:
  file_pick.cpp with MinGW (syntax), the fixture with javac against
  android-35. Not yet run on Windows: gate run 50866978892 (full probes as
  round 10, app_matrix off) is the first. Trial merge with
  ccr-c55602af-jrd5ji-winsize (the other session's window modes) is clean.
- **Next**: read 50866978892; fix until the file pick gate and every other
  job are green on both hosts; then the owner tries BookLibrary with a
  desktop build. Saving to the user's folders (`ACTION_CREATE_DOCUMENT`
  through Windows' Save dialog) is not done.

## 21 December 2026 (evening): relay deployed with works reports and the first list

- On the owner's PC (C:\dev\androdos, now main at 4a67b57; the old
  ui-redesign branch had nothing that main lacks). Wrangler 4 is installed
  once in C:\dev\tools\wrangler (outside the repository; `npx wrangler`
  without it spent minutes downloading and looked hung). Run it as
  `C:\dev\tools\wrangler\node_modules\.bin\wrangler` from
  services\report-relay.
- Lifecycle: `expire-90` was already limited to `reports/` (not bucket-wide),
  so it stayed; `expire-works` (`works/`, 365 days) added. Rules now:
  multipart abort 7 days, expire-90 reports/, expire-works works/.
- `wrangler deploy`: https://androdos-report-relay.androdos.workers.dev
  (version f5538f77-cbee-40a3-ba9b-b50a04ada4e7); ADMIN_TOKEN and
  GITHUB_TOKEN present; relay tests 13/13 before the deploy.
- `PUT /v1/compat` with docs/compat/compat-2026-12-21.json (token read from
  the owner's file, never shown): `{"stored":true,"entries":48}`. `GET
  /v1/compat`: 200, 48 entries, equal to the repository file.
- Test "works" report (Olauncher app.olauncher 114, signer 53e236bb…, mark
  works, from the session): 201 opened; issue 4pdara/androdos-reports#2
  "[works] Olauncher (app.olauncher) v114: works" with label
  `works-report` (the label already existed). The owner may close or
  delete it.
- **Store research (owner, 21 December), done: docs/store/APKCUBE-RESEARCH.md.** Researched
  apps.evozi.com/apk-downloader and apkcube.com: how they fetch from Google
  Play, whether the manager could use them, whether their files carry the
  same signer as Google Play and APKMirror for the same version, the sites'
  reputation (VirusTotal, ownership, age), and the legal side (Google Play
  terms, developers' rights).

## 21 December 2026: per-app window modes (phone, tablet, regular, full screen, automatic)

- **Merged into main (21 December 2026)** from ccr-c55602af-jrd5ji-winsize
  (gate 50864380003 at 6ab440d and desktop 50849327541, green on windows-2022
  and windows-2025). Published builds do not have it yet: windows.yml still
  pins engine 0.2.0.3 (no `window_modes` in its doctor report, so the manager
  does not pass `--window`). The next beta needs a new engine installer run
  from this head, new pins, and a new TAG (v0.2.0-beta.5).
  Design and limits: art/framework/WINDOW-HOST.md "Window modes".
- **Engine**: run-app `--window auto|phone|tablet|regular|fullscreen`
  (main.cpp; without it, the window as before and nothing kept). The mode
  sizes the AndroDos display (`HostDisplayManager`, native plan
  `nativeWindowPlan`/`nativeWindowMode` in framework_surface.cpp, both
  `MAKE_JNI_NATIVE_METHOD`): phone 412x915 dp, tablet 1280x800 dp, both
  dp x DPI / 96 and kept in the monitor's work area (centred); regular as
  before; full screen a `WS_POPUP` over the monitor. auto = phone for a
  portrait-locked launcher or no large-screen support (supports-screens as
  PackageParser resolves it), else regular. The app gets it the Android way:
  DisplayInfo, launch Configuration (orientation, screen dp, smallest width,
  screenLayout through the original `reduceScreenLayout`), resizes through
  IWindow.resized. `Activity.getRequestedOrientation` now answers from the
  manifest (was the AIDL default 0).
- **Kept size**: a window moved or resized by the user (or another program)
  reports `ANDRODOS_WINDOW_PLACEMENT`; the engine keeps the last one in
  DATA_ROOT/APP_ID/window-placement.txt (outside the AppContainer) and
  restores it on the next run in the same mode; the proof JSON says
  `window_mode`, `window_placement_offered`, `window_placement_saved`.
  doctor reports `"window_modes":true`.
- **Manager**: `ManagedApp.Window` (`AppWindowMode`, stored by name, absent =
  automatic, kept by updates); `EngineCommands.App` adds `--window` only for an
  engine whose doctor says window_modes (`EngineCapabilities`; the pinned
  0.2.0.3 engine is run without it, with a notice for non-default modes);
  details card "גודל החלון" (five radio chips, explanation announced politely,
  "חזרה לגודל של המצב" enabled when a size is kept); a new mode or reset
  deletes the kept size; CLI `window ID MODE|reset`.
- **Evidence** (docs/validation/windows-window-modes-2026-12-21.json): gate
  50864380003 at 6ab440d, every job green (windows, installer,
  app-regression) on windows-2022 and windows-2025 (new step `scripts/window-mode-windows-tests.py` with the
  gate-built fixture samples/art-window, display raised to 1920x1080, 96
  DPI): phone 412x915 px centred, app portrait 412x915 dp; resized from
  outside to 360x640 at (37,23), app saw 360x640 dp, kept and restored at the
  same size and position (restored=1); tablet 1280x800 landscape ignoring the
  phone placement; auto picked phone for the portrait-locked app (requested
  orientation 1) and regular for the other; full screen 1920x1080 borderless.
  Earlier 50849322751 failed only that step (mode read from the guest
  environment). Desktop run 50849327541 green on both hosts (Core 45/45,
  smoke screenshots `androdos-marked.png.window-mode.*`, Single Setup).
- **Open**: two monitors with different DPI untested (a moved window keeps
  its dp size via the density path); a portrait-locked app in tablet mode
  is not rotated or letterboxed; later activities open at the display size
  where the user last left a window; no manual Narrator/NVDA pass on the new
  card; tablet-qualified resources are not used by automatic mode.

## 21 December 2026: app marks, "works" reports, compatibility list

- **Branch** ccr-c55602af-jrd5ji-works (not merged), from main at d39700f.
- **Mark**: `ManagedApp.Mark` (Works/Partial/Broken, stored by name, absent in
  old catalogs; kept when the same version is added again, cleared by an
  update); `LibraryService.SetMarkAsync`; CLI `mark ID works|partial|broken|clear`.
  Card: the status badge opens a mark menu; details: mark choices (radio
  chips) and "שלח דיווח \"עובד\"". After a crash or a clean exit without
  ANDRODOS_FIRST_FRAME (`LaunchOutcomes`), the crash banner offers
  "לסמן 'לא עובד'"; nothing is set unless the user presses it.
- **"Works" report**: `Dialogs/WorksReportDialog` shows the nine fields and
  the exact JSON (`AndroDos.Core.WorksReport`: label, package, versionCode,
  versionName, signer SHA-256, mark, Windows, manager, engine), sends on a
  click to relay `POST /v1/works`: strict fields, same per-client limit
  (own counter), issue labelled `works-report` in 4pdara/androdos-reports,
  comment on the open issue for the same package + versionCode + mark (R2
  `works/<hash>.json` holds only the issue number).
- **List**: relay `GET /v1/compat` (R2 `compat/compat.json`), admin `PUT`;
  schema androdos-compat/1 checked identically by the relay, Core
  `CompatList.Parse` and `scripts/compat-from-matrix.py` (CI part from the
  app-matrix artifact or docs/validation records, pinned by the matrix lock).
  Manager: `CompatCache` at most once a day, silent failures keep the cache;
  the user's mark wins; Settings switch "הורדת רשימת התאימות" (off deletes
  the cache). Not fetched in smoke runs.
- **Privacy**: addition "תוספת 21.12.2026 — טעונה אישור עורך דין" in
  PRIVACY-POLICY.he.md and LegalTexts.cs (section 5); LAUNCH-CHECKLIST row.
- **Relay README**: lifecycle rules are now per prefix (`reports/` 90 days,
  `works/` 365); a bucket-wide rule would delete the list. Monthly owner
  command deletes `works-report` issues older than 12 months.
- **Evidence**: desktop run 50842900470 at 1290651, all jobs green on
  windows-2022 and windows-2025 (Core 44/44, relay node tests 13/13 and
  compat-from-matrix tests 5/5 on the runners, smoke with the RPN APK marked
  "עובד טוב" by the CLI: card light/dark, details mark choices, works dialog
  light/dark with nine fields, Single Setup). Earlier 50840588316 failed only
  on windows-2022: the card crop (8 KB) was held to the 10 KB whole-window
  floor; crops are now checked by their PNG size. Screenshots in the run's
  androdos-evidence-* artifacts, `androdos-marked.png.*`.
- **Owner**: deploy the relay (README "Deploy", incl. the label and the
  first list); send the privacy addition to the lawyer. **Open**: entries
  from reports are added by hand; the crash suggestion banner has no
  screenshot; no manual Narrator/NVDA pass on the new controls.

## 21 December 2026: window identity, display density, system languages, fullwidth forms

- **Branch** ccr-c55602af-jrd5ji-fidelity (not merged), round 10 from main
  merged in at 0fbfad5. From the owner's BookLibrary on a Hebrew Windows 11
  above 100% (art/framework/WINDOW-HOST.md, "Window identity, density and
  languages"; SYSTEM-FONTS-WINDOWS.md).
- **Identity**: the window title is the task description label, else the
  activity's (else the application's) label; the engine draws the launcher
  icon itself (loadUnbadgedIcon, adaptive icons with the system mask) as
  ICON_BIG/ICON_SMALL at the window's DPI; AppUserModelID
  `AndroDos.App.<app id>` per window, so each app has its own taskbar
  button. Relaunch properties (pinning) not set: the manager has no "start
  one app" command yet.
- **Density**: the app process is per-monitor DPI aware (v2); densityDpi =
  160 x primary monitor DPI / 96, sizes in physical pixels; WM_DPICHANGED
  gives ConfigurationChangeItem, then a relaunch (window kept) or
  ActivityConfigurationChangeItem per activity. Manager and CLI choose
  bundle density splits with the same formula (`DisplayDensity`).
- **Languages**: the locale list is GetUserPreferredUILanguages mapped to
  Android (he-IL, pseudo-locales, sort suffixes); a Hebrew Windows lays out
  right to left. Tests state the list with `ANDRODOS_UI_LANGUAGES`; the
  gate's windows and app-matrix jobs state he-IL;en-US (what the fixtures
  expect, as the engine had it fixed before).
- **Fullwidth forms**: a pinned Noto Sans CJK subset (U+FF00-FFEF, made in
  CI with a pinned fontTools wheel, checked by SHA-256, OFL notice beside
  it) is a fallback in fonts.xml; U+FF0B draws as a plus.
- **Evidence** (docs/validation/windows-fidelity-2026-12-21.json): gate
  50809071173 at 0fbfad5, every job green (windows, installer,
  app-regression) on windows-2022 and windows-2025; the product runs read the window's Hebrew title, the
  fixture's adaptive icon pixels and AppUserModelID from outside; the new
  fidelity step read the runners' en-US list inside the AppContainer, a
  stated Arabic-first list (RTL), and changed the display scale 96 -> 120
  DPI while the app ran (density 200, relaunched activity's drawable 60x60,
  back to 160). Earlier: 50800308159 (before the merge) all green;
  desktop 50789239799 green.
- **Open**: the owner's own check with BookLibrary; pinning; two monitors
  with different DPI. If Windows also lists English as a display language,
  an app with only English translations resolves to English, as on a phone
  with the same list.

## 22 December 2026: app bundles (.apks, .apkm, .xapk) and case-distinct APK entries

- **Bundles** (branch ccr-c55602af-jrd5ji-bundles, not merged; docs/BUNDLES.md):
  the manager accepts `.apks` (SAI, bundletool), `.apkm` (APKMirror) and
  `.xapk` (APKPure) in the file picker, drag and drop and `AndroDos.Cli import`.
  Core (`AppBundles.cs`) opens the ZIP with limits, finds the base by its
  manifest, chooses x86_64 (else x86), the nearest density (desktop: the
  screen's; CLI: xhdpi or `--dpi`), he/en/fr and every feature split, verifies
  each chosen APK with ApkVerifier against the base's package, signer and
  versionCode, stores the parts by SHA-256 (`Splits`/`SplitNames` in the
  catalog, old catalogs load) and passes `--split` for each to run-app.
  Refused with a Hebrew reason: not a ZIP or encrypted (newer APKMirror
  files: use the APKMirror Installer or a plain APK), no base, mixed signers,
  ARM-only code, OBB expansion files. The install screen shows the bundle's
  name, package, version and how many APKs were chosen.
- **Case-distinct entries**: the owner's real APKMirror YouTube APK was
  refused with "Ambiguous or unsafe APK entry name": the preflight compared
  names case-insensitively, and large R8-optimized APKs have resource names
  that differ only by case. Duplicates are now compared exactly (exact
  duplicates, absolute paths, ':' and dot segments stay refused). Refusals
  carry a class (structure, signature, ABI, size) and the install screen
  titles each by its class instead of always showing the signature message.
  The engine's native-library extraction to a Windows folder was not shown
  to be at risk from case collisions, so no check was added there.
- Evidence: desktop run 50782155553 at 9068868, all jobs green on
  windows-2022 and windows-2025; the Single Setup job zips the gate's split
  fixture (pinned by SHA-256 from 50685401668's androdos-owner-test-bundle)
  into an `.apks`, imports it with the installed manager and runs it through
  the installed engine (apks 5, AppContainer, host_read -5,
  ANDRODOS_PACKAGE_INSTALLED with config.iw, config.mdpi, config.x86_64,
  feature). The owner should retry the YouTube APK with a build from this
  branch; it holds x86_64 code, so it gets past the preflight, but whether it
  runs is not known.

## 21 December 2026: hand-over to a new session

- **M6 closed (owner, 21 December 2026):** no commercial code-signing
  certificate for now; the installers stay signed with the per-run CI key
  (SmartScreen warns). Open for the goal: M3 Google services (M4: the
  owner's GMS packages or microG), M5 stability thresholds (not measured),
  M7 a final release on the owner's approval.

- The owner moved to a new session (this one has too many repositories
  attached to connect the owner's computer). **Window size modes: merged
  into main on 21 December 2026 (see the top entry); the previous session is
  finished.** Next: in-app updates, microG (opt-in), the store.
- Relay deploy (owner's computer): services/report-relay/README.md, "Deploy";
  the label works-report already exists; the first list is
  docs/compat/compat-2026-12-21.json (48 apps).

## 21 December 2026: beta 4 ready (engine fidelity merged)

- **Next (owner, 21 December):** window size modes (running), then in-app
  updates through the relay (R2 copy of each release, Ed25519-signed
  manifest, works when the repository is private; the lawyer approved the
  privacy addition in advance, per the owner), then microG (opt-in), then
  the store. README.md and README.en.md rewritten for the current state.

- Engine fidelity merged (fast forward to 90874b2; gate 50809071173 at
  0fbfad5, green on both hosts, includes round 10): window title and launcher
  icon from the app, a taskbar AppUserModelID per app, density from the
  monitor's DPI (160 x DPI/96, WM_DPICHANGED as a configuration change),
  locales from the Windows UI languages (Hebrew gives RTL), a Noto Sans CJK
  subset for fullwidth forms (OFL; the owner reports the lawyer approved it,
  21 December 2026). Open: pinning/relaunch properties, two monitors with different
  DPI untested.
- Engine Setup 0.2.0.3 (installer-windows.yml run 50832987373 on main, from
  the gate's bundle; both hosts green) now carries the AndroDos icon; the
  manager Setup says 0.2.0-beta.4. windows.yml checks the installer run on
  main, the gate run, and that the gate's commit is in main's history.
- **Published:** the owner's run 50847257542 (16:33 UTC) published
  https://github.com/4pdara/androdos/releases/tag/v0.2.0-beta.4 from desktop
  run 50845260890 (setup d47fa31c…, zip 1e743834…, engine 59ec3ec9…; the
  downloaded assets match). It has the works mark; its in-app privacy
  heading still says the works section awaits the lawyer (approved later
  that day). Desktop run 50847423856 (approved text) is the base of the
  next beta; release-alpha.yml still names v0.2.0-beta.4, so a new run would
  stop at creating the existing tag. The owner's run 50845733068 stopped at its first check while
  the pins were being replaced; nothing was published.

## 21 December 2026: M3 round 10 merged (48 of 50)

- Merged ccr-c55602af-jrd5ji-apps10 (gate 50787223105 at c90178f, green on
  windows-2022 and windows-2025; docs/validation/windows-apps-round10-2026-12-21.json):
  the original Picture JNI (Read You), the platform compat config passed to
  bindApplication (Termux), Camera natives as a device without a camera, ART's
  exit hook writing the run report on System.exit (Mindustry); app-matrix
  downloads with a per-URL deadline and mirror fallback, verify limit 100 min.
- Remaining, waiting by the owner's decision (more apps follow users'
  reports): Open Camera (no sticky ACTION_BATTERY_CHANGED), SimpleX (arm64
  only), MuPDF on the windows-2025 GPU pass (no x86_64 code). The full app
  matrix is not re-run for now.

## 21 December 2026: owner decisions on order and releases

- **Releases:** no release per item. The next pre-release comes once the
  whole current list is done and every test passes on windows-2022 and
  windows-2025.
- **Order:** (1) engine fidelity: window title, icon and per-app taskbar
  identity, density from the Windows display scale, locale and RTL from the
  Windows UI languages, fullwidth characters (branch
  ccr-c55602af-jrd5ji-fidelity); (2) a "works" mark per app, a works report to
  the relay and a compatibility list (privacy policy addition marked for the
  lawyer); (3) window size modes (auto, phone, tablet, regular, full screen,
  remembered per app); (4) the store (design approved, docs/ui/mockups/10-store.html;
  F-Droid first, APKMirror after its written permission).
- **Round 10:** full gates run without asking each time (owner, 21 December).
  Gate 50787223105 on c90178f (matrix verify limit 100 minutes).

## 21 December 2026: app and Setup icon (0.2.0-beta.3)

- 0.2.0-beta.2 shipped with Windows' default icons: neither AndroDos.exe nor
  its Setup had one, and no check looked at the files. The chosen logo
  (docs/ui/logo/app-icon.svg, rendered by scripts/ui/app-icon-render.js) is now
  src/AndroDos.Desktop/Assets/AndroDos.ico, the app's ApplicationIcon and
  Inno's SetupIconFile; the single-Setup test requires icon resources, and the
  icons extracted from the built files were looked at (the logo). AGENTS.md
  now asks for an identity check (icons, names, versions, publisher, notes)
  before every release; the same rule went into the owner's other
  repositories' AGENTS.md (not androdos-ver.wsl2; removed again at the owner's
  request from androdos-reports and the Otzar, Kotar and Psik downloaders).
- Desktop run 50776054965 at 36ea55f on main green on both hosts; pinned in
  release-alpha.yml (setup 1025f5cc…, zip 341e1ef3…); published by the
  owner's run 50777113512 as https://github.com/4pdara/androdos/releases/tag/v0.2.0-beta.3
  (tag on ee6c857); downloaded assets match the pins.

## 21 December 2026: one Setup for manager and engine (0.2.0-beta.2)

- **Single Setup** (merged at 730a438, branch ccr-c55602af-jrd5ji-onesetup):
  `packaging/androdos.iss` carries the engine installer pinned from gate
  50685401668 (SHA-256 a40a9f0d…) and runs it silently after the manager;
  uninstalling AndroDos runs the engine's uninstaller silently (app data
  kept). `windows.yml` job "Single Setup" (scripts/combined-setup-windows-test.py)
  on windows-2022 and windows-2025: clean install, both uninstall entries, engine
  files equal its manifest, the installed manager finds the engine by itself,
  the gate's signed fixture imported and launched through the manager's own
  commands (run-app proof: AppContainer, host file refused, network only as
  the manifest asks), uninstall removes both and keeps the data. Green in
  50766650257 and on main in 50768503557 (9f0672b). The fixture artifact of
  the pinned gate expires 27 December 2026; a later build needs a newer pin.
- **Pre-release v0.2.0-beta.2** published by the owner's run 50772023349
  (tag on dc0d241): https://github.com/4pdara/androdos/releases/tag/v0.2.0-beta.2;
  the downloaded setup (45dbb3c6…), zip (4fe450f1…) and engine installer
  (a40a9f0d…) match the pins.
- **Round 10** (branch ccr-c55602af-jrd5ji-apps10): full gate with the app
  matrix 50766330527 running (the owner approved a third gate).

## 21 December 2026: beta pre-release prepared; report relay; legal approved

- **Main gate 50685401668** (c98a242) is green on both hosts after the
  windows-2025 installer and regression reruns (app matrix 45/50).
- **Version 0.2.0-beta.1** (65bbff9): the tag v0.1.0-alpha.1 already names
  the 1 December alpha, so the manager moved to 0.2.0. Desktop workflow run
  50718140978 (65bbff9) is green on both hosts; its setup and zip are pinned
  (e35d3330…, f802c476…). `release-alpha.yml` ("Publish the beta pre-release")
  publishes the engine installer from gate 50685401668 and the manager from the
  pinned desktop run, only on success on main and matching pinned SHA-256s, and
  refuses an engine manifest that lists Android packages. This session's token
  may not create releases ("not permitted for this session type"), a
  workflow run may: the agent starts it. Notes: docs/RELEASE-NOTES-0.2.md.
  The first owner run (50761545576) passed every check and got HTTP 403
  creating the tag: the Actions token may not tag a commit that changes
  workflow files. The tag now goes on the tip of main, which must be a commit
  that does not touch .github/.
  **Published:** the owner's second run (50762281812) published
  https://github.com/4pdara/androdos/releases/tag/v0.2.0-beta.1 (pre-release,
  tag on f8dc49d); the four downloaded assets match the pinned SHA-256s.
- **Report relay** (services/report-relay, d451cf5): Cloudflare Worker
  `androdos-report-relay.androdos.workers.dev`, R2 bucket `androdos-reports`
  (90-day expiry), 5 requests per minute; opens an issue labelled beta-report in
  the private repo 4pdara/androdos-reports. The manager's Send button posts
  the redacted ZIP there (acf4e49) and falls back to the GitHub flow. Tested end
  to end with curl; the Send button of an installed manager is not yet proven.
- **Legal** (45ea19a): the owner reports the lawyer approved the privacy
  policy, licence agreement and accessibility statement on 21 December 2026;
  operator "AndroDos" only; "© 2026 AndroDos. כל הזכויות שמורות." on the main
  window and every dialog. Manual keyboard and screen-reader testing is still
  open.
- **Next:** one installer with manager and engine; a CI job running the
  manager against the installed engine; Read You (Picture JNI), Termux,
  netstats, Open Camera; MediaPlayer blocking again before production.

## 21 December 2026: desktop UI redesign merged (30aaed1); M4 groundwork and round 9 merged

- **Desktop UI** (branch `ui-redesign`, head 4600d3e; desktop workflow
  `windows.yml` run 50703165541 green on windows-2022 and windows-2025):
  the owner chose the design (Gemini mockup, blue, sidebar) and logo (orange
  "A", Gemini). Gemini (Antigravity CLI on the owner's PC) wrote `docs/ui/`
  (DESIGN.md, 9 mockups, logo SVGs) and the WPF code in
  `src/AndroDos.Desktop` (themes light/dark/high contrast, apps, install,
  details, settings, first run, report dialog). Fixed here: ThemeMode name
  clashes with WPF, pill radius 999 drawn as ellipses (WPF does not clamp),
  smoke run now captures and requires the dark theme.
- **Engine auto-detect:** `EngineBundle.Open` accepts the engine
  installer's folder (`engine\AndroDos.Engine.exe`, `runtime\`,
  `framework\*.jar`, digest from `install-manifest.json`);
  `FindInstalled()` looks in `%LOCALAPPDATA%\Programs\AndroDos Engine`, and
  the manager uses it at start. Core test added. Not yet proven end to end
  (no CI job runs the manager against the installed engine).
- **Beta reports:** "Send" saves the redacted ZIP, opens a prefilled public
  issue on GitHub and shows the ZIP; the app uploads nothing. A private
  report service (Cloudflare Worker or Supabase) is proposed, not built.
- **M4 groundwork** merged at c98a242 (b27c56e): system apps gate green on
  both hosts (run 50669483867); the windows-2025 job failed in the GPU
  device-loss comparison (run 3 start frame), not related.
- **Main gate 50685401668** (c98a242): app matrix 45/50 everywhere; the
  windows-2025 installer job failed when the runner image installed
  SecHealthUI/VCLibs mid-test; the windows-2025 regression shard was slow
  (Element 46 min) and was cancelled by mistake; both are being rerun.
- **Next:** one installer with manager and engine; a pre-release for the
  owner; Read You (Picture JNI), Termux (compat config), netstats, Open
  Camera; slow Element on windows-2025.

## 20 December 2026: CI blocked by GitHub billing; legal drafts

- **CI is blocked.** GitHub Actions refuses every job: "recent account payments
  have failed or your spending limit needs to be increased" (run 50653523536).
  The owner must fix this in GitHub's billing settings. Until then there is no
  Windows evidence, and nothing is merged.
- **Round 9 is not merged.** It is on `ccr-c55602af-jrd5ji-apps9`; its code
  commit is 43dfb28. It contains:
  - Java's Math over the original bionic libm, which fixes Read You's NaN (one
    ulp in the Windows `pow`);
  - `getInstallSourceInfo` for Aves.

  The gate at its previous commit (49702918235) failed only in the gate job,
  for a cause fixed in 43dfb28. Once billing works, run one full gate there.
- **AGENTS.md (added by the owner's other session).** It adds a legal and
  accessibility checklist that must be closed before launch. Drafts, each
  marked for a lawyer's review:
  - `docs/legal/PRIVACY-POLICY.he.md`
  - `docs/legal/EULA.he.md`
  - `docs/legal/ACCESSIBILITY-STATEMENT.he.md`
  - `docs/legal/LAUNCH-CHECKLIST.md`

  The product sends no telemetry (checked in the code).

## Where to resume — 16 December 2026 (weekly quota pause)

State: `main` = `ccr-c55602af-jrd5ji`; 45 of 50 matrix apps pass everywhere
after round 8 (gate 49686127422); 41 before (merged-head gate 49631901189). Nothing runs on the agent side.
Next steps, in order:
1. **Done: round 8 merged** (gate 49686127422 at 8468500 green on both hosts, every report passed:true, 45 of 50 apps). The old note follows. **Round 8 (`ccr-c55602af-jrd5ji-apps8`, head 8468500).**
   - It adds java.nio.file natives, the host wallpaper, the locale service,
     libaudioeffect_jni and the default-apps screen. 45 of 50 apps pass in its
     runs 49649968545 and 49669484843.
   - Its gate jobs failed there on two problems, both fixed at 8468500: a
     CheckJNI pending exception, and FontProbe now expecting the real
     AccessDeniedException for a write to /system. The write is still refused.
   - Gate 49686127422 at 8468500 decides it. If it is green on both hosts
     with every report passed:true, fast-forward it into main, mark its docs
     merged and push both branches. If it is red, fix only the failing step.
2. **Next app round:**
   - Read You: NaN in its palette maths, probably a host maths difference.
   - Aves: a PlatformException shown on screen, though its pass is green.
   - The `netstats` service.
   - Termux.
   - Open Camera: the camera.
   Budget: 2 matrix gates.
3. **UI:** the design directions are on the owner's canvas. The owner is
   choosing a logo, a palette and a home-screen direction. Build the WinUI 3
   shell only after that choice.
4. **Waiting on the owner:**
   - the GMS packages and terms (docs/GOOGLE-SERVICES.md);
   - a signing certificate;
   - the closed target-app list;
   - codec licences;
   - release approval.
5. **Before production:** make the MediaPlayer gate blocking again (RELEASE-X64,
   M7).

Working rules that saved quota:
- One agent at a time.
- At most 2 full gates per round; investigate a failure once.
- Wait for CI with a background `sleep 600` script, never by polling.
- After merging new pinned sources, run one full gate on main to seed the
  shared caches.

## M3 round 9: Java's Math over the original libm, install source — 20 December 2026 (merged at 37e9637; gate 50674696672 green on both hosts)

Branch `ccr-c55602af-jrd5ji-apps9`, head 37e9637 (main 618bf5d merged). Evidence:
`docs/validation/windows-apps-round9-2026-12-20.json`; details:
docs/APP-COMPATIBILITY.md (round 9).
- **Result.** Gate 49702918235 at 9b2f682: matrix and regression green on both
  hosts (45 of 50); gate job failed on both hosts (product run: native
  `TMPDIR` missing; GPU window stress native faults), both caused by the
  first Math change starting the original libc; fixed at 43dfb28. Gate
  50653523536 at 43dfb28 was refused by GitHub billing. Gate 50664023962 at
  767ba19: matrix green (45 of 50); gate job failed because the Math libm.so
  was logged as an app library, now its own `ANDRODOS_APP_MATH_LIBM` line,
  checked on its own. **Gate 50674696672 at 37e9637 green on both hosts.**
- **Fixes.** Math/ART maths over bionic's libm.so (app_native.cpp,
  art-vm-windows-java-build.py); `getInstallSourceInfo`
  (HostPackageManager.java).
- **Next.** Read You: Picture JNI. Termux: disabled compat changes by target
  SDK (compat config). netstats, Open Camera, Mindustry.

## M3 round 8: java.nio.file, the wallpaper, locale, AudioEffect — 15 December 2026 (merged at 8468500; gate 49686127422 green on both hosts)

Branch `ccr-c55602af-jrd5ji-apps8` (from main at cac4dd8). Evidence:
`docs/validation/windows-apps-round8-2026-12-15.json`; details:
docs/APP-COMPATIBILITY.md (round 8), art/windows/NDK-HOST.md (java.nio.file).
- **Result.** Gate with the matrix 49649968545 at bde6013: all matrix and
  regression jobs green on both hosts, 45 of 50 apps (40 before); the gate
  job's Activity probe failed under CheckJNI (an IsInstanceOf with an
  exception pending in the dispatcher's error path), fixed. Gate
  49669484843 at 8beda7c: matrix and regression green again (45 of 50), the
  probe failed on FontProbe's old expectation (UnsupportedOperationException
  for a WRITE channel on /system; the original provider answers
  AccessDeniedException, as Android). Fixture updated; **this head still
  needs one gate run** before merge.
- **Fixes.** UnixNativeDispatcher/LinuxNativeDispatcher/UnixCopyFile natives
  over libcore's natives (unix_dispatcher.cpp); HostWallpaperManager and the
  compositor's wallpaper layer (framework_surface.cpp, HostCompositor,
  HostWindowSession); HostLocaleManager; libaudioeffect_jni.so
  (audio_runtime.cpp, framework-jni-windows-build.py, sandbox.cpp, workflow);
  the default apps screen answered (HostPermissionRequest).
- **Next.** Read You's NaN palette lightness (host math), netstats, Open
  Camera (Camera JNI), Mindustry, Termux. No compiler run: the ART compiler
  is unchanged.

## Stabilisation: whole log lines, the shared-frame pool, WebView in the installed engine, software windows — 15 December 2026 (merged at a63375c, with main 1e94c4a)

Merged-head check: gate with the matrix 49631901189 at cac4dd8 (this branch plus main 1e94c4a, the host settings fix) is green on windows-2022 and windows-2025, every report passed:true, no c0000374: 41 of 50 apps pass everywhere, WhatsApp included.

Branch `ccr-c55602af-jrd5ji-stab1` (from main at 1b92eaf). Evidence:
`docs/validation/windows-stabilisation-2026-12-15.json`; details:
docs/APP-COMPATIBILITY.md (stabilisation), docs/INSTALLER.md ("WebView").
- **Result.** Full gate with the app matrix 49602031647 at 14487bb green on
  windows-2022 and windows-2025 (windows-2022 re-run once: lost runner),
  installer job included; every report.json passed:true (MediaPlayer passed),
  no 0xC0000374. 40 of 50 apps pass everywhere (38 before): KeePassDX,
  FlorisBoard and WhatsApp on both hosts; MuPDF's windows-2025 GPU pass still
  fails (2 colours, as in round 7). Earlier gate 49577351717 (6eb373c).
- **Owner decision, 15 December 2026.** A window that asked for software
  drawing itself (its attributes lack FLAG_HARDWARE_ACCELERATED: its
  ActivityInfo as PackageParser resolved it, or the window) is listed in the
  GPU pass's report, not counted; every other window still needs HWUI only,
  readbacks never exempt (HostWindowSession, framework_surface.cpp,
  framework-windows-tests.py; negative cases in app-matrix-tests.py).
  WhatsApp: `com.whatsapp.Main`, activity-info, 1 software frame.
- **Fixes.** Whole lines on stderr (HostLineOutput; os_bootstrap.cpp,
  bionic_runtime.cpp, framework_surface.cpp hold the CRT stderr lock);
  the shared-frame pool waits up to 1 s for a slot (hwui_egl.cpp; pool size
  and allowed readbacks unchanged); the WebView provider ships as an AndroDos
  package with its pinned SHA-256, staged by the engine (sandbox.cpp,
  framework-windows-tests.py), shipped and tested by the installer
  (installer-build.py, installer-windows-tests.py).
- **Next.** MuPDF's windows-2025 GPU pass; WebView2 itself in the installer
  test only where the image's runtime meets the minimum (windows-2025);
  M6's owner certificate, interactive uninstall question, standard-user run.
  No compiler run: the ART compiler is unchanged.

## M4 preparation: delivering the Google packages — 15 December 2026

Nothing Google-made is in the repository or used yet. Prepared so the work can
start the day the owner delivers the packages (docs/GOOGLE-SERVICES.md):
- **What the owner delivers:** GmsCore, GSF and Play Store for Android 16
  x86_64 from Google's partner channel; the approval's scope; whether Google
  certifies the device (Play Integrity depends on it);
  the redistribution terms.
- **Pins:** `art/google/gms-inputs.lock.json`, empty until the delivery.
- **`scripts/gms-fetch.py`:**
  - reads its source from the secrets `GMS_SOURCE_URL` and `GMS_SOURCE_TOKEN`;
  - accepts a file only if its size, SHA-256, apksigner v2/v3 signature and
    pinned signers all match;
  - refuses to write inside the repository.
  - Checked locally: the empty lock reports passed: null; a malformed lock and
    an output folder inside the repository are refused.
- **`.gitignore`:** now refuses `*.apk`, `*.apks` and `*.xapk`.
- **No CI step yet:** none is wired, because nothing is delivered.

Also on this branch, from the triage in
docs/validation/app-crash-triage-2026-12-15.md: `HostSettingsProvider` now
answers `android_id` (a random 64-bit value per app, kept in the app's host
data) and `default_input_method`/`enabled_input_methods` (the host input
method). Gate with the matrix 49607919329 at 24aeef6 is green on both hosts,
with every report passed:true: 40 of 50 apps (38 before). Librera passes;
KISS no longer crashes, but shows an almost blank window.

## M3 round 7: the GPU passes — 15 December 2026 (merged at da09d37)

Second run at the merged head da09d37: gate 49553061531, green on both hosts, 38 of 50 apps. Intermittent: KeePassDX failed its windows-2025 GPU pass once there (2 of 8820 HWUI swaps fell back to readback, as once in round 5) and FlorisBoard its windows-2022 CPU pass once in 49532401665 (its ANDRODOS_APP_ENV line was interleaved with another thread's native log line); each passed in the other run. WhatsApp's GPU pass fails because com.whatsapp.Main declares android:hardwareAccelerated="false"; the engine follows the manifest and the check is unchanged (owner decision pending).

Branch `ccr-c55602af-jrd5ji-apps7` (from main at d366bde). Evidence:
`docs/validation/windows-apps-round7-2026-12-15.json`; details:
docs/APP-COMPATIBILITY.md (round 7).
- **Result.** 38 of 50 (36 before, 49505398756). Full gate with the matrix
  49532401665 at a2af960: every job green on windows-2022 and windows-2025,
  reports passed:true, MediaPlayer passed, no 0xC0000374. Aves, Luanti,
  OsmAnd pass everywhere; FlorisBoard's windows-2022 CPU pass failed on an
  interleaved log line (ANDRODOS_APP_ENV inside a native log line).
- **Fixes.** The presenter composes a window's own layers scaled, clipped,
  translucent and colour (presenter_composable removed: framework_surface.cpp,
  framework_gpu.h, gpu_present.cpp); apps see only the GL extensions whose
  functions the app GL table has (app-gl-names.py, app_gl.cpp).
- **Next.** WhatsApp: com.whatsapp.Main declares hardwareAccelerated="false",
  so its one software frame is Android's behaviour; the owner decides on the
  check. FlorisBoard: write native log lines and System.err lines whole.
  No compiler run: the ART compiler is unchanged.

## M3 round 6: libraries the app holds open, the report at a native exit — 15 December 2026 (merged at ece3cce)

Branch `ccr-c55602af-jrd5ji-apps6` (from main at 8b4fab6). Evidence:
`docs/validation/windows-apps-round6-2026-12-15.json`; details:
docs/APP-COMPATIBILITY.md (round 6), art/windows/NDK-HOST.md ("M3 round 6").
- **Result.** 36 of 50 (36 before, 49470339307). Gate with the matrix
  49505398756 at 08f0ac5: every matrix and regression job green on both
  hosts, gate job green on windows-2022; the windows-2025 gate job lost its
  hosted runner (infrastructure, not re-run), so its installer was skipped.
  Compiler 49487258717 at 2e33a3c green. First run 49487255185 at 2e33a3c
  green on both hosts (installer re-run once: runner-image packages).
- **Fixes.** App libraries opened sharing read/write/delete (WhatsApp's
  SoLoader error 32: loader_platform.cpp, app_native.cpp); the run report at
  a native exit_group (Luanti: bionic_runtime.cpp, framework_probe.cpp,
  sandbox.cpp, HostActivityLauncher.java, HostTask.java).
- **Next.** Re-run the windows-2025 gate job of 49505398756. WhatsApp: one
  software frame of com.whatsapp.Main in the GPU pass; past the EULA it needs
  registration (Google services are not provided). Aves: filter the GL
  extension string to the entry points the app GL table offers. Luanti and
  OsmAnd: GPU composition of app GL surfaces.

## M3 round 5: native properties, FUTEX_WAKE_OP, AAsset_openFileDescriptor, screen_brightness — 15 December 2026 (merged at 255fc2a)

Branch `ccr-c55602af-jrd5ji-apps5` (from main at 7eb7726). Evidence:
`docs/validation/windows-apps-round5-2026-12-15.json`; details:
docs/APP-COMPATIBILITY.md (round 5), art/windows/NDK-HOST.md ("M3 round 5").
- **Result.** 36 of 50 (34 before, 49421392555). Gate with the matrix
  49470339307 and compiler 49470341943 at 09a2ab2: gate, regression and matrix
  jobs green on both hosts, reports passed:true, MediaPlayer passed, no
  0xC0000374; the installer job failed on windows-2025 (runner-image packages
  in its snapshot). Earlier: 49457860552 / 49457863024 at c1bf431.
- **Fixes.** `/dev/__properties__` for native code (bionic_runtime.cpp,
  system_properties.hpp shared with framework_services.cpp); FUTEX_WAKE_OP;
  AAsset_openFileDescriptor(64) (app_native.cpp, ndk_assets.*);
  screen_brightness (HostSettingsProvider.java). Regression list: 32 apps.
- **Next.** WhatsApp: SoLoader-unpacked libraries fail in the loader ("load PE
  module", error 32). Luanti: write the child report at a native exit_group.
  Aves: Flutter's Skia GL context. OsmAnd: GPU composition of app GL surfaces.

## M6 installer: per-user Windows x64 installer, signed per run, upgrade/rollback/uninstall — 15 December 2026 (merged at e67e3d8)

Branch `ccr-c55602af-jrd5ji-installer` (from main at f4ccddd). Evidence:
`docs/validation/windows-installer-2026-12-15.json`; design: `docs/INSTALLER.md`.
- **Result.** Gate 49443922244 at 1dc1988 (no app matrix) green on
  windows-2022 and windows-2025, MediaPlayer (non-blocking) included; its new
  `installer` job (`.github/workflows/installer-windows.yml`) built and signed
  the installers from the run's owner bundle and `report.json` passed:true on
  both hosts.
- **Installer** (`packaging/androdos-engine.iss`, Inno Setup, per user):
  program in `%LOCALAPPDATA%\Programs\AndroDos Engine`, data in
  `%LOCALAPPDATA%\AndroDos Engine`; every install replaces the program folders
  (exact file set, so rollback = the previous Setup); uninstall asks keep or
  delete (silent: `/KEEPDATA` default, `/DELETEDATA`; deletion also removes the
  `AndroDos.App.*` AppContainer profiles). No APK (the WebView provider is left
  out), WebView2 runtime, FFmpeg or Google prebuilt; scanned.
- **Signing** (`scripts/installer/installer-build.py`): per-run non-exportable
  self-signed key, signtool for every PE file (the runtime's .so are PE),
  Set-AuthenticodeSignature for the run script, Inno SignTool for Setup and the
  uninstaller; verified; key deleted; manifests with every file's SHA-256. The
  owner's certificate later: only the signtool command changes (INSTALLER.md).
- **Tests** (`scripts/installer/installer-windows-tests.py`): install 0.2.0.1,
  the signed fixture through the installed engine (run-app's checks:
  AppContainer, host canary refused, `host_read` -5), upgrade to 0.2.0.2,
  rollback, uninstall keeping data, reinstall, uninstall deleting data with a
  snapshot comparison (nothing left). `owner-run-apk.ps1` gained `-DataRoot`.
- **Runs.** 49437549354, 49439263375 (Windows PowerShell modules in the build:
  Cert: drive, PSModulePath spelling), 49440818756 (`unins000.msg`),
  49442355219 (windows-2025: the image's Firefox `Mozilla` entries, now
  reported, not counted); final gate 49443922244 green.
- **Next (M6):** the owner's certificate and timestamped signatures; WebView
  without shipping an APK; the interactive uninstall question; a standard-user
  run outside CI; upgrade from a real earlier release.

## M3 round 4: NIO, FIFOs, native Looper, ':' names, libvulkan, WebView glue — 15 December 2026 (merged at f78fc61)

Branch `ccr-c55602af-jrd5ji-apps4` (from main at cea1966; main 0837c89
merged at 10787ca). Evidence: `docs/validation/windows-apps-round4-2026-12-15.json`;
results: `docs/APP-COMPATIBILITY.md` ("M3 round 4"); design:
`art/windows/NDK-HOST.md` ("M3 round 4"), `art/framework/WEBVIEW-HOST.md`.
- **Result.** 30 of 50 (49369399500) → 34 of 50 (full gate with the matrix
  49421392555 and compiler 49421395376 at b9238c4, green on both hosts, app-regression and
  every matrix shard included; every report passed:true, MediaPlayer
  included; no 0xC0000374). New: VLC, FOSS Browser, Privacy Browser,
  Element, ConnectBot, Binary Eye.
- **Fixes:** loader planner memory; FileDispatcherImpl/FileChannelImpl;
  sun.nio.ch pipes, PollSelector, Net and channel natives; mknodat FIFOs;
  ALooper bound to the thread's MessageQueue, timerfd, mremap; libvulkan.so
  without a driver; ':' in guest names as U+F03A (drive-like components,
  device names before ':' and U+F03A itself refused); listAudioPorts;
  wifi service; AndroidX WebKit glue; log assert, Debug heap, UNIXProcess,
  getDeviceConfigurationInfo, frame report at exit_group.
- **Runs.** 49391927362 (9a9c71e) and 49393741511 attempts 1-2: googlesource
  503 (re-run); 49393741511 (7812351) 34 of 50, windows-2022 failed only in
  the MediaPlayer timing; 49417840894 (4e205d5) host javac
  (getDeviceConfigurationInfo is IActivityTaskManager's, fixed); final
  49421392555 (b9238c4) green. Compiler green: 49391932199, 49406835947,
  49417844614, 49421395376.
- **Next:** Aves (screen_brightness setting), Mindustry (offline server
  fetch), Luanti (CPU check sees renderer threads), OsmAnd (does not end
  after close), WhatsApp (no window); promote the six new apps after a third
  passing run.

## Owner decision: MediaPlayer gate deferred to before production — 14 December 2026

The owner decided not to hold other work on the MediaPlayer gate's
intermittent picture drops (1-7 of the first 30 pictures; seen on windows-2025
in 49326638514 and 49305481314 and on windows-2022 in 49393741511). The step in
`.github/workflows/art-dex-windows.yml` now has `continue-on-error: true`: it
still runs with unchanged checks and writes
`windows-media-player-results/report.json`, but its result no longer decides
the job. Merges record the MediaPlayer result as it is. Before production it is
a release blocker (docs/RELEASE-X64.md, M7): `continue-on-error` is removed and
the gate must pass on both hosts. Every other required report still decides
the job.

## M3 NDK apps: EGL/GLES for apps, libOpenSLES.so, libstdc++.so — 14 December 2026 (merged at a50a85f)

Branch `ccr-c55602af-jrd5ji-ndkapps` (from main at bdda4fb; main 02175c6,
the split APK install, merged at 3e925a2). Evidence: `docs/validation/windows-ndk-apps-2026-12-14.json`;
results: `docs/APP-COMPATIBILITY.md` ("M3 NDK apps"); design:
`art/windows/NDK-HOST.md` ("NDK apps").
- **Result.** F-Droid apps passing every pass on both hosts: 24 of 50
  (49278704350) → 30 of 50 (full gate with the matrix 49346088875 and
  compiler 49346093836 at 1069b70, green on windows-2022 and windows-2025,
  app-regression included). New: Material Files, Auxio, Transistor, Organic
  Maps, Delta Chat, Shattered Pixel Dungeon, Unciv; lost: MuPDF viewer (no
  x86_64 code, its GPU pass was already unstable). missing-ndk-library 8 → 0.
- **App GL.** The original GL JNI (EGL14/15, EGLExt, GLES10–32, EGLImpl,
  GLImpl; 1194 natives, `windows-app-gl-jni.patch`,
  `art/framework/app-gl-inputs.lock.json`) over `app_gl.cpp`: every EGL/GLES
  function of the original headers (1182) bound to ANGLE; libEGL.so and
  libGLESv*.so for ELF libraries; window surfaces are pbuffers read back and
  queued to the Surface's compositor queue; ANativeWindow functions. The
  presenter composes SurfaceView layers (no read-back for GL games).
- **libstdc++.so** (bionic's own, pinned 512eda76…) in original-libc mode;
  **libOpenSLES.so** subset over the host AudioTrack (wilhelm headers and
  IIDs; wilhelm itself not buildable here: reasons in NDK-HOST.md);
  **libmediandk.so** loads empty.
- **Also:** bionic threads that attach to the VM (TEB stack bounds),
  fallocate, flock, statfs/fstatfs, xattrs, memfd_create, media_session and
  location services, Process.getElapsedCpuTime, audio policy natives as
  without the service, the presenter's stale slot pointers (Material Files),
  the runtime's JNI libraries kept loaded after DestroyJavaVM (fixed the
  owner-scripts auto-warm crash of 49322216182 on windows-2022).
- **Regression list:** 26 apps (Auxio, Transistor, Shattered Pixel Dungeon,
  Material Files added by the three-run rule).
- **Runs.** 49292293851 (expected pin mismatch: libstdc++.so hash, pinned);
  49295208378 (link: libGLESv1_CM *Bounds functions, added);
  49300326055/49301181946 (host jar: a lambda's synthetic class, removed);
  49305481314 (e7d2ecc) windows-2025 timing failures in the framework
  device-lost suite and MediaPlayer CPU, not seen again; 49322216182
  (3b6e6b0) windows-2022 owner-scripts auto-warm crash at process end (fixed
  at 458d5cc); 49344282023 (458d5cc) green, 28 of 50; 49345502943 cancelled
  for 1069b70; 49346088875 (1069b70) green, 30 of 50; 49365875062 cancelled
  for the main merge; final 49369399500 (729ba05, main 02175c6 merged) green
  on both hosts, 30 of 50, app-regression (26 apps) and split APK gate
  included. Compiler green at each head (49301186880, 49322222726,
  49344287934, 49346093836, 49369404656). MediaPlayer on windows-2025 dropped
  first pictures once (49305481314: 23 of 30); not seen in later runs.
- **Next:** a native Looper (Aves/Flutter also needs timerfd), mknodat/mkfifo
  (Element's Realm), sun.nio.ch pipes/Net/FileDispatcherImpl I/O (Mindustry,
  WhatsApp), AudioSystem.listAudioPorts (Luanti), VLC's loader allocation,
  OsmAnd's native fault, ':' in guest file names (Binary Eye).

## Split APK install (merged at 7ec0839) — 14 December 2026 (gates 49353819104, 49353889171, compiler 49326642357, both hosts)

Branch `ccr-c55602af-jrd5ji-splitapk` (from main ab2422d; main bdda4fb
merged at 88ced9d; last code commit 89bfc08). Owner decision of 14 December
("Owner decisions" below). Design and results: art/framework/SPLIT-APK.md;
evidence: `docs/validation/windows-split-apk-2026-12-14.json`.
- **What.** `run-app RUNTIME FOLDER ...` (every `*.apk` of the folder) or
  `run-app RUNTIME base.apk ... --split X.apk` places the APKs read-only in
  `/data/app/<id>/`. In the app process `HostPackageInstaller` validates the
  set with original code: `ApkLiteParseUtils.parseClusterPackageLite`
  (package, versionCode, split names, base), PackageInstallerSession's
  required-split-type condition, `PackageParser.parsePackage` of the
  directory and `collectCertificates(pkg, false)` (verified, matching
  signers). Accepted: `splitSourceDirs`/`splitPublicSourceDirs` on the
  parsed package, so the original LoadedApk/ResourcesManager load every
  split's resources and code; native libraries of one ABI from every APK.
  Refused: `ANDRODOS_PACKAGE_INSTALL_REFUSED error=<status> message=...`,
  no app code runs. `owner-run-apk.ps1` takes a folder or base.apk plus
  split paths and reports `installed_splits` / `install_refused`.
- **Platform gaps closed.** IncrementalManager natives (no IncFS: no v4
  signature) and `libcore.io.Linux.mmap`/`munmap` for owned files,
  read-only (the v2/v3 verifier maps 1 MB chunks).
- **Gate.** `scripts/split-apk-windows-tests.py` is a required step: the
  CI-built fixture (density, Hebrew language, x86_64 ABI split with a
  MAKE_JNI_NATIVE_METHOD library, feature split with code) shows each
  split's item in its window, checked from outside, and four sets are
  refused (other signer, other versionCode, no base, no ABI split).
  owner-scripts-ci runs the owner script on the split folder and on a set
  without its ABI split.
- **Results at 89bfc08.** 49353819104 and 49353889171: every required report
  passed on windows-2022 and windows-2025 (framework with ui_verified, apps,
  WebView, MediaPlayer, owner scripts, Java, boot image, split APK,
  app-regression); no 0xC0000374. Compiler 49326642357 green.
- **Flakes seen, not from this change (details in the validation JSON).**
  MediaPlayer on windows-2025 dropped 1-7 of its first 30 pictures in 3 of 7
  runs (also in ccr-c55602af-jrd5ji-ndkapps 49305481314); one access
  violation at process end after a failed DNS lookup in owner-gpu-auto's
  resource fixture run (49340140146, windows-2022); org.fossify.clock's
  first-frame marker missing once in the regression shard.
- Open: isolated split loading has no fixture; a lone base APK is not checked
  against isSplitRequired or verified (unchanged); no install into an
  installed app; the owner's own Play-installed apps not yet run.

## M3 app fixes: connectivity JNI, asset descriptors, libandroid, host services — 14 December 2026 (merged at ffb7c09, verified on both hosts)

Branch `ccr-c55602af-jrd5ji-appfix` (from main at d3ce30f; main ab2422d
merged at 8bff7c0; evidence at 33be2e6, the docs commit after it changes
no code). Evidence:
`docs/validation/windows-app-fixes-2026-12-14.json`; results and analysis:
`docs/APP-COMPATIBILITY.md` ("M3 app fixes").
- **Result.** F-Droid apps passing every pass on both hosts: 10 of 50
  (49181225572) → 24 of 50 (full gate with the matrix
  49278704350 at 33be2e6, green on windows-2022 and windows-2025 (app-regression included); compiler 49278708781
  green on both hosts). New passes: Notally, Wikipedia, Meshtastic (no native code at start), HeliBoard, FlorisBoard, NewPipe, Fossify Gallery, AntennaPod, Calculator++, Conversations, Tasks, Etar, Loop, K-9 Mail; none lost.
- **framework-connectivity JNI.** The original
  `android_net_NetworkUtils.cpp`/`onload.cpp` (Connectivity android-16.0.0_r1,
  pinned in `art/framework/connectivity-inputs.lock.json`) built by
  `scripts/connectivity-windows-build.py` into
  `libframework-connectivity-jni.so` beside the engine (exports only
  JNI_OnLoad; 16 natives through MAKE_JNI_NATIVE_METHOD,
  `windows-connectivity-jni.patch`); stand-in headers and
  `connectivity_host.cpp` give netd's answers for a process with no
  published network. The connectivity service is published again.
- **Asset file descriptors.** androidfw's descriptor becomes a read-only
  libcore descriptor (`AndroDosGuestAdoptReadOnlyFile`); the APK is opened by
  guest name (`windows-resources.patch`, Asset.cpp).
- **libandroid.so / libjnigraphics.so.** Provided by the engine: the original
  `native/android/asset_manager.cpp` in the resource module behind System V
  forwarders, ALooper_forThread NULL, AndroidBitmap_getInfo/lockPixels/
  unlockPixels; everything else the loud stub (list in
  art/windows/NDK-HOST.md).
- **Host services and natives.** Permission and role requests answered by
  the host (no activity in the app's process), thermalservice, launcherapps,
  user profiles, batterystats/batteryproperties, account, deviceidle,
  wallpaper, IME lists, the media service manager; components default to the
  application's process (content providers were never installed:
  androidx.startup now runs); FileKey/FileChannel locks, lstat, sensors (none),
  SELinux (disabled), IOUtil descriptors.
- **Harness.** Frame report lines are written in one WriteFile; a malformed
  line fails the run's GPU check by name (Olauncher's harness error is gone).
- **Regression list** (lock, three-run rule, real results): Editor, Fossify
  File Manager, Simple Keyboard, Feeder, Aegis, Calculator++, Fossify
  Calculator, Fossify Clock, Loop, URLCheck. KeePassDX met the rule but its
  windows-2025 GPU pass read a frame back in 49243540840 and in the
  regression job of 49257037738, so it is not added (reason in the lock's
  commit and APP-COMPATIBILITY.md).
- **Runs.** 49233299806 (c9e1e4f) green both hosts; 49236705704 (36c98a6)
  windows-2022 gate failed once in the fixture's device-lost product run
  ("Restored state not shown"; windows-2025 green; not seen in any later run);
  49243186415 (92b0358) build stopped on apt (packages.microsoft.com 403),
  dispatched again as 49243540840, green; 49247466544 (fd4dfe1) green;
  49251679783 cancelled for the main merge; 49257037738 (8bff7c0) all gate
  steps green, app-regression failed on KeePassDX's GPU pass (see above);
  49278704350 (33be2e6) green on windows-2022 and windows-2025 (app-regression included). Compilers 49233302517,
  49236708603, 49243190140, 49247470229, 49257041597, 49278708781:
  green on both hosts. No 0xC0000374 in any log read.
- **Test changes, none weaker:** app-matrix-tests.py checks the frame report
  parser (a good line parses, the Olauncher line is a RuntimeError); the
  regression list became a required check with ten apps.
- **Remains:** libEGL.so (VLC, Aves, Organic Maps), libstdc++.so in original-libc mode (OsmAnd, Shattered Pixel Dungeon, Unciv), libOpenSLES.so (Mindustry, Luanti), EGL14's JNI (Delta Chat, Element), media_session (Auxio, Transistor), memfd_create (KISS), Camera JNI (Open Camera), FileDispatcherImpl.pread0 (WhatsApp), wifi and FEATURE_WIFI (ConnectBot), WebView methods (two browsers), Termux and Binary Eye (no window), Material Files (getxattr, statfs), app crashes (Olauncher, Read You, Librera, Just Player). Not done: a native Looper (ALooper_addFd/pollOnce), ANativeWindow, AAsset_openFileDescriptor, a permission prompt.

## MediaPlayer is a required gate (media milestone 3, follow-up) — 14 December 2026 (merged at 89550ed; gates 49245547741, 49245562989, 49245578300, compiler 49245592299, both hosts)

Branch `ccr-c55602af-jrd5ji-mediaplayer` (from `ccr-c55602af-jrd5ji` at
c82f16c; main 178cab2 merged at 8a75172; head and last code commit
92ee655 before these docs). Evidence: full gates 49245547741, 49245562989,
49245578300 and compiler 49245592299 at 92ee655, all green on windows-2022
and windows-2025; `docs/validation/windows-media-player-2026-12-14.json`;
design and cause in art/framework/MEDIA-HOST.md ("The player's start-up").
- **Cause (measured, run 49161459976).** NuPlayer asks its AudioSink for
  500 ms, fills it in ~35 ms and drains again only after half of it; the
  host track, like AudioFlinger's (start threshold = buffer), presented
  nothing until full, so NuPlayer's first timestamp with a position came at
  ~300 ms, MediaClock had no anchor until then, and pictures 1-6 were
  dropped together as >40 ms late (`render=0` at 301 ms). The earlier
  diagnosis had the mechanism right but not the device: a device's track
  at the pinned source also starts only with a full buffer. After the seek
  the 23552 frames never reached the threshold and the host discarded them
  at `stop()` (host fault), leaving the clock to the pictures (the 512 ms).
- **Fix.** The player's sink sets its track's start threshold to one mixer
  period (host choice, `setStartThresholdInFrames`; AOSP's AudioOutput
  leaves the buffer); AudioOutput's `getPlayedOutDurationUs`; host
  AudioTrack as libaudioclient/AudioFlinger (`stop()` of a filling track
  plays out, no stale timestamp after a restart, INVALID_OPERATION while
  stopping); the audio server starts its output with the first ready track
  and takes a period at once; the Surface renderer waits on a
  high-resolution timer. NuPlayer and its thresholds are unchanged.
- **Gate.** The CI step has no `continue-on-error`; the Linux `--play`
  reference fails the build again (its sink now models the Windows sink,
  and the tool polls the position while playing, as an app does).
- **Window input race (GPU window stress).** At 63e6c68 gate 49234391147
  failed on windows-2025: stress run 1 lost its click, typing, keys and UI
  stages because `HostActivityLauncher` took a frame recorded before the
  click listener ran (HWUI commits it from the RenderThread after the UI
  thread's poll saw the new text). The race predates this branch (the
  click's frame was the 4th or 5th in the 19 other runs read, including
  main's 49169805756 and 49181225572); the audio and timer changes only
  move timing. Fix (92ee655): `DrawnFrame` waits for the frame of the first
  traversal that drew the new state (frame commit callback; a message after
  the traversal in software). Checks, stress count and timeouts unchanged.
- **Test fix (none weaker):** the test's expected picture times were
  rounded (966667 us) while the clip's are truncated (966666 us), so the
  picture checks could never pass; they now equal, and are checked
  against, the reference decode's times.
- **Results at 92ee655.** All three gates green on both hosts: MediaPlayer
  CPU and GPU (30 + 15 pictures, none late, drift 13-44 ms, reference PCM,
  completions 1004-1017 ms), GPU window stress 4/4, apps and framework
  probe passed, Linux reference passed.
- Open: the windows-2025 CPU drift reached 44 ms (limit 50) once: pictures
  shown before the sound's first timestamp anchors the clock; WASAPI's
  queued frames are not subtracted from the timestamp and the renderer
  reset at the end of a burst cuts its last queued milliseconds (owner PC
  only); the earlier milestone 3 gaps.

## Owner decisions — 14 December 2026

The owner answered yes to every open decision listed after M3:
- **Google.** The owner states that Google has approved and licensed Play
  services for AndroDos. What this changes:
  - Work on running Google Play services in the engine may start.
  - The licensed Google packages are needed for that work. They come from
    Google's partner channel, through the owner, and are never fetched from a
    mirror or copied off a phone.
  - The repository is public, so Google binaries are never committed to it,
    and they are not shipped until the terms that allow redistribution are on
    record.
  - Until then, Google prebuilts stay CI-comparison only.
  - Certification (CTS/GTS and Google's device attestation) is Google's
    process. Its integrity verdicts come only from Google.
- **WhatsApp's and the banks' integrity policies.** These are the apps'
  decisions, not ours:
  - With real Google certification, an app that needs MEETS_DEVICE_INTEGRITY
    can pass.
  - An app that needs MEETS_STRONG_INTEGRITY or hardware key attestation can
    pass only if that app's owner lifts the requirement.
- **Network in the owner's tests.** Allowed. `owner-run-apk.ps1 -Internet`
  already grants the AppContainer the internetClient capability.
- **Split APK install.** Approved. Next: install `base.apk` with its splits
  (ABI, density, language and feature splits) through the original package
  parser, with resources and native code from the splits. Implemented on
  `ccr-c55602af-jrd5ji-splitapk` (merged at 7ec0839; first entry above).

## M3 app matrix: 50 F-Droid apps, WhatsApp, Waze and banks — 14 December 2026 (merged at 42c4f92, verified on both hosts)

Branch `ccr-c55602af-jrd5ji-appmatrix` (from `ccr-c55602af-jrd5ji` at e5a4635;
merged with c82f16c and df0aea9; last code commit 146cf45). Evidence:
`docs/validation/windows-app-matrix-2026-12-14.json`; results and analysis:
`docs/APP-COMPATIBILITY.md` (M3 sections).
- **Pins.** `art/framework/app-matrix.lock.json`: 50 F-Droid apps across
  framework areas, pinned by version, URL, size, SHA-256, signer and ABIs from
  F-Droid's signed index (entry.jar against the repository certificate); all
  verified with apksig locally and with the SDK's apksigner in every CI run
  (`scripts/app-matrix-fetch.py`, v2 or v3 required). 34 ship x86_64, 13 are
  Java only, 3 have no x86_64 code (kept as the ABI class). WhatsApp: the
  official APK from whatsapp.com, pinned by its v3.1 signing lineage
  (3987d043… WhatsApp Inc. → fb920d38… WhatsApp LLC), CI comparison only. No
  APK is committed, uploaded or shipped.
- **Matrix.** Input `app_matrix` of art-dex-windows.yml calls
  `.github/workflows/app-matrix-windows.yml` beside the gate's windows job:
  apksigner on Linux, then 5 shards per host running
  `scripts/app-matrix-run.py` (app-windows-run.py's own `run()` and checks plus
  the smoke scenario: window within 150 s, first frame within 60 s, drawn, a
  click and a key dispatched, WM_CLOSE, exit 0, no native fault, guest paths
  and environment), CPU and GPU (WARP) passes, each classified by its first
  failure (`scripts/app-matrix-classify.py`), merged by
  `scripts/app-matrix-report.py` into the `app-matrix-report` artifact.
  `app-regression` runs the lock's regression list as a required check when
  `app_probe` runs (empty for now).
- **Runs.** Baseline: full gate with the matrix 49151414925 at 5af5e62 (builds
  rerun once after HTTP 429/503 from android.googlesource.com), compiler
  49151416881: green on windows-2022 and windows-2025; 6 of 50 apps pass every
  pass on both hosts; top class missing system services (16 apps). After the
  fixes: full gate with the matrix 49181225572 and compiler 49181227590 at
  146cf45, green on both hosts (gate apps Markor, KeePassDroid, MetroVault and
  Markor's GPU stress 5 of 5; owner scripts including owner-run-apk.ps1; no
  0xC0000374 in any log); 10 of 50 apps pass every pass on both hosts. Run
  49169219781 at ce7b814 (with a connectivity service) was cancelled: every
  app failed at start loading framework-connectivity-jni, and the gate's real
  app step waited 420 s per failed run; the service was removed and a run now
  stops waiting for its window when the engine has ended (app-windows-run.py,
  no check changed). The MediaPlayer experiment report is false on both hosts,
  as on main (not a gate).
- **Fixes (host services, AIDL, measured in the matrix):** shortcut,
  clipboard, textservices, jobscheduler (jobs kept pending, never reported as
  run), power, appwidget, role, uimode, restrictions, device_policy;
  notification channels kept and listed; `getAppTasks` empty, not null.
  Simple Keyboard, Aegis and URLCheck now pass; five more apps reach their
  next failure.
- **Remaining classes (final run):** missing services 9 (connectivity needs
  framework-connectivity-jni; thermalservice; MediaServiceManager;
  batterystats), missing NDK system libraries 9 (libandroid, libEGL,
  libstdc++ and libOpenSLES in original-libc mode), Java crashes 9 (the
  permission and role request dialogs, launcherapps, WorkManager, a provider,
  a font resource), asset file descriptors 4, missing JNI 4 (sensors,
  Linux.lstat, FileKey.init for WhatsApp), arm-only 2.
- **Closed source.** WhatsApp ships x86_64 code; uses FCM, Google sign-in,
  Maps, Play Integrity and key attestation, and has root/emulator checks;
  whether it registers without a Play Integrity verdict is WhatsApp's
  decision. Bank apps requiring MEETS_DEVICE_INTEGRITY need Google to certify
  the environment; those requiring MEETS_STRONG_INTEGRITY or hardware key
  attestation cannot work in a Windows process. Waze needs Play services (a
  Google licence) and an x86_64 split or translation.
- **Owner:** `scripts/owner/owner-run-apk.ps1` in the bundle runs an APK (or
  base plus splits) the owner extracted from his phone and writes a redacted
  `owner-apk-report.json`; no upload, no network unless `-Internet`. Run in CI
  from the bundle on Markor (passed on both hosts).
- **Test changes, none weaker:** new lock and classifier tests, the
  owner-run-apk CI check, the app-regression gate; app-windows-run.py only
  stops waiting for a window once the engine process has ended.
- **Observed, not fixed:** when an app dies before its first frame the
  engine's `ANDRODOS_FRAME_STAGES` line carries a NullPointerException, which
  the gate's frame-stage parser cannot split (Olauncher, windows-2022).

## Media milestone 3: video decoders, WebM, MediaMuxer; MediaPlayer an experiment — 13 December 2026 (merged at 22e900a, fast forward; the reviewer read both hosts of full gate 49142769600 and compiler 49142771670 at c0328ba)

Branch `ccr-c55602af-jrd5ji-media3` (from `ccr-c55602af-jrd5ji` at 9bbb4e8;
main merged at 18a2cf6, 5d8519d and e5a4635; head c0328ba, last code commit
8bd2214). Evidence: full gate 49142769600 (all nine probes) and compiler
49142771670 at c0328ba, green on windows-2022 and windows-2025;
`docs/validation/windows-media-video-2026-12-13.json`; design and gaps in
art/framework/MEDIA-HOST.md ("Milestone 3").
- **Gate (required).** Codec2 software video decoders from pinned AOSP
  source: AVC (libavc, Apache-2.0), VP8/VP9 (libvpx, BSD-3), AV1 (libgav1,
  Apache-2.0); the WebM extractor (libwebm, BSD-3); MediaMuxer with its
  MPEG-4, WebM and Ogg writers (libogg, BSD-3) and its JNI (8 natives,
  MAKE_JNI). Four clips are synthesized and encoded in CI by the pinned
  FFmpeg (CI only, never shipped). The Linux build's decode equals FFmpeg's
  picture for picture; on both hosts, in all nine product runs, the app's
  decodes (client buffers, Image pictures, times) and its MP4/WebM remuxes
  equal the Linux reference, and media-codec-reference.exe gives the same
  outside the app. Codec output to a Surface reaches a SurfaceView through
  the compositor (also under A6's GPU presenter: a window with SurfaceView
  layers is composed on the CPU, `present_shared` declines it).
- **Pin moved:** clip-vp9.webm is video-only (CI's libopus encoded the
  chord differently, run 48301622455); the lock records it.
- **MediaPlayer (experiment, not a gate):** original MediaPlayer JNI (49
  natives), libmedia client and NuPlayer in process behind an in-process
  media.player service (design choice and reasons in MEDIA-HOST.md). The CI
  step runs with continue-on-error and uploads its report; the Linux
  reference records its verdict without failing the build. On both hosts
  it prepares, plays, seeks, completes twice, writes the reference PCM and
  shows the clip in the window (CPU and GPU), but drops 5-6 of the first
  30 pictures and once reported a stale position at the second completion.
  Best diagnosis: the host AudioTrack returns no timestamp (WOULD_BLOCK)
  until its track is active, about 0.5 s of written sound, so NuPlayer's
  MediaClock is anchored late and early pictures are judged late; fix the
  start-up timestamps in art/framework/windows/audio_track.cpp, then make
  the step a gate.
- Open: H.264 patent coverage (owner decision, like FDK-AAC); installer
  notices for libvpx/libwebm; zero-copy video; HEVC, encoders; ExoPlayer.

## A6 GPU frame time: frame stages, shared frames, app shader cache — 10 December 2026 (merged at 9909d00, fast forward; the reviewer read both hosts of full gate 48436901280 and compiler 48436905146)

Branch `ccr-c55602af-jrd5ji-gpuperf` (from `ccr-c55602af-jrd5ji` at 5d8519d;
instrumentation ef42c4b, shared frames and cache 2751c07, last code commit
f04621f). Evidence: `docs/validation/windows-gpu-frame-stages-2026-12-10.json`;
design: `art/framework/GPU-HOST.md` "A6: GPU frame time".
- **Like-for-like measurement.** `software_ms` was only the UI thread's
  Canvas drawing, `hwui_ms` HWUI's whole RenderThread frame with the GPU
  wait and the readback. New `ANDRODOS_FRAME_STAGES` (one clock,
  `frame_clock.h`): ui, sync, draw, flush, swap, readback, post, compose,
  present_wait, present, present_readback, display (DWM vertical blank),
  total, to_screen, p50/p95/avg/max/n each, the same for both renderers.
  HWUI's flush and swap are marked in `SkiaOpenGLPipeline.cpp`
  (`windows-hwui-gpu.patch`). Shader time per context
  (`ANDRODOS_GPU_SHADERS`) and on the self-check's COMPARE line.
- **Costs found (WARP, before):** two full-frame `glReadPixels` per frame
  (HWUI's swap, and the presenter's swap chain at every present, only
  needed by readWindow), three CPU copies, two swizzle loops, an upload,
  and `GrSyncCpu::kYes` (a glFinish) in the presenter. Fixture GPU window:
  swap 7.6 ms (readback 6.5), present 14.5 ms, total 37 / 115 ms p50/p95;
  MetroVault total 278 ms (presenter queue 200 ms).
- **Shared frames.** HWUI draws into D3D11 textures (client-buffer
  pbuffers); the swap copies the frame on the GPU into a keyed-mutex slot
  shared with the presenter's device and queues the slot, no pixels. The
  presenter composites the window's frame and children on the GPU (as the
  CPU compositor did), submits without waiting, swaps with interval 0, reads
  its swap chain back only while readWindow asks. CPU readers (capture,
  readWindow, GDI after a device loss) read a frame on demand. After:
  fixture swap 0.4 ms, present 8.5 ms, total 14 / 92 ms (2025), 11 / 94
  ms (2022); Markor total p50 33-53 → 10-23 ms, KeePassDroid 21-38 → 6-9,
  MetroVault 278 → 60 (2025). The two-context design and the processor-pool
  lock are unchanged.
- **Shader cache.** Android's EGL blob cache (`EGL_ANDROID_blob_cache`) for
  the self-check's, presenter's and HWUI's displays, in the app's own cache
  directory (`com.android.opengl.shaders_cache`, from
  `HardwareRenderer.setupDiskCache` through the original JNI, or from
  `ANDRODOS_APP_ID` in run-app). Markor's HWUI shader wait 316-335 ms →
  10-11 ms on every later run (18/18 hits); fixture second process 244-257
  → 17 ms.
- **CPU and memory (WARP):** GPU-pass CPU Markor 27.2 → 22.7 s, KeePassDroid
  21.4 → 18.1 s (2025), 6.9 → 5.3 s (2022); peak working set 15-45 MB lower.
  MetroVault's CPU is unchanged on 2025 and higher on 2022 (21.8 → 23.8 s):
  it now presents every frame. The rest is WARP rasterizing on the CPU.
- **Runs:** baseline full gate 48402779828 (ef42c4b) green on both hosts;
  48409090487 (2751c07) failed on both: real apps' GPU passes printed no
  `ANDRODOS_GPU_FRAMES` (a run-app process ends after its report with
  threads left, before the presenter shutdown that printed it); fixed in
  f04621f by reporting with `ANDRODOS_FRAME_STATS`. Full gate 48427896784
  and compiler gate 48431614329 (f04621f) green on windows-2022 and
  windows-2025. The builds of 48402779828 and 48409090487 were each rerun
  twice after HTTP 429 from android.googlesource.com (the media source
  fetch); nothing else was rerun.
  At the docs head 3362f22 (code as f04621f): full gate 48436901280 and
  compiler gate 48436905146 green on windows-2022 and windows-2025 (every
  HWUI run shared, readback=0; Markor's later runs 18/18 cache hits).
- **Test changes, none weaker:** the frame stages required in every window
  gate; every HWUI run on WARP must share every frame with no readback on
  the way to the screen; the shader cache must be hit by the fixture's
  second GPU persistence process and every later run of a real app's GPU
  pass; the owner scripts' CI runs six runs (auto, auto-warm, cpu) with the
  parsed stages.
- **Owner:** rerun `owner-gpu-auto.ps1` (and `-Diagnose`) on the Iris Xe
  from the next bundle; send `owner-gpu-report.json`. It has the stages per
  run, `auto` and `auto-warm` (second launch with the cache), the frame
  path (`hwui-shared`/`presenter-shared` expected) and shader times.
- **Remains:** hardware numbers; one GPU copy per frame stays (HWUI's
  texture into the slot); a SurfaceView's layers (media milestone 3) take
  the CPU composition path until the presenter composes them (merge note in
  GPU-HOST.md); a terminated HWUI display falls back to readback.

## GPU crash root cause: Skia's processor pool — 9 December 2026 (merged at 21716fa; the reviewer read both hosts of full gates 48357484623 and 48384896282, stress 48357517603 and compiler 48384901920)

Branch `ccr-c55602af-jrd5ji-gpucrash` (from `ccr-c55602af-jrd5ji` at
18a2cf6; fix commit f6ece2d, test-script fix 90069c2, last code commit
f42e097: the WER LocalDumps step removed again). Evidence:
`docs/validation/windows-gpu-processor-pool-2026-12-09.json`.
- **Root cause.** Skia allocates every `GrProcessor` (fragment and transfer
  processors) from one `GrMemoryPool` per process (`GrProcessor.cpp`).
  Skia's Android configuration (`SkUserConfigManual.h`, reached through
  `win/include/config/SkUserConfig.h`) defines `SK_BUILD_FOR_ANDROID_FRAMEWORK`,
  and under it the pool takes no lock ("in the Android framework there is
  only one GrContext"; the built DLL's `GrProcessor::operator new/delete`
  call `GrMemoryPool` with no spinlock). An AndroDos GPU app process has two
  contexts drawing at once: HWUI's RenderThread and the window presenter
  (`gpu_present.cpp`). Their processors raced in the unlocked pool. Every
  earlier crash is one of its signatures, on either thread: `0xC0000374` in
  `SkBlockAllocator::releaseBlock` <- `GrProcessor::operator delete` <-
  `GrPipeline::~GrPipeline` (runs 48160656630, 48182949658); `ud2` in the
  abstract `GrFragmentProcessor` deleting destructor reached from
  `BlendFragmentProcessor` <- `DeviceSpace` <- `GrPipeline` (a processor
  destroyed twice, 48314214550 on 2025); a jump to `0x100000000` from
  `GrGLSLProgramBuilder::emitAndInstallXferProc` (a corrupted vtable,
  48314214550 on 2022, 48128340945). The other suspects were checked and
  cleared: the buffer queue copies each frame and keeps its own size; each
  EGL context is current on one thread only (HWUI's on the RenderThread, the
  presenter's on its thread, ANGLE displays distinct by their feature
  overrides); `GrDirectContext`s are abandoned before their EGL contexts go;
  no AHardwareBuffer, no blob cache (`EGL_ANDROID_blob_cache` not offered);
  one CRT heap (msvcrt) for every Skia allocation.
- **Fix.** `art/framework/windows-skia-gpu.patch` keeps the pool's
  spinlock on Windows (what every Skia client but the Android framework
  has); `framework-skia-gpu-windows-build.py` applies it to a private copy of
  `GrProcessor.cpp` (patch and compiled hashes in its report; the cache key
  includes the patch). No GPU/EGL glue change, no change near the media
  path.
- **Reproducer and required checks.** `ANDRODOS_GPU_TEST=concurrent-contexts`
  (forwarded by the engine as an exact value; `gpu_check.cpp`, after the
  self-check): four threads allocate, fill, check and free 960000 blocks
  through `GrProcessor::operator new/delete`, then three `GrDirectContext`s
  on three threads, each on its own ANGLE display
  (`EGL_PLATFORM_ANGLE_DISPLAY_KEY_ANGLE`), draw 40 frames of clipped
  gradients at once and the self-check picture, compared with the CPU
  raster. Before the fix it crashed every time on both hosts (runs 48339817611
  and 48339843876 at e1291d8): under full page heap four pool threads faulted
  at once in `GrMemoryPool::release+0x15` <- `GrProcessor::operator delete`.
  The gate now also runs the fixture's GPU window gate 4 more times and
  Markor's GPU pass to 5 runs (about 3 minutes per host); the `gpu_stress`
  input raises both to N runs per app. No run may fault; faults are named with
  the build's `native-symbols.json` (`scripts/crash-symbolize.py`).
- **Runs.** Before the fix, run 48339817611 (gpu_stress=10, e1291d8): besides
  the concurrency check, 2022 MetroVault (RenderThread,
  `visitTextureEffects` in `gatherProxyIntervals`), 2025 Markor run 5 (on the
  presenter thread: `asTextureEffect` from `GrMatrixEffect` uniforms) and the
  2025 fixture stress run 10 (RenderThread, `~GrProcessorSet`) faulted.
  After it: full gate 48357484623 at 90069c2 green on windows-2022 and
  windows-2025; compiler gate 48340161001 at f6ece2d green on both; stress run
  48357517603 at 90069c2 (gpu_stress=20) green on both hosts: per host Markor,
  KeePassDroid and MetroVault 20 of 20 GPU runs each, the fixture's GPU
  window gate 20 of 20, the concurrency check passed, no fault (before the
  fix, gpu_stress=10: 1 fault in 40 GPU runs on 2022, 2 in 40 on 2025, and the
  concurrency check crashed on both).
  At the docs head 2501db5 (code as f42e097): full gate 48384896282 and compiler
  gate 48384901920 green on windows-2022 and windows-2025 (concurrency check
  passed, fixture stress 4 of 4, Markor GPU 5 of 5, every app passed, no fault).
- **Test changes, none weaker:** new required concurrency check and stress
  runs; the real apps' and fixture's checks are unchanged.
- **Remains:** WER cannot keep a minidump of an app process; tried with WER
  LocalDumps in runs 48339817611 and 48339843876 and removed again: its job ends it
  on an unhandled exception (`JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION`);
  an in-process `MiniDumpWriteDump` into the app's data would need an engine
  change. Under full page heap the GPU window gate cannot finish (the job's
  memory limit: `bad_alloc` thrown through the SysV bridge in
  `compositor_capture`), so page heap is useful only for the concurrency
  check. The owner's hardware run (Intel Iris Xe), which also crashed in GPU mode,
  has the same two contexts; expected to be this bug, still to be repeated
  with this fix.

## Owner PC: hardware GPU confirmed on Intel Iris Xe — 9 December 2026

The owner ran `owner-gpu-auto.ps1 -Diagnose` and the full run from the bundle
of run 48216612179 (main at 697650d) on their PC (Windows 11 Pro 26300,
i7-1260P, Intel Iris Xe, driver 31.0.101.4255). Record:
`docs/validation/owner-pc-gpu-hardware-2026-12-09.json` (summary only; the
owner's files are not in the repo and held no user name, computer name or path).

- Diagnosis: inside and outside the AppContainer, ANGLE initializes on the
  Iris Xe by LUID (`luid_match=1`), by the default hardware path and on WARP;
  no ANGLE debug messages. The 0x320A fix of 697650d is confirmed on hardware.
- Full run: `ANDRODOS_GPU_SELECT=hardware reason=self-check-passed` for the
  fixture and Markor (WARP skipped as software); self-check 64,879 of 65,536
  pixels identical, max difference 67; all four runs (auto and forced CPU)
  exit 0, close by themselves, no display/load errors, no device loss.
- Follow-ups (A6): GPU frames cost more than CPU frames on this PC (hwui avg
  6.7-10.4 ms, p95 up to 49 ms, vs software avg 0.5 ms); the two counters do not
  measure the same span, so first make the measurement like-for-like, then work
  on GPU frame time. The first GPU run took 9.4 s to show its window (shader
  compile, likely): measure and consider a shader cache.

## Host environment and goal item 7 — 9 December 2026 (merged at a0216a3, fast forward; the reviewer read both hosts' reports of run 48325115896, compiler 48314220335, libc probe 48314224591)

Branch `ccr-c55602af-jrd5ji-hostenv` (from `ccr-c55602af-jrd5ji` at
9bbb4e8; last code commit 33e613d). Evidence: `docs/validation/windows-host-environment-2026-12-09.json`.
- **Test first.** The fixture's `HostEnvProbe.java` and `jni/fixtureenv.c`
  dump everything an app can learn about its machine (the whole Java
  environment, every system property, `Os.getenv` and native
  `environ`/`getenv` for Windows and Android names, uname, getpwuid,
  `Environment`'s directories, getcwd, canonical paths, realpath,
  `readlink(/proc/self/fd/N)`, `/proc/self/cmdline` and `environ`, 8.3 and
  `..` probes); `require_host_environment` and
  `require_guest_environment_line` (framework-windows-tests.py, also for the
  real apps in app-windows-run.py through `ANDRODOS_APP_ENV`) require no value
  with the runner's user, computer, a drive path, `\Users\` or a host
  directory, and an Android 16 app process's values. On the old engine (run
  48275594864 at fff2b41, both hosts) it failed as it should: `USERPROFILE`,
  `APPDATA`, `LOCALAPPDATA`/`TEMP`, `SystemRoot` and the engine's
  `ANDROID_*`/`ANDRODOS_*` values in `System.getenv()`, `user.dir` and the
  canonical `..` under the user's profile, the computer's name from
  `Os.uname()`, `user.name` unknown, and `/PROGRA~1` existing (canonical
  `/Program Files`, 53 entries).
- **Environment.** One table for Java and native code
  (`art/windows/java/guest_environment.cpp`, exported by the VM module):
  init.environ.rc at android-16.0.0_r1, init's `PATH`, `DOWNLOAD_CACHE`,
  `BOOTCLASSPATH`/`DEX2OATBOOTCLASSPATH` naming the engine's boot jars where a
  device has them; the original `ActivityThread` adds `TMPDIR` (the cache
  directory), as on a device. `ProcessEnvironment` (native-bootstrap.patch),
  `Os.getenv/setenv/unsetenv`, the original libc.so's host table and the
  subset's `getenv`/`environ` read it. The process's Windows block keeps the
  engine's host values; the WebView provider gets the engine's admission
  from `HostWebViewRuntime.admitted()` (no folder), not from `getenv`.
  `user.dir` `/`, `user.name` `u0_a0`, `Os.uname()` Linux/localhost.
  `os.name` is now Linux, so libcore's `DefaultFileSystemProvider` falls back
  to the hosted provider when `LinuxFileSystemProvider` cannot load (pinned
  host patch moved 591bce5b... -> 4baa3188..., `art/vm/java-source-profile.json`).
  Conscrypt's CA store is staged at `system/etc/security/cacerts`.
- **Goal item 7 (a), 8.3 short names: was open, closed.** The guest's `/` is
  the runtime directory with the mounts over it (`translate_guest`); every
  name, absolute or relative to `/`, resolves inside it, so `/PROGRA~1`,
  `/Users` or `../../..` never reach the drive; DOS device names are refused;
  a short name inside a mount (`/data/user/0/COMAND~1.RES`) resolves to the
  same guest directory. libbase (ART's opens) and now ART's
  `OS::FileExists`/`DirectoryExists` (`scripts/art-dex-windows-build.py`) use
  the same resolution for rooted names.
- **Goal item 7 (b), CanonicalPath: was partly open, closed.** The earlier
  fix covered `/system` only; `java.io.File` canonical names of anything else
  were host paths without the drive, ART's `CanonicalPath` asked Windows for
  the DOS drive name (refused in an AppContainer: the engine's own
  `ANDRODOS_FINAL_PATH_APIS flags_0=5`) and `readlink(/proc/self/fd)` failed,
  so the original libc.so's `realpath` failed for every path. Now
  `restore_handle` names a handle from its NT and volume-relative names, and
  all three give guest names or an error in the app's process.
- **Test changes, none weaker:** the fixture's `/Users/Public` probe became
  `/ProgramData/Microsoft` (the probe's own text, a guest name, matched the
  `\Users\` rule); the expected app environment includes `TMPDIR`, which the
  original `ActivityThread` sets; the compiled-code test's dex location is
  the guest name `/compiled-fixture.jar` (with `user.dir` `/`, ART's
  relative-location match no longer applied).
- Runs at 33e613d: compiler 48314220335 and libc probe 48314224591 green on
  both hosts; full gate 48314214550: framework (all nine product runs with
  the host-environment checks), WebView and every real-app run passed except
  Markor's GPU pass (2022: a jump to 0x100000000 in Skia's
  `GrGLProgramBuilder`, run 2; 2025: an illegal instruction in
  `~GrFragmentProcessor`, run 3), the known intermittent HWUI-on-WARP memory
  corruption. The fresh full gate at the same commit, run 48325115896, is
  green on both hosts: framework (nine product runs, each with
  `require_host_environment`), WebView, and Markor, KeePassDroid and
  MetroVault in both passes with `ANDRODOS_APP_ENV` checked in every run.
- Remains: `/proc/self/cmdline` and `/proc/self/environ` are not served
  (ENOENT); `SYSTEMSERVERCLASSPATH` is absent (no system server); `Os.setenv`
  after the original libc.so loaded is not seen by its `environ` (libc keeps
  its own copy); SQLite's and ART's relative names (no `..` from the app in
  practice) still resolve Windows-relative to the runtime directory; the
  Windows environment block itself (readable by in-process native code that
  walks the PEB) still holds the engine's values, which the AppContainer, not
  this layer, bounds.

## Owner PC GPU run fixes — 8 December 2026 (merged at 697650d, fast forward; the reviewer read both hosts' owner-script, framework and real-app reports of run 48216612179 and the compiler run 48216615175 at e6dcbd8)

Branch `ccr-c55602af-jrd5ji-ownergpu` (from `ccr-c55602af-jrd5ji`, with main
at c4ba993 merged). The owner ran `owner-gpu-auto.ps1` from the bundle of run
48133433324 on an i7-1260P with one Intel Iris Xe (`VEN_8086&DEV_46A6`,
driver 31.0.101.4255), Windows 11 Pro 10.0.26300, Windows PowerShell 5.1.
Evidence: `docs/validation/windows-owner-gpu-fixes-2026-12-08.json`; full
gate run 48216612179 and compiler run 48216615175 at e6dcbd8, green on
windows-2022 and windows-2025.
- **Window never found.** `FindWindow(class, $null)` got `""` as the title
  from PowerShell. The owner scripts now enumerate `AndroDosWindow` windows of
  the engine's own process tree, and run in CI on both hosts from the
  assembled bundle (Windows PowerShell 5.1, `-ExecutionPolicy Bypass -File`,
  `scripts/owner/owner-scripts-ci.py`): window found, ended by itself, exit 0,
  frame statistics and proof in every run; the reboot script's two phases
  (`-AutoClick`); no private data in anything the owner sends. Running them
  in CI found three more defects the owner would have hit: both scripts
  carried two UTF-8 byte-order marks (Windows PowerShell read the second as a
  command; the bundle builder now refuses it), Get-FileHash is not found when
  powershell.exe starts from a PowerShell 7 console (the scripts hash with
  .NET), and the test app aborts over the engine's own libc subset (the
  scripts run it over the original libc.so, as CI qualifies it).
- **No hardware display ever opened** (art/framework/GPU-HOST.md "Owner PC
  run on Intel Iris Xe"): `EGL_PLATFORM_ANGLE_DEVICE_TYPE_HARDWARE_ANGLE` was
  written `0x322A`; ANGLE (validationEGL.cpp) rejects it, the value is
  `0x320A`. CI compares our values with the built ANGLE's header and opens
  the hardware request by LUID on the Basic Render Driver
  (`ANDRODOS_GPU_TEST=luid-candidate`). Failures log
  `ANDRODOS_GPU_DISPLAY_ERROR` (step, EGL error, attributes by name, LUID,
  ANGLE versions) and ANGLE's own `EGL_KHR_debug` messages; a failed LUID
  request falls back to ANGLE's default hardware adapter (never a Microsoft
  one). `gpu-diagnose` / `owner-gpu-auto.ps1 -Diagnose`: adapters, D3D11 and
  ANGLE displays inside and outside the AppContainer as JSON.
- **Host paths seen by apps** (art/framework/ACTIVITY-HOST.md "Guest
  paths"): run-app apps now see `/data/app/<id>/base.apk` and
  `/data/user/0/<id>`; libbase (ART dex/oat, libziparchive), SQLite and
  canonical paths resolve the guest mounts. Data in `first/app` moves once.
  CI requires guest paths (`ANDRODOS_APP_PATHS`) and no stderr line with the
  user's profile or the data root for the fixture and every real app. Still
  host-shaped: `user.dir`, `Environment`'s relative directories and the
  profile environment variables passed to the app process.
- **Markor's `ANDRODOS_RESOURCE_NATIVE_FAULT`** (pc in the boot image's
  compiled code, fault address 0, receiver register `rsi` 0, frames
  `art_quick_invoke_stub` and `ArtMethod::Invoke`): ART's implicit null check
  in AOT boot-image code (A6 M1), turned into a NullPointerException that Java
  catches. Such faults (below the first page, from executable memory outside
  any module) are now one line, `ANDRODOS_IMPLICIT_NULL_CHECK`; every other
  fault keeps the full report, and an unhandled one still reaches
  `ANDRODOS_ENGINE_FAULT`.
- The intermittent WARP crash (heap corruption `c0000374` in Skia's flush
  on HWUI's RenderThread) hit one real-app GPU run per host in run
  48182949658; it is the crash also seen without these changes (media2
  48160656630, webview2 48128340945). ANGLE's debug callback is now enabled
  only for the self-check's display (it never fired in those runs).
- Next for the owner: download `androdos-owner-test-bundle` from run
  48216612179, run `owner-gpu-auto.ps1 -Diagnose`, then `owner-gpu-auto.ps1`,
  and send both JSON files.

## Owner decision — 5 December 2026: two tracks in parallel

After `docs/STRATEGY-REVIEW-2026-12-05.md`, the owner decided to run **both**:
- **Product track C:** an Android container (Waydroid/Lepton style) on the WSL2
  kernel shipped with Windows. Plan and code moved to https://github.com/4pdara/androdos-ver.wsl2 (`docs/PLAN.md`, C1-C7); this repository keeps only the independent engine.
- **Research track A:** this Windows-native ART/Framework port, continued with
  the architecture plan A1-A8 in `docs/RELEASE-X64.md`. A1 design:
  `art/framework/ACTIVITY-HOST.md`.
The owner wants a light product with smooth app behavior and no complicated
setup. Do not reopen the direction without the owner.

## Owner decision — 8 December 2026: WebView provider

After WebView milestone 0 (art/framework/WEBVIEW-HOST.md, spike runs
48039918719 and 48041285406) the owner approved all recommendations:
1. **Provider (b):** a host `WebViewFactoryProvider` over Microsoft's
   WebView2 runtime, loaded by the original `WebViewFactory`; the framework
   above `android.webkit` stays original. The original Android WebView (a')
   stays the long-term faithful target; milestone 1 is shared by both.
2. **Job change:** apps that use WebView get a job that allows a small
   number of child processes; the engine terminates any child whose image is
   not `msedgewebview2.exe` from the runtime folder, signed by Microsoft. No
   capability is added to the AppContainer profile.
3. **No runtime on the machine:** tell the user to install Microsoft's
   Evergreen WebView2 runtime (we never ship it).
4. **Minimum runtime version:** required; below it the user is asked to
   update the runtime.

## Owner decision — 8 December 2026: language by side of the boundary

Asked before the syscall-layer work (reminder of 7 December), the owner
approved this rule:
- **Inside the app's AppContainer: C++.** The bionic/syscall layer and the
  ELF loader run in the app process next to ART
  (art/windows/NDK-HOST.md); the app's own native code runs in the same
  address space, so the AppContainer, not this layer, is the security
  boundary. C++ keeps one toolchain with ART and the original AOSP code.
  Required with it: CI runs under page heap and AddressSanitizer where the
  toolchain allows, and the existing strict Windows gates.
- **Outside the AppContainer, code that handles requests or data coming from
  an app (broker/controller side): new code in Rust**, each parser fuzzed in
  CI. A memory bug there could let an app leave its sandbox. Existing C++
  broker code is not rewritten wholesale; a component moves to Rust when it
  is substantially reworked, or earlier if review finds risk.
- Speed and resource use were judged equal for both languages (both compile
  to native code without a garbage collector); the difference is safety and
  development pace.

## Owner decisions — 6 December 2026 (third answers)

- **Store:** APKMirror is the source (the owner also has APKPure's
  permission, not needed now). One search like Google Play's, no duplicate
  listings; the APK is downloaded to the user's PC and installed there. The
  full Google Play Store is offered as well.
- **Banks and Play Integrity:** the owner asked for Play Integrity to pass
  on the PC. Recorded answer: AndroDos runs the genuine Google Play services
  so Play Integrity runs for real. Verdicts that need a Google-certified device
  can come only from certification (the route Google used for Android on
  Windows and ChromeOS), which is the owner's business decision.
- **Design and logo:** later, at the UI stage.

## Owner decisions — 6 December 2026 (second answers)

- **Priority order:** banking apps first, then WhatsApp, then Waze, then
  Chrome, then the rest; games last.
- **Banks:** every bank should work. Plan: implement what they use faithfully
  (native libraries, AndroidKeyStore, Google services, WebView) and test
  each.
- **Google services:** the original Google services (GmsCore, Play Store),
  not microG. Technically they run on uncertified Android systems (the
  device is registered by its user, as Waydroid documents); the product does
  not bundle them without Google's license and lets the user install them.
- **Store:** the owner has APKMirror's permission; sources also F-Droid,
  IzzyOnDroid and APKPure (its terms to be checked). Layout, usability and
  experience like Google Play, with AndroDos's own name and marks.
- **Reference PC:** Intel, 16 GB RAM, from 7 December. On x64, the x86_64
  variants of the priority apps (APKMirror ships them) avoid ARM translation
  for now; ARM translation stays on the list.

## Owner answers — 6 December 2026 (scope questions)

- **Apps:** WhatsApp; Israeli banking apps (Hapoalim, Mizrahi, Pagi,
  Discount and others) working and secure; games light and heavy; Waze
  (navigation must work well); Chrome. A matrix of 20-30 apps of all kinds.
- **Architectures:** ARM, x86 and x64 apps all wanted.
- **Users:** public distribution; paid Windows code signing not required,
  everything else release-ready.
- **Languages:** Hebrew, English, French for now (no CJK font needed now).
- **Google services:** full support wanted.
- **Store:** an own store besides Google's.
- **Reference machine:** the owner's PC, available from 7 December (real
  Windows restart and faster debugging).
- **Constraints told to the owner (to be decided with him):** banking apps
  commonly require Play Integrity device attestation, which a non-certified
  environment does not pass; Google's
  apps and services are licensed to certified devices, so the lawful options
  are microG-style open services or users' own installs; APKMirror's terms do
  not permit scraping or redistribution, and copying Google Play's look and
  branding is not allowed, so the store needs permitted sources and its own
  design; ARM apps on x64 Windows need binary translation (large work, slower).

## Owner decisions and state — later on 5 December 2026

- **A4 native gaps: sockets, readiness, record locks, signal delivery, ELF
  TLS, and the original libc.so as the default for apps with native code
  (merged at 48ae0cb, fast forward, reviewer checked both hosts of run 48257646586; 9 December 2026; branch `ccr-c55602af-jrd5ji-native-gaps`,
  from main at ad3d86d, merged with main at a794dbc; final code commit
  70ff2e5: full gate 48257646586 (all nine probes, experiment on), probe
  48257650350, compiler 48257654365, both hosts; earlier: at 9369ae3 (before
  the default switch) 48223668647, 48223671391, 48223674207, all green; at
  54bbd8f (switch) gate 48239961768 failed only in the owner-scripts check on
  windows-2022 (a daemon thread inside the layer at VM shutdown; fixed in
  ca48b27); at ca48b27 gate 48248959009 passed on windows-2022 and failed on
  windows-2025 in the GPU persistence run (the loader's thunk page re-protected
  while another thread ran a thunk: a bug older than this branch, exposed
  once the native-gaps checks ran on their own thread; fixed in 70ff2e5);
  `docs/validation/windows-native-gaps-2026-12-09.json`,
  `art/windows/NDK-HOST.md` "Native gaps").** In the original-libc system
  call layer (C++, inside the AppContainer): AF_INET/AF_INET6 TCP and UDP
  over Winsock (non-blocking underneath, Linux errno, options, poll bits and
  connect states), AF_UNIX in process, name resolution as bionic does it
  (the loader gives libc a `libnetd_client.so` whose `dnsOpenProxy` reaches
  an in-process netd DNS proxy answering with GetAddrInfoW, so the
  AppContainer's internetClient rule applies as for Java: EAI_NODATA
  without it), pipes as in-process channels, eventfd, poll/ppoll/select/
  pselect6/epoll on one readiness engine, fcntl POSIX and OFD record locks
  (Linux semantics, mirrored to LockFileEx at 2^62 + offset so I/O is never
  refused), file mappings at any page offset with SIGBUS past the end of the
  file, /dev/null, /dev/zero, /dev/urandom, and delivery to app signal
  handlers of synchronous faults in ELF code (SIGSEGV/SIGBUS/SIGFPE/SIGILL/
  SIGTRAP with SA_SIGINFO and a full ucontext, sigaltstack, rt_sigreturn,
  siglongjmp) and of signals a thread sends itself (raise, pthread_kill,
  kill; pending while blocked); faults outside ELF code still reach ART's
  handlers unchanged. App libraries' ELF TLS (general and local dynamic) is a
  dynamic TLS module of libc, registered by the loader glue as bionic's
  linker does (the glue's pinned hash moves: 85b2166d...); initial-exec and
  x86_64 TLSDESC are refused as bionic refuses them. Of the 237 system call
  numbers libc.so uses, 125 are handled (was 100). Tests: the fixture's
  `libfixturesys.so` (sockets, readiness with a native event loop, locks with
  two threads contending, Android's own SQLite in WAL mode, fault and
  self-signal handlers) and `libfixturetls.so`, whose results are pinned from
  Google's linker64 and libc.so on Linux (`FIXTURE_SYS`, `FIXTURE_TLS`) and
  required in every fixture product run and in the probe; `nativeNet`
  requires native DNS and TCP to fail without internetClient and to work with
  it, as the Java check. Default switch: KeePassDroid passed every run over
  the original libc.so on both hosts, so `ANDRODOS_BIONIC_LIBC` unset now
  selects the original for apps with native code and `subset` is the fallback
  flag; the real-app gate requires the default selection. The layer's
  module is pinned and its tables never destroyed, so a daemon thread still
  in native code when the VM shuts down cannot crash the exit; the loader's
  JNI and stub thunks live in dual-mapped sections whose executable view is
  never re-protected. Not yet: signals to
  other threads, timerfd/signalfd/POSIX timers, AF_NETLINK (getifaddrs),
  SCM_RIGHTS, deadlock detection in F_SETLKW, the faulting function's red
  zone when a handler returns, a getcwd other than "/".

- **Media host milestone 2: compressed audio decoding and SoundPool (merged
  into the main branch at 38497ba, fast forward, after the WebView merge;
  final runs at 38497ba: 48169660704 all nine probes and 48169666325
  compiler, both hosts green, reports read by the reviewer; 8 December 2026; branch `ccr-c55602af-jrd5ji-media2`; run
  48133057996 at e2f198c, all nine probes, both hosts, compiler run
  48133062048; merged with bbfe682 and passed again at 9c33ec8: run
  48151401709, compiler run 48151406618;
  `docs/validation/windows-media-codec-2026-12-08.json`,
  `art/framework/MEDIA-HOST.md`).** The original `MediaExtractor`,
  `MediaCodec` and `MediaCodecList` Java and JNI (102 natives through
  `MAKE_JNI_NATIVE_METHOD`, with SoundPool's) over the original extractors
  (mp4, ogg, mp3, wav, flac, aac) and Codec2 software decoders
  (`c2.android.aac/mp3/opus/vorbis/flac/raw.decoder`) of the platform
  component store, in process in the AppContainer, built from pinned AOSP
  source (`scripts/media-codec-build.py`, `media-codec-inputs.lock.json`)
  into the resource provider; `libmedia_jni.so`/`libsoundpool.so` beside the
  engine forward to it. Host parts: CCodec's role (a MediaCodec with
  libstagefright's API driving the C2 component), the codec list from the
  store, C2 linear blocks over temporary files, in-process extraction
  (`extractremote=false`, immediate data-source close), the app's
  descriptors for the extractor and SoundPool. Proof: generated test sounds
  (`media-fixture.lock.json`); the same decoders built for Linux in CI are
  the reference; the Windows tool and the app (eight decodes per run, nine
  runs per host) give it bit for bit; the server receives the decoded AAC
  stream (49152 frames) and SoundPool's Vorbis sound (static, 44100 frames)
  with the reference SHA-256. Markor, KeePassDroid and MetroVault pass and
  do not load the media JNI at startup. Licences: FDK-AAC (`c2.android.aac`)
  grants no patent licence and needs its notice and source offer in a
  binary release: owner decision before shipping (MEDIA-HOST.md). Not yet:
  video decoders, MediaPlayer/NuPlayer (milestone 3), encoders, surfaces,
  audible output on the owner's PC.
- **WebView milestones 1 and 2 (merged into the main branch at d3e3375, fast
  forward; the reviewer read both hosts' reports of runs 48161436257 and
  48161441228 at d3e3375; branch -webview2, merged with main at bbfe682; runs: see `art/framework/WEBVIEW-HOST.md`
  "Evidence" and `docs/validation/windows-webview-provider-2026-12-08.json`).**
  Provider (b) over Microsoft Edge WebView2 as the owner decided. Milestone 1:
  FEATURE_WEBVIEW, the provider package `com.androdos.webview` preinstalled in
  the runtime's /system, the `webviewupdate` service, the original
  WebViewFactory (createApplicationContext with code and resources,
  registerResourcePaths, WebViewLibraryLoader natives), call log and caller
  chain from the fixture's `new WebView(this)` to `create(WebViewDelegate)`
  required. Milestone 2: one WebView2 environment per app (profile in the
  app's data dir), started when a WebView is first shown (or CookieManager
  used), windowed controller in the activity window at the view's place,
  loads, evaluateJavascript, addJavascriptInterface (JavaBridge thread),
  WebViewClient/WebChromeClient basics, shouldInterceptRequest for assets and
  content://, CookieManager, WebSettings, `; wv` user agent,
  X-Requested-With, back/forward. Engine (`engine/src/webview_job.cpp`, C++:
  no app data parsed): the run-app job widens from 1 to 16 processes only
  when the app asks and only for the Authenticode-verified
  msedgewebview2.exe; any other child is killed (exit 0x4144574B; tested
  with cmd.exe); Windows' console host admitted once. Minimum runtime
  156.0.0.0; no runtime or older gives
  `ANDRODOS_WEBVIEW=unavailable reason=...` and a placeholder; CI updates
  windows-2022's 131 runtime with Microsoft's signed bootstrapper. 6 JNI
  natives added (all MAKE_JNI_*). Markor constructs a WebView in
  ApplicationObject.onCreate and never shows it: since WebView2 starts only
  for a shown view, all three real apps keep the one-process job (required).
  Known gaps listed in the design note.
- **A4 original bionic libc.so, proof of concept (8 December 2026; merged,
  evidence checked by the reviewer from both hosts; branch
  `ccr-c55602af-jrd5ji-bionic-libc`).** libc.so and libdl.so
  built from pinned AOSP source (`scripts/bionic-libc-build.py`,
  `art/framework/bionic-libc-inputs.lock.json`; NDK 30.0.16248370, Rust
  1.83.0), exports/imports/DT_NEEDED identical to Google's prebuilt (CI
  comparison only, never shipped). The loader rewrites every `%fs` access
  of every ELF library to TEB slots through `%gs` (libc.so: 119 + 865 + 29,
  0 unrewritten; safety-net restores counted, 0) and every `syscall` to a C++
  layer (`art/windows/java/bionic_runtime.cpp`) over the guest mounts and
  owned descriptors; unimplemented numbers return -ENOSYS and are logged.
  Selection is explicit and logged: `ANDRODOS_BIONIC_LIBC=original|subset
  reason=...`; the subset stays the default. The fixture's new
  `libfixturelibc.so` runs a broad libc suite over the original libc.so in
  every product run and must equal the same code under Google's linker64 and
  libc.so on Linux. Full gate with all nine probes passed on Windows 2022 and
  2025 (run 48113886704 at 73c8718), fast-lane probe 48113877984, compiler
  48113962898. KeePassDroid also passes over the original libc in the
  experiment (run 48113934943) but is not switched. ASan is not available
  with the project's clang-18 for MinGW (no Windows compiler-rt ASan
  runtime). Details and the syscall table: `art/windows/NDK-HOST.md`
  ("Original libc.so"); evidence:
  `docs/validation/windows-original-libc-2026-12-08.json`.
  Merged head 19112a8 verified on both hosts: full gate run 48133433324
  (attempt 2; attempt 1 stopped in the build on an HTTP 503 from the AOSP
  source server), compiler 48133437697, libc probe 48133443263; the
  reviewer read both hosts' reports (9/9 fixture runs over the original
  libc, Markor, KeePassDroid and MetroVault in CPU and GPU mode).
- **WebView milestone 0 (merged; spike evidence checked by the reviewer from both hosts; owner decided 8 December 2026, see below): architecture and AppContainer
  spike** (branch -webview; runs 48039918719 at affce34 and 48041285406 at
  e381aa4, both hosts green; `art/framework/WEBVIEW-HOST.md`,
  `docs/validation/windows-webview2-appcontainer-spike-2026-12-08.json`).
  Options compared: Chromium's android_webview ported to Windows, the
  original Android WebView (same source built for Android x86_64) on the
  engine, a host provider over Microsoft Edge WebView2, CEF. Spike (own
  workflow `webview2-spike-windows.yml`, no existing gate touched, not the
  engine): with the engine's AppContainer attributes reproduced, WebView2
  (131.0.2903.86 on 2022, 158.0.4370.45 on 2025, already on the images)
  starts, runs script, intercepts requests, keeps cookies and storage per
  app across processes and renders (pixels checked) with no added
  capability; all 7 of its processes run in the app's AppContainer SID with
  the app's capabilities (Chromium's sandbox nested inside); network only
  with internetClient; another app's SID cannot use the data. It cannot
  start under the engine's one-process job (0x80070718); composition hosting
  fails inside the AppContainer (0x8000FFFF), windowed hosting works.
  Recommended: the WebView2 provider loaded by the original WebViewFactory
  now, the original Android WebView as the long-term target. **Owner to
  decide:** the departure from original code below android.webkit, the job
  change (child processes for WebView apps), machines without the runtime,
  and a Chromium build machine. Milestones 1 and 2 in progress (branch -webview2).
- **Win.apk removed.** It belonged to a third party (israel2176) and is not part of
  this project. The manager now has its own APK verifier
  (`src/AndroDos.Core/ApkVerifier.cs`, APK Signature Scheme v2/v3, binary
  manifest via `BinaryXml.cs`). The last external-engine adapter was removed
  from the manager on the owner's request (7 December 2026); the manager
  launches the independent engine through `run-app` from an engine bundle
  folder (`AndroDos.Engine.exe`, `runtime\`, `framework.jar`,
  `framework.jar.sha256`; `configure-engine FOLDER`), with `--internet` only
  for apps whose manifest requests INTERNET (manager run 47718706415 at
  4bd7033 passed on Windows 2022/2025). Manager run 47568476949 at f17bc64 passed on
  Windows, including the verifier against F-Droid RPN and tampered copies.
- **Problem reports.** Per app, "דוח תקלה" (or `AndroDos.Cli report ID FILE.zip`)
  writes a redacted ZIP with recent launch/install logs and exit codes
  (`src/AndroDos.Core/ProblemReport.cs`) so users can send crashes to the owner.
- **Repository split.** The container track lives in
  https://github.com/4pdara/androdos-ver.wsl2. This repository is the
  independent engine only.
- **A1 steps 1-2 (local Binder, host servicemanager)** passed on Windows
  2022/2025 in run 47572906171 at 72147a7
  (`docs/validation/windows-activity-host-binder-2026-12-05.json`). Two Windows
  rules found on the way, recorded in `art/framework/ACTIVITY-HOST.md`:
  `@CriticalNative` functions take no `JNIEnv*`/`jclass`, and every native must
  be registered through the `MAKE_JNI_*` macros (SysV-to-Win64 adapter). Faults
  under ART trampolines are now recorded by a last vectored handler
  (`ANDRODOS_ENGINE_FAULT`); resolve the RVA with `llvm-nm` on the build
  artifact's `AndroDosArtVm.dll`.
- **A1 is qualified** (run 47616003163 at 8a93abb,
  `docs/validation/windows-activity-lifecycle-2026-12-06.json`): the signed
  ResourceActivity runs onCreate..onDestroy through the original ActivityThread
  and host services (`art/framework/host/java`), with its window added and laid
  out by the original ViewRootImpl. Natives added on the way live in
  `art/windows/java/framework_*.cpp` and the HWUI/graphics/text JNI patches
  (`art/framework/windows-*-jni.patch`, audited by
  `scripts/framework-canvas-jni-audit.py`).
- **A2 first part is qualified** (run 47628893294 at c61f1a6,
  `docs/validation/windows-window-click-2026-12-06.json`, required by
  `scripts/framework-windows-tests.py` with `ANDRODOS_ACTIVITY_HOST=2`):
  `framework_parcel.cpp` (all Parcel natives, libbinder layout, in-process),
  `framework_surface.cpp` (transactions, BLASTBufferQueue, Surface lockCanvas
  through `art/framework/windows/window_canvas.cpp`, SyncFence, the Win32
  window thread and `HostCompositor`), `framework_motion.cpp` (MotionEvent and
  KeyEvent), `framework_queue.cpp` sources and `framework_input.cpp` dispatch.
  The window draws, a click through the Win32 window runs the original
  OnClickListener and the frame is redrawn.
- **Hebrew text (A2) and persistence (A3) are qualified** (run 47635935983 at
  42acee3, `docs/validation/windows-hebrew-text-and-persistence-2026-12-06.json`):
  the host input method commits Win32 text into the focused EditText through
  its original `IRemoteInputConnection`; `ANDRODOS_ACTIVITY_HOST=3` runs the
  app twice over one profile and data directory and requires the saved state
  back. File writes (`owned_files.cpp`, `os_bootstrap.cpp`, `file_system.cpp`)
  are allowed only where the AppContainer ACL lets Windows write.
- **A2 is qualified** (run 47641126560 at 074f26a,
  `docs/validation/windows-window-ui-2026-12-06.json`, ui_verified true for the
  fixture): `framework_keys.cpp` (KeyCharacterMap, key labels),
  `framework_velocity.cpp` (VelocityTracker), `HostInputManager`,
  `HostKeyboard` (original Virtual.kcm), resize through `IWindow.resized`,
  hover/wheel as a mouse source, WM_CLOSE finishing the activity, and
  `art/framework/windows/refbase_jni.cpp` (VirtualRefBasePtr for ripples).
- **A3 product run mode is qualified** (run 47642767683 at c678b12,
  `docs/validation/windows-product-run-2026-12-06.json`):
  `AndroDos.Engine.exe run-app RUNTIME APK FRAMEWORK SHA DATA_ROOT APP_ID`
  runs a signed APK interactively in the persistent profile
  `AndroDos.App.<id>` (SID derived from the name) and `DATA_ROOT/<id>/first`.
  Three runs driven from outside the engine (click, close) keep the count; the
  third runs after `DeleteAppContainerProfile` (the Windows-restart
  simulation: hosted runners cannot reboot), with the same SID and data.
- **A3 is qualified for the fixture with SQLite** (run 47646381429 at
  f34294e, `docs/validation/windows-sqlite-product-run-2026-12-06.json`):
  original sqlite3 3.44.3 and the original android_database_* JNI
  (`art/framework/windows-sqlite-jni.patch`, `sqlite-inputs.lock.json`;
  CursorWindow on the heap without ashmem). The rows written across the three
  product runs are read back by Python's SQLite. Needed for it: `Os.statvfs`
  (`os_bootstrap.cpp`) and the `/data` guest mount (`guest_system_path.hpp`,
  mapped to ANDROID_DATA). The jobs of that run ended as cancelled only
  because the Markor step hit the 8-minute job limit (now 30 with `app_probe`).
- **M2 acceptance passed with Markor** (run 47676078972 at 8cc4e0e,
  `docs/validation/windows-markor-m2-acceptance-2026-12-06.json`): on Windows
  2022/2025, driven from outside, Markor creates a note with Hebrew text,
  saves it, and reopens it in a second run and in a third run after the
  profile registration was deleted (the restart simulation). The test reads
  the file from outside and finds exactly the typed text. Built for it:
  child-window composition (dialogs dimmed and blended over their activity,
  modal touch routing), the window manager's child layout, surface insets,
  FileObserver, trust/notification services, the AnimatedVectorDrawable and
  PathParser JNI, and `/storage/emulated/0` as a guest mount. Hebrew weight fixed
  (9d3de21, verified in run 47678011667). Open: a real Windows reboot, a CJK font.
- **A7 first part (network from Java) is qualified** (run 47689106264 at
  9b6a68f, `docs/validation/windows-network-https-2026-12-06.json`): in the
  product run, the fixture app inside its AppContainer resolves DNS
  (GetAddrInfoW), connects TCP (`java.net.Socket`, HTTP/1.1 200) and fetches
  `https://example.com/` through `HttpsURLConnection` with TLS by Conscrypt
  (BoringSSL, Android's CA certificates, `TLS_CHACHA20_POLY1305_SHA256`) on
  Windows 2022 and 2025. Run 1 has no `internetClient` capability and Windows
  refuses DNS; runs 2-3 (`run-app --internet`) succeed. Built for it:
  `art/windows/java/owned_sockets.cpp` (Linux socket calls over Winsock,
  errno/EAI translation, in-process `socketpair` and `dup2` for
  PlainSocketImpl's close marker, fdsan tags per descriptor number,
  `gai_strerror`), and the VM's thread CPU time through the calling thread's
  pseudo-handle (CheckJNI times `Get*Critical`; Java-started threads have no
  pthread handle). Next in A7: WebView and media.
- **Security items closed** (same run): `java.io.File` canonical names of
  `/system` files stay guest names for existing and missing files with the
  runtime under the 8.3 spelling `RUNNER~1` (a missing file resolves through
  its nearest existing directory by handle), and ART's native `CanonicalPath`
  translates guest names through the same mounts (`art/windows/vm/file_platform.cpp`).
- **A4 first acceptance passed** (run 47710512928 at 062faa3,
  `docs/validation/windows-ndk-library-2026-12-06.json`, design
  `art/windows/NDK-HOST.md`): the fixture's NDK library (official NDK,
  x86_64) is extracted to nativeLibraryDir, loaded by
  `System.loadLibrary` through `art/windows/java/app_native.cpp` (ELF64
  loader: RELA/APS2/RELR, hash exports, DT_NEEDED, initializers, stack
  canary rewrite; bionic subset in the System V convention), and its JNI
  method runs two pthreads over mmap regions and files in the app's files
  directory: `threads=2 files=2 sum0=8355840 sum1=8355840` in all three
  product runs on Windows 2022 and 2025, whole gate green (Markor too).
  Found on the way: ART calls natives System V but its JNIEnv/JavaVM tables
  are Windows-convention (AOSP's jni.h members lack JNICALL); ELF code gets
  shadow System V tables, and its entry points are reached through
  env-swapping thunks. The product run now requires the exact result.
  Next for A4: real apps' libraries (libc++_shared, more of bionic: stdio,
  locale, sockets from native code, ELF TLS), then AArch64 translation.
- **A4: C++ over libc++_shared.so passes** (run 47715847819 at 25004cb,
  `docs/validation/windows-ndk-cpp-library-2026-12-07.json`): the fixture's
  C++ library and the NDK's libc++_shared.so (2493 symbols, 1893 stack
  canary reads rewritten, 40 imports bound to loud stubs and listed in the
  load log) run std::thread/std::mutex, a thrown and caught C++ exception
  with a Hebrew message (unwinding through dl_iterate_phdr) and string
  streams: `sorted=19 total=60 caught=שלום` in all runs on 2022 and 2025.
  Added on the way: stdio over `__sF`, the C.UTF-8 locale, 32-bit wchar_t
  text, stat, syscall (futex, gettid, getrandom), rwlocks, one aligned heap
  for all app allocations (posix_memalign blocks are free()-able). Now
  required by the product run. Research (owner-approved, separate
  branches): original bionic as ELF with a syscall layer, and whether
  Windows lets user mode set the FS base.
- **Original libm** (run 47725813820 at dbc4ac2, both hosts,
  `docs/validation/windows-original-libm-2026-12-07.json`): bionic libm.so
  built from AOSP source with a pinned NDK, compared bit for bit with
  Google's in CI (identical in round-to-nearest over 896,736 cases), staged
  by the engine as /system/lib64/libm.so (pinned hash), required by the
  product run (26 exact results). Next in A4: real apps (audit of 23 F-Droid
  apps with x86_64 libraries: KeePassDroid, MetroVault and Silence need 0-2
  more functions; Navit about 60 plus libz; messengers 150+).
- **Real apps' native code, first steps** (run 47729720749, both hosts):
  pthread_exit and thread-exit destructors, real FORTIFY checks (fixed
  `__vsnprintf_chk`'s argument order). KeePassDroid 225 (F-Droid) is in
  bring-up (`required: false` in app-probes.lock.json): it starts and draws
  its Hebrew file screen; Create goes through the system file picker (SAF),
  next to explore. Owner PC test bundle with a real-restart script:
  `docs/OWNER-PC-TEST.md` (artifact `androdos-owner-test-bundle`).
- **Real Windows restart on the owner's PC passed** (Windows 11 26H2,
  i7-1260P; bundle from run 47795303665;
  `docs/validation/owner-pc-real-restart-2026-12-07.json`): boot time
  changed, same AppContainer SID, the saved count shown after the restart
  and incremented; VM destroyed, no threads left. Script hang in PowerShell
  5.1 fixed; clocks and first-frame time now logged by every product run.
- **Broadcasts through the app thread** (7cccfde; run 47816691150, both
  hosts; `docs/validation/windows-broadcasts-and-owner-followups-2026-12-07.json`):
  run-time receivers get broadcasts through scheduleRegisteredReceiver, as
  from the activity manager; the fixture unregisters its alarm receiver.
  Found in the owner PC logs. Product runs now fail on `performReceive raw`,
  `IntentReceiverLeaked`, or a missing ANDRODOS_CLOCKS/ANDRODOS_FIRST_FRAME
  line (owner follow-ups verified in run 47816324908).
- **A5 M3 on the main branch** (adca24a; runs 48033812453 all nine probes and
  48033816608 compiler gate, both hosts green; checked from both hosts'
  reports): default runs `cpu reason=no-hardware-adapter` with software
  frames only; self-check-fail and device-lost product runs pass (clicks 1-3
  saved); GPU window pipeline verified; JIT on in product runs; Markor,
  KeePassDroid and MetroVault pass both their CPU and GPU (WARP) passes. The
  owner test bundle of run 48033812453 carries `owner-gpu-auto.ps1` for the
  Iris Xe run.
- **A5 milestone 3: automatic GPU selection, CPU fallback, real apps on the
  GPU path** (merged from agent branch -a5-auto at 2592323; code head
  2097305: run 48026068741 all nine probes and compiler gate 48032895460,
  both hosts green; checked by the reviewer from both hosts' reports: default
  runs cpu/no-hardware-adapter with software frames only, self-check-fail and
  device-lost product runs pass with the CPU run's exact window hashes, every
  real app's GPU pass software=0;
  `docs/validation/windows-gpu-auto-select-2026-12-08.json`,
  `art/framework/GPU-HOST.md` "Milestone 3"): every app process selects its
  renderer inside the AppContainer (`gpu_select.cpp`): with ANDRODOS_GPU
  unset, the first hardware D3D11 adapter (not software/remote, not on the
  deny list, FL 11_0+) is self-checked through ANGLE by its LUID and used only
  if the check passes; any failure draws on the CPU. One line:
  `ANDRODOS_GPU_SELECT=hardware|warp|cpu reason=... adapter=...`;
  ANDRODOS_GPU=0|1|warp stay. A lost device (reset status on robust contexts,
  D3D removed device) switches every window to software and GDI; the app
  continues. Tests: default runs must prove the fallback (cpu,
  no-hardware-adapter, software frames only) instead of printing no GPU
  line; fixture product runs repeated with a failing self-check and with a
  lost device (test-only ANDRODOS_GPU_TEST), all checks; Markor,
  KeePassDroid and MetroVault (Compose) pass a GPU (WARP) pass with all
  their checks and software=0 (fix: host document picker hardware
  accelerated). WARP vs CPU: 3.2-4.5x CPU time, 4-16x frame time, so auto
  never picks WARP. Owner script `scripts/owner/owner-gpu-auto.ps1` (in the
  owner bundle with ANGLE and Markor). Not yet: a hardware adapter (owner's
  Iris Xe report), a real driver reset, zero-copy, WebView/TextureView.
- **A5 M2 + A6 M-c + media together on the main branch** (c20a987; runs
  48003862799 all nine probes and 48003865953 compiler gate, both hosts
  green): HWUI GL pipeline frames (software=0) and the region pixel gate
  (outside regions 99.989 % identical, 0 over 8), JIT on in every fixture
  product run, no GPU line in default runs, ui_verified.
- **A6 M-c + media together on the main branch** (2a4b7fc; runs 47923793622
  all nine probes and 47923798953 compiler gate, both hosts green): boot
  image loaded and JIT on with app methods compiled in every fixture product
  run, ui_verified, AudioTrack gate, no receiver errors.
- **A6 M-c merged: ART's own JIT compiles app code on Windows x64** (agent
  branch -a6-jit, head 5eeb156; runs 47895503949 and 47913138359 all nine
  probes, 47918491002 all nine probes with full page heap, 47895528651
  compiler gate; all green on 2022 and 2025;
  `docs/validation/windows-a6-mc-jit-2026-12-07.json`, M-c section of
  `art/windows/A6-PERFORMANCE.md`). The app runtime DLL links the compiler
  (as libart links libart-compiler); the core runtime and dex2oat do not.
  Code cache: ART's dual view over a pagefile section (read-only data and
  read-execute code below 4 GiB, read-write elsewhere), W^X held and
  self-checked, icache flush + FlushProcessWriteBuffers per commit, the
  executable view registered so implicit NPE/SOE work in JIT code; no new
  AppContainer capability. JIT on only with the verified boot image;
  thresholds 5000/10000; MemMap budget 1408 MiB. Every product run now
  requires ART's code-cache report to show compilations, every JIT body to
  pass the TEB-slot code gate on the Windows host, the fixture's
  `JitProbe.mix` to run as JIT code with `jit=e92cdda0`, and app methods as
  JIT code in every Markor, KeePassDroid and MetroVault run. MetroVault CPU
  39-69 % lower; time to window about the same. Runtime source pin 244 ->
  245 (new `jit_platform.cpp`). Not yet: profile saver and profile-guided
  install-time dex2oat, unwind tables for compiled frames
  (`RtlInstallFunctionTableCallback`).
- **Media host milestone 1: AudioTrack to Windows audio** (branch
  -media; run 47890267940 at a101748, both hosts;
  `docs/validation/windows-audio-track-2026-12-07.json`,
  `art/framework/MEDIA-HOST.md`): the original `android.media.AudioTrack`
  Java and its original JNI (`android_media_AudioTrack.cpp` and helpers,
  `media-inputs.lock.json`, table through `MAKE_JNI_*`) over a host
  AudioTrack with libaudioclient's API and an in-process host audio server
  (48 kHz mixer; WASAPI shared mode, or a capture sink with the same clock
  where Windows has no endpoint). The fixture plays a tone (stream) and a
  static clip; the product run requires the exact bytes at the server and at
  the renderer (SHA-256, computed by the test too), marker/periodic
  callbacks on the main thread, position 0 after stop, focus loss/regain,
  volume 5/15, output 48000/480. Runners: capture sink;
  `ActivateAudioInterfaceAsync` from the AppContainer answers not found (not
  access denied). Not yet: audible proof on the owner's PC, libaudioclient
  itself (needs native libbinder + AIDL), MediaPlayer/MediaCodec/SoundPool,
  AudioRecord, AAudio/OpenSL ES.
- **A5 milestone 2: HWUI's own GL pipeline** (agent branch -a5-hwui; run
  47999920685 at 2294e8f, all nine probes, both hosts;
  `docs/validation/windows-gpu-hwui-pipeline-2026-12-08.json`,
  `art/framework/GPU-HOST.md`): with ANDRODOS_GPU the original
  ThreadedRenderer draws windows on HWUI's RenderThread through
  SkiaOpenGLPipeline over ANGLE (HWUI GPU build profile and patch, the
  original HardwareRenderer JNI through MAKE_JNI_*, EGL over ANGLE with
  pbuffer window surfaces whose frames go to the Surface's buffer queue).
  Window gate, GPU persistence and a region-based pixel gate against the CPU
  frame pass; default runs unchanged. Not yet: WebView/TextureView (D3D11
  shared textures), zero-copy presentation, real APKs under ANDRODOS_GPU.
- **A5 + A6 M-b together** (b4b5942; runs 47846186088 all nine probes and
  47846192174 compiler gate, both hosts): GPU pbuffer and window
  presentation verified, compiled boot image loaded in all 10 app runs per
  host, no receiver errors.
- **A5 milestone 1 merged: GPU presentation over ANGLE** (agent branch
  -a5-gpu; run 47841096888, both hosts;
  `docs/validation/windows-gpu-angle-2026-12-07.json`,
  `art/framework/GPU-HOST.md`): ANGLE (chromium/8127, pinned) built with
  Chromium's own toolchain, D3D11 only; Skia Ganesh GL as a separate
  archive. In the AppContainer: EGL on D3D11 WARP, a Skia GL scene compared
  with the CPU raster. With ANDRODOS_GPU=warp|1 a presenter thread owns EGL
  and every window surface; the window gate (click, Hebrew, keys, resize,
  hover/wheel, close) passes and readbacks equal the frame. Default runs
  stay on the CPU and must print no GPU line. Not yet: HWUI's own GPU
  pipeline (ThreadedRenderer, HardwareRenderer JNI through MAKE_JNI_*,
  ANativeWindow per layer), a hardware GPU run on the owner's PC, WebView
  and media (functors, shared D3D11 textures).
- **A6 M-b merged: compiled boot image** (agent branch -a6-boot; runs
  47828288845, 47836044781 full page heap, 47828293369 compiler gate, both
  hosts; `docs/validation/windows-a6-mb-boot-image-2026-12-07.json`,
  `art/windows/A6-PERFORMANCE.md`): dex2oat.exe and profman.exe build the
  9-jar boot image on each host from Android's pinned boot profiles; the
  engine stages it read-only, hashing every file against its manifest and
  every jar it was compiled against, else runs -Xint and says why. Product
  and app runs must report `ANDRODOS_BOOT_IMAGE loaded=1`. Fixture CPU
  about a quarter, apps' time to window 0.5-1.5 s shorter. Also: MemMap
  budget 1.25 GiB; ActivityThread.sMainThreadHandler set after attach.
  Next: JIT (M-c), app code compiled, shared image views.
- **Keystore without Conscrypt** (72c5e41; run 47826085981, both hosts):
  the keystore makes its SecureRandom on first use, so registering it no
  longer fails the app's startup when Conscrypt is missing. A run with
  resource_probe but no graphics chain then stops in ActivityThread's bind
  (Canvas natives), so the workflow now refuses resource_probe without the
  whole graphics chain, with a message naming the missing probe. Always
  dispatch all nine probes for app checks.
- **Compose apps draw** (merged 20aab8b; runs 47796946411 on its branch and
  47801311096 merged, both hosts): the original RecordingCanvas JNI over
  HWUI's SkiaRecordingCanvas; Compose records layers into RenderNodes and
  draws them through its own software path. The fixture requires
  rendernode.txt and an HWUI RenderNodeDrawable raster check. MetroVault
  (Compose, AndroidKeyStore) draws its first screen, takes a password and
  opens its vault home (still required: false). Watch: one 2025 capture
  caught a partial redraw during the screen transition.
- **Owner PC fixes** (runs 47795303665 and 47795323212 with full page heap,
  both hosts, `docs/validation/windows-clock-and-thread-exit-fixes-2026-12-07.json`):
  one monotonic clock for nanoTime, SystemClock.uptime and libutils
  systemTime (a laptop that had slept scheduled every frame hours ahead);
  no thread_local with a destructor (use-after-free at thread exit, the
  intermittent heap corruption). Diagnostics: ANDRODOS_STALL, crash
  backtraces, page_heap input.
- **A6 M1 + M-a merged** (dca5b4a; runs 47780253557 compiler gate and
  47780250350 all probes, both hosts;
  `docs/validation/windows-a6-m1-ma-compiled-2026-12-07.json`): a Windows
  dex2oat odex loads by copy (W^X, hash-verified, read-only staging) and
  runs compiled in the AppContainer: values equal to the interpreter,
  compiled NPE and StackOverflowError caught (implicit checks, committed
  ART stacks with a protected region, 16 KiB overflow gap), suspend checks
  under GC, a key-less odex refused. Apps still run on -Xint until M-b
  (boot image) and app odex compilation.
- **Services** (run 47780165071, both hosts): started/bound services through
  the original ActivityThread path; the fixture requires the full lifecycle.
  The network check now uses connectivitycheck.gstatic.com (example.com
  began refusing the hosted runners).
- **Original libz** (run 47763941940 on its branch; merged with the keystore
  and verified together in run 47772550843, both hosts;
  `docs/validation/windows-original-libz-2026-12-07.json`): AOSP
  external/zlib built with the pinned NDK and hash, 14,874 comparison lines
  identical to Google's libz.so; staged as /system/lib64/libz.so; the
  fixture requires its exact zlib line. NDK system libraries without an
  implementation (libandroid, libEGL, GLES, OpenSLES, mediandk, ...) now
  fail the load with a message naming them.
- **AndroidKeyStore** (run 47764672084 at 2bda74b, both hosts,
  `docs/validation/windows-keystore-2026-12-07.json`,
  art/framework/KEYSTORE-HOST.md): keystore2 host service, software keys,
  AES/HMAC/EC/RSA with KeyMint's checks, DPAPI-sealed storage; the fixture
  requires its keystore line in every run, keys found again after the
  restart simulation. Bank-grade gaps documented (no TEE/attestation, no
  auth-bound keys, DPAPI per Windows user).
- **KeePassDroid required** (run 47758031360, both hosts,
  `docs/validation/windows-keepassdroid-2026-12-07.json`): the second real
  app in the gate and the first with native code. Create through the
  picker, native key derivation, an entry, wrong password refused, reopen
  after the restart simulation; host-call checks per run, the KDBX file in
  shared storage, the libraries loaded with no stubs.
- **Documents, alarms, broadcasts; KeePassDroid's native code runs**
  (runs 47734697229, 47739414800, both hosts;
  `docs/validation/windows-documents-alarms-2026-12-07.json`,
  art/framework/ACTIVITY-HOST.md): SAF provider and picker with URI grants,
  alarm service, pending intents, broadcasts. KeePassDroid creates its
  database through the picker and derives the key in libfinal-key.so and
  libargon2.so (no stubs). run-app now ends the process like Android when
  the app leaves threads running (`threads_left`).
- **A6 M2 merged** (4c0b0f7; runs 47739821500 compiler gate and 47739820381
  existing gates, both hosts; `docs/validation/windows-a6-m2-compiler-2026-12-07.json`):
  dex2oat.exe from the same ART tree, layout checked equal to the runtime's,
  36 Thread sites on the TEB slot with a disassembly gate, OAT key refused
  by the runtime when absent. Next: M1 and loading compiled code (M-a).
- **A6 plan** (`art/windows/A6-PERFORMANCE.md`, research branch
  `ccr-c55602af-jrd5ji-research-a6`, probes archived in `tools/research/a6/`): Thread* in TEB TLS slot 63
  (`%gs:0x1678`, measured as cheap as a reserved register and 30x cheaper
  than today's expansion), then faults/stacks, the compiler for Windows,
  dex2oat AOT, a boot image, JIT. First step done: product runs no longer
  use CheckJNI (tests keep it for the fixture with ANDRODOS_CHECK_JNI=1).
  CheckJNI off measured (run 47722461441): CPU and memory unchanged within
  noise, as expected with the interpreter dominating. **M0 done** (run
  47723357956 at 851502b, both hosts, all gates,
  `docs/validation/windows-a6-m0-thread-slot-2026-12-07.json`): Thread* in
  TEB slot 63, one `%gs:0x1678` load per access, enforced by the build.
  Next: M1 (implicit stack-overflow and null checks, committed stacks).
- **Resource measurement** (4c85a26): run-app's proof carries the app
  process's peak memory, CPU time and run time from its job; the product
  run and real-app runs record them with the time to the window.
  First baseline (run 47717529343, both hosts,
  `docs/validation/windows-resources-baseline-2026-12-07.json`): window in
  3.4-4.4 s for the fixture and Markor; CPU about 2 s (fixture) and 3-8 s
  (Markor); peak committed memory about 1.0-1.1 GB per app process, which
  includes reservations ART commits up front; the peak working set (RAM
  really used, run 47719288155) is about 560-580 MB for the fixture and
  580-650 MB for Markor on both hosts; engine runtime 75.7 MB
  staged per app. Interpreter-only ART and CPU rendering: A6 and A5 are
  where these numbers drop.
- **Markor re-qualified, whole gate green** (run 47697993980 at a09a97a,
  `docs/validation/windows-markor-m2-requalified-2026-12-06.json`): framework
  tests, the product run with HTTPS and canonical paths, and Markor (note with
  Hebrew text saved, reopened in run 2 and after the restart simulation) pass
  on Windows 2022 and 2025. Fixed on the way: the window thread keeps one
  focused window, the window manager's top window (e4f2530); the host window
  manager keeps the display's touch mode and gives it to new windows
  (`ADD_FLAG_IN_TOUCH_MODE`, fbee7ff) — before, every new window started
  outside touch mode and got a default focus; the Markor scenario clicks
  into the editor before typing, as a user does (the earlier pass had the
  editor focused only by that non-touch default focus). The host input
  method records the app's IMM state when typed text finds no editor.
- *(Earlier history, 6 December, kept as recorded: the M2 entries above supersede the next two.)*
- **Markor runs on Windows** (run 47660520600 at 193b43b, the whole run
  green on 2022/2025, `docs/validation/windows-markor-first-run-2026-12-06.json`
  with the screenshot): the published F-Droid Markor 164 reaches its
  IntroActivity, which draws in Hebrew (RTL) in a Win32 window; closing it
  ends the task. Conscrypt is the platform provider: `libjavacrypto.so`
  (original BoringSSL and Conscrypt JNI, `conscrypt-windows-build.py`,
  `windows-conscrypt-jni.patch`) and `HostSecurity` (Android's provider
  order). Next for M2: drive Markor (intro, new note with Hebrew text, save,
  reopen after a restart) with checks from outside the engine.
- **M2 (Markor) in progress**: `scripts/app-windows-run.py`,
  `art/framework/app-probes.lock.json`, input `app_probe`. Added for real
  apps: `HostTask` (back stack, results, close), a package manager generated
  from the whole parsed package (providers installed at bindApplication),
  `HostPermissions` (all permission checks; AIDL defaults granted
  everything), `appops`, and `mount` (per-app storage at
  ANDROID_DATA/media/0). See ACTIVITY-HOST.md, "Real apps in the product run".
  Notes: JNI `GetFieldID`/
  `GetMethodID` initialize classes (look up Matrix lazily); the engine builds
  with NOUSER/NOGDI (only `framework_surface.cpp` lifts them). Next: keys and
  Hebrew IME text into an EditText (needs a fixture change and pin update),
  then A3 persistence.

Qualification at that time (5 December; the latest state is at the top of this file): original SystemFonts from the read-only `/system` mount and
original FileInputStream natives passed on Windows 2022/2025 in run
47562073049 at 32ec9a7 (`docs/validation/windows-system-fonts-2026-12-05.json`).
Security-review hardening of the mount (1a3c5e0) passed in run 47564966973.

## Qualified signed Java raster and image decoding — continue to real Activity/UI

Original font/text JNI now passed on Windows 2022 and 2025:
https://github.com/4pdara/androdos/actions/runs/47246112478
PR #19 includes 48 font JNI entries (327 combined). Native build a777fc7,
run 47243082415, is replayed with the independently source-matched signed
fixture from run 47245826772 at 1b6aa59. Both actual font builders, original
Typeface platform map installation, Latin/Hebrew glyph coverage, hinted/linear
metrics, RTL, malformed-font rejection, text PNG pixels and VM shutdown pass.
Read art/framework/FONTS-WINDOWS.md and the per-host hash record
in docs/validation/windows-java-fonts-2026-12-04.json. The fixture's own
Roboto/Noto Sans Hebrew data is pinned with OFL notices. System font XML and
/system mounts are still missing; do not treat this fixture profile as a full
system font set or Activity UI. Continue without stopping.

Two test corrections preserve original behavior: measureText returns ceil(raw
advances), and proportional scaling must request linear metrics explicitly
rather than assume size-independent hinting. Framework lock JSON is LF-pinned
on Windows; do not rewrite hashes to admit CRLF changes. The replay workflow
can use separate native and fixture runs, with separate unchanged-input checks.

Next work has a portable lexical model in art/windows/java/guest_system_path.hpp
and tests/guest_system_path_test.cpp (15 controls pass locally). These files
are not yet connected to native I/O and do not establish Windows mount/ACL
behavior. Integrate real /system metadata/open/canonical paths and original
native font-file reading, stage read-only system fonts/configuration and test
actual original SystemFonts initialization before moving to View/Activity.

The latest image-decoding extension passed on Windows 2022 and 2025:
https://github.com/4pdara/androdos/actions/runs/47239701403
PR #17 is merged as `b58b1ba`. Read `docs/JAVA-IMAGES-WINDOWS-VALIDATION.md`
and `docs/validation/windows-java-images-2026-12-04.json`. Runtime/fixture code
was built at `6d4621a`; qualification at `0f4236a` adds only a workflow replay
path and rejects changed native/Framework/fixture inputs. Both original Java
BitmapFactory and ImageDecoder verify all PNG pixels, MIME/bounds, sampling,
heap/direct buffers and malformed-input controls. All 279 JNI entries are
audited. Java/GC, Canvas, resources, engine CTest and AppContainer smoke gates
also pass in the replay. The original full build run 47238143236 had produced
the compiled artifact but was still unclosed; do not cite it as a completed
full gate. The source-matched replay is the actual Windows evidence.

The latest signed Java Bitmap/Canvas/Paint/PNG gate passed on both Windows
2022 and 2025 at `7bcf0b1` in PR #16, merged as `60b8483`:
https://github.com/4pdara/androdos/actions/runs/47236231440
Read `docs/JAVA-CANVAS-WINDOWS-VALIDATION.md` and
`docs/validation/windows-java-canvas-2026-12-04.json`. It verifies all 1024
pixels independently, direct-buffer copies and invalid/recycled object controls
inside AppContainer through 259 audited original JNI bridges. UI/lifecycle
remain false.

The preceding combined Windows resources gate passed on both hosts:
https://github.com/4pdara/androdos/actions/runs/47232016022
at source `810b76dd1aac0b1957ca0d555744c15e8fbb4190`, PR #15, merged as `457df67` on main. Continue on
`codex/framework-windows`. Read `docs/FRAMEWORK-RESOURCES-WINDOWS-VALIDATION.md`
and `docs/validation/windows-framework-resources-2026-12-04.json`.

Actual acceptance includes signed-APK Java/GC; original resource JNI, binary
XML launcher Manifest, generated app R ID and text; exact UTF conversion
lengths; original Resources English/Hebrew, RTL, formatting and theme; original
Skia CPU pixels/clip/transform/alpha/PNG; APK Java using original Matrix/RectF;
and Windows NIO/files/mappings/directory lists, zlib and CNG digest comparison.
AppContainer SID, host/peer denial, unlisted handle and ordinary-token rejection
checks passed. Lifecycle, displayed UI/input, ordinary APK and Google support
remain FALSE. Do not stop at this component; continue immediately.

Key fixes: preserve full native zlib pointers under LLP64; retain exact UTF-8
length when converting long resource package names on the hosted standard
library; declare complete release API metadata (36/36.0/REL); implement actual
handle-based File.list with Unicode/empty/denied controls; stage identical ICU
source data at the original Java module path with read-only ACLs. The signed
fixture uses Android's `values-iw` resource qualifier while Java requests he-IL.
The original Framework deliberately adjusts he to iw; do not weaken the test
or alter the Framework's language behavior to accommodate an invalid fixture.

Optional HWUI preparation now compiles 81 complete original CPU host units,
31 original Minikin units and nine host graphics/UI-types units, and links the
CPU Bitmap/Canvas closure into the contained resource provider. The optional
`hwui_probe` native acceptance passed on Windows 2022 and 2025 in run
47234846924 at 246f63e. The signed Java Canvas extension and 259-entry JNI
audit then passed on both Windows hosts in run 47236231440. Java raster is
qualified; Activity UI/window/input is not. Read `art/framework/HWUI-HOST.md`. Reviewed JNI bridges, Activity context /
attachment / lifecycle, actual window presentation and input are next.

Preserve source snapshots and old build evidence; do not rewrite hashes to
admit stale artifacts. Keep the same branch after merge to retain scoped build
caches. The full Windows acceptance must continue to run after changes. The
archived alpha remains preserved; no release has been published. Framework
binary-candidate complete source correspondence remains unestablished and
requires a qualified source rebuild before distribution.

## Archived bring-up observations before the complete pass

PR #14 is now merged as `15eddd81126556f78272e1062813cb134b3d4ee3`.
Continue resource JNI/UI work in draft PR #15 on `codex/framework-windows`.
Do not stop: Activity attachment, lifecycle, graphics and input still do not run.
Read `art/framework/NATIVE-RESOURCES.md` for source/build commands and current
runtime failures. Eight source-archive/pinned-JNI-file controls pass locally.
Run 47197128520 at `ee29fe3` is testing the genuine system-assets initialization
correction after Windows 47195232209 proved provider registration and APK/
Framework loading but failed at uninitialized system assets. Every later result
must be inspected. No resource string/UI success has been established yet.

The constructor/service component subsequently passed completely on both
Windows hosts in [47183260893](https://github.com/4pdara/androdos/actions/runs/47183260893)
at `6920bff`. Read `docs/FRAMEWORK-WINDOWS-VALIDATION.md` and its evidence JSON.
Activity lifecycle and UI are still false. Continue to real Activity attachment,
resources, graphics and input without stopping at this component.

The original dependency preparation compiles 63 units into a static archive.
It is now linked into the contained JNI provider; the complete resource
acceptance still fails as described at the top of this checkpoint. Reproduce
with `art/framework/NATIVE-RESOURCES.md`. Its tree-locked sources and patches
never change the original cached snapshots. A boot-library cache now preserves
provenance/hash validation; the old local `artifacts/windows-vm-java` report is
stale against the current builder and correctly fails `java_inputs` validation.
Do not rewrite its evidence to bypass that rejection. Fresh CI builds match.

Continue on `codex/framework-windows` after merged PR #13 (`2283906`). The Java
milestone below is complete; the broader product goal remains active. The user
requests broad APK compatibility, real Activity/UI/input, persistence across
restart, permissions, network and isolation on x64, then representative apps,
stability and a clean-machine installer. Google scenarios remain required;
no authorized Google integration route has been established. ARM-only Android
native libraries cannot currently execute on x64. Full Windows ARM64 follows
the x64 gates. Preserve the archived alpha and do not publish a release without
approval. Do not stop after a component build or a constructor-only result.

The first Framework qualification attempt is
[47170524535](https://github.com/4pdara/androdos/actions/runs/47170524535), source
`21b5d19`, dispatched with `framework_probe=true`. Its result must be inspected;
dispatch is not execution evidence. `art/framework/README.md` documents the
hash-pinned uninstrumented candidate, its unresolved source provenance and the
constructor component's strict limits. The Framework importer deliberately
excludes supplied native binaries, test runners and source-built boot class
duplicates. Distribution requires a qualified source rebuild.

The strict constant-pool audit initially rejected three upstream reflective
absence checks. The exact class hashes/literals are now reviewed in the lock;
hard runner dependencies remain rejected. A fresh local conversion passed with
54,875 input classes, 74,302 DEX classes, zero boot duplicates and the same
`framework.jar` SHA-256 `5c8050c7ce6d1916542ee36a0dc4d445186c491612036aaf5c00cad757082f91`.
This is input/build evidence only. Seven importer controls and twelve APK ABI
inspection controls passed locally.

Draft PR #14 adds native Framework properties, Windows clock domains, owned
MessageQueue events, real JNI checks and preparation of the original main
Looper before Activity construction. Java stdout/stderr have distinct inherited
handles to the bounded diagnostic drain; the binary report uses a separate pipe.
The signed-Java test now requires both PrintStream markers. These changes still
require Windows qualification. No Activity lifecycle/UI success is claimed.

Current full attempt:
[47179829109](https://github.com/4pdara/androdos/actions/runs/47179829109), source
`2bb193b`. Inspect its result and continue through the first actual runtime
barrier. Run `47177241714` at `bec3623` failed linking precise clock imports;
`da87404` resolves those documented APIs from the already loaded KernelBase
module. A local PE link then passed with ASLR/NX retained. A successful core
build is now cached before later experiments, including on later failure.
The obsolete `40090d0` run was cancelled during very slow regional-mirror
downloads; CI now uses Ubuntu HTTPS endpoints. Do not confuse any of these
builds or skipped Windows jobs with execution proof.

`scripts/apk-abi-audit.py` only inspects CPU requirements; it never proves an
APK was installed or executed. Its reports explicitly retain execution and
signature-authentication flags as false. Complete x64 library-name coverage
does not establish dependency, JNI or application compatibility.

## Qualified Windows Java continuation — 3 December 2026

The requested gate **passed completely** in
[47115983654](https://github.com/4pdara/androdos/actions/runs/47115983654)
for source `5bab1d0cd6948b02674540521cb9d34cf54beaf0`: original ART created and
destroyed its VM inside the independent engine's AppContainer on Windows Server
2022 and 2025 x64, executed methods from the officially signed APK, and passed
Java arrays/exception, JNI allocation regressions, 32 MiB allocation/GC, standard
stderr, and file/handle isolation checks. All 17 standalone DEX cases, 59 existing
engine/AppContainer cases and native platform/allocator controls also passed.
See `docs/ART-JAVA-WINDOWS-VALIDATION.md` and its machine-readable evidence record.

This implementation is PR #13, `codex/art-windows-java`; continue from `main`
after its merge. PR #12 was merged in
`9c2e8f244a688550a32080fc316f52cedc5500f4`. The Windows profile builds 244 core
units, 593 Java/ICU/support units and seven original boot jars. It uses the
original switch interpreter and non-generational semispace collector, without
an external Android/Java VM.

The actual Windows runs exposed and resolved managed dlmalloc arena escape,
D8 String layout selection, Unicode ICU data lookup, missing hosted libcore
services, container-denied volume/mount queries, and winpthreads invoking an
ART destructor with a cleared null key. Nonnull missing-detach checks remain;
the null-key path requires native PE TLS to be cleared. A real pthread-key
probe reproduces the Windows null callback and checks the retained-value case.
Do not weaken these invariants or mutate the verified source caches.

The next product boundary is ordinary Activity/framework execution, drawing,
input and persistent data through the independent engine. General Android
identity, arbitrary file/stream/network APIs, Bignum/Expat bindings, framework UI,
Google services and Windows ARM64 ART Java are still absent/unqualified. Runtime
thread-name/CPU telemetry and full app-thread/stability coverage also remain.
The current `art-java-test` command is a trusted-fixture test, not a general
APK launcher/signature verifier. The legacy external-engine alpha stays retired.

Manual `art-dex-windows.yml` without inputs performs full qualification. For
engine/harness-only changes, `replay_build=<run ID>` reuses a hashed native bundle
and rejects changed native/boot inputs. Native changes require a fresh full run.
Compiler caching checks compiler contents. Windows runtime reports, rather than
build/loading/DEX-only reports or Linux results, are the Java capability evidence.

## Archived continuation on 2 December 2026

PR #6 was merged in `94b11c88c93353f05909c5683b99a11583e75cb6`, PR #8 in
`66c7afc9a7ae3f6bb5a8e0b0d3735455029c5046` and PR #9 in
`730a312aa6be48e2b977605190432cf028230c70`. PR #10 is merged in
`fcdc8f3ad107e905e0bb7a89bd1f51e845313199`. Continue from current `main`.

The Windows builder now compiles eleven original runtime units, six native
Windows units and the foundation memory-barrier replacement. In addition to
monitor/mutex, interpreter, JNI, heap and fault handling, the original
`thread.cc` and `thread_list.cc` compile, including native TLS attach/detach
bindings. The original assembly-layout generator emits 176 constants and the
three frozen security backports remain applied.

The new Windows services implement relative and absolute realtime parking,
suspension waits, own-process thread enumeration, native priority/CPU queries
and the existing five-level Windows policy for Java priorities 1 through 10.
Priority APIs validate IDs before narrowing to DWORD. Scheduler diagnostics use
native values instead of Linux /proc data. Absolute waits recheck the realtime
clock across short relative waits. The tests do not change the system clock.

Windows owns the exception-stack guarantee. ART setup requests at least 32 KiB
through SetThreadStackGuarantee, with no separate Unix signal-stack allocation.
The guarantee remains across ART detach/reattach and is released when the OS
thread exits. The stack range advertised to ART excludes this guarantee and the
terminal OS guard page, before ART adds its own overflow-throw reserve. GS stays
the OS TEB. Native stack growth/guard preservation and the adjusted stack view
were tested. Native/managed stack-overflow recovery has not been exercised.
Implicit ART stack protection remains explicitly unsupported and fails closed.

Final Windows qualification passed on both Server 2022 and 2025 for source SHA
`fefb43e8e702061055951d43dcd8715047e6e43c`. New deadline, priority, enumeration,
exception-reserve and stack-view checks passed, along with native CPU/stack/wake
checks and 74 recovered hardware access violations across 64 registration
cycles. The fault checks cover native TLS isolation, eight concurrent callbacks,
nested chaining, PC/SP extraction and shutdown draining. Each host also passed
17 standalone DEX cases, the engine CTest suite and 59 engine/AppContainer cases.
[Qualification evidence](https://github.com/4pdara/androdos/actions/runs/46983004161).

The thread/fault probes run as ordinary Windows processes. They do not create
ART Thread objects, execute the complete attach/detach path or create the VM.
Engine acceptance runs separately inside AppContainer. All probe reports retain
`art_vm_created=false` and `java_executed=false`. Full Windows Java/Kotlin, JNI,
managed exceptions, thread/GC execution and Activity/framework support remain
unproved.

The native TLS image uses the Clang link driver with an explicit LLD path.
GNU ld 2.41 incorrectly rebases Clang's section-relative TLS instruction offsets
under ASLR; the MinGW GCC 13 driver in CI ignored the LLD selection. The builder
rejects HIGHLOW relocations and retains high-entropy ASLR and NX. The containing
fault/TLS image and one native TLS slot retain process lifetime. Do not disable
ASLR or introduce emulated TLS allocation inside the exception callback.

ELF metadata comes from a private copy of the installed /usr/include/elf.h,
which must include only stdint.h. Its hash is recorded. Integer definitions
come from the Windows sysroot; the host Unix include directory is never added.
See `art/windows/vm/README.md` for the selected build. The full diagnostic audit
compiled 175 of 237 original reference-profile files and failed on 62 at its
recorded baseline. That profile contains Linux-only platform files and is not
a Windows link manifest. Read `docs/ART-WINDOWS-RUNTIME-PORT.md` for exact scope
and failures. Remaining work includes class-linker portability, native memory
operations/allocators, library loading/JNI, unwinding/runtime diagnostics,
original dependency closure and ART assembly/TLS/calling conventions. Successful
compilation and platform probes do not satisfy the Windows VM/Java release gate.

The latest product decision retires the external-engine alpha from active
development. Its Windows and publication workflows are manual historical
tooling. The default README describes the independent engine; the old download
and CLI instructions are archived in `docs/LEGACY-ALPHA.md`. Do not spend time
repairing or automatically publishing the obsolete external engine.

## Archived checkpoint from the earlier session

Checkpoint: 2 December 2026. The user asked to save all work and stop here,
then continue in a separate Codex session. Do not continue development in the
old session. This document is committed alongside the saved development code.

## Repository and scope

- Repository: https://github.com/4pdara/androdos
- Continue branch: `codex/art-dex-windows` (not just `main`).
- Open, unmerged implementation PR: https://github.com/4pdara/androdos/pull/6
- Last implementation commit before this documentation checkpoint:
  `4de3b9a9d6f328991a36ba950a5aad18c0e02fbb`.
- Main baseline: `9eae69a91be674594bda82f866bbc6950a9fc9eb` (merged PR #5).
- PR #7 was a two-line test-diagnostic fix merged into the development branch,
  not into main; its changes are already included in PR #6.

The user wants an independent Android-on-Windows engine, without depending on
any external Android engine (emulator, VM or third-party runtime). The existing approach
uses our own ELF loader, native resource bridges and Windows AppContainer,
with original pinned AOSP ART components. First distribution target is Windows
x64 on Intel/AMD. Windows ARM64 is explicitly deferred until x64 works; existing
ARM regression support does not establish product readiness. Google services
are required but not implemented. ARM-only Android native libraries still need
an explicit compatibility/translation solution on an x64 host.

The user requested distribution readiness within a week, targeting 9 December
2026. This is a goal, not a verified delivery promise. Read
`docs/RELEASE-X64.md` for release gates. The user authorized continued work and
merging verified changes, and dislikes repeated permission requests. Keep
communication in clear Hebrew. The latest product decision retires the old
external-engine alpha from automatic qualification and publication. Its archived
source and manual tooling are outside the independent engine's release gates.

## What was already working before PR #6

Main contains a real isolated ELF64 loader, relocations including RELR, TLS,
bounded memory/thread resources, selected original bionic sources, original ART
Palette calls, low-address memory, and original ART MemMap with native Windows
anonymous/private-file storage. PR #5 verified original MemMap inside the
engine's actual AppContainer on Windows 2022/2025 x64, including memory protection,
cleanup and containment controls. This is a prerequisite, not a complete VM.

Two trusted native-only NativeActivity APK fixtures work in the independent
engine. Full original ART VM/Java/JNI/thread/GC execution was demonstrated on
Linux x64 only. Ordinary Java/Kotlin Android apps do not yet run on Windows.

## PR #6: implemented, cross-built, Windows qualification pending

The new native DEX provider compiles original AOSP `libdexfile`, `libziparchive`,
`libartbase`, `libbase`, `liblog`, fmt and tinyxml2, using the working Windows
MemMap backend. ART commit is pinned to
`ed6c006bd06ae060bd9698fd2cb25c4865512ec3`.

The builder verifies all 3,741 snapshot files before copying/patching sources.
It compiles 81 selected production/generated translation units plus the
provider/probe. The report records exact before/after patch hashes. Changes
include the existing MemMap adaptations, an explicit PointerSize conversion,
missing `<limits>`, const libbase comparison operators, and original UTF-8
Windows file opening with `O_BINARY`. Do not mutate the verified source cache.

`AndroDos.ArtDex.dll` exports three fixed C diagnostics. The engine snapshots
its trusted adjacent DLL, stages it read-only and loads it only in the child.
The Android ELF bridge accepts a finite test operation with embedded,
hash-verified D8/APK fixtures; it accepts no guest pointer/path/handle. This is
a diagnostic interface, not a generic application launcher. It verifies DEX,
decodes APK/JAR, enumerates classes/methods and INSPECTS instructions. The value
42 in the diagnostic does not mean Java executed. `java_executed` and
`art_vm_created` remain false. Fixture APK signatures are verified by official
`apksigner` during fixture generation; libdexfile does not authenticate APK
signatures at runtime.

Important files:

- `docs/ART-DEX-WINDOWS.md`: design, exact adaptations, acceptance and limitations.
- `art/windows/dex/probe.cpp`, `source-profile.json`: original-library acceptance.
- `scripts/art-dex-windows-build.py`, `art-dex-windows-tests.py`.
- `scripts/art-dex-fixtures.py`: genuine Java/D8 APK with official Android tools.
- `engine/include/dex_abi.h`, `art_dex.hpp`; `engine/src/art_dex.cpp`.
- Engine integration in `runtime`, `image`, `sandbox`, x64 ABI assembly,
  `engine/fixtures/art_dex_guest.c`, and `scripts/engine-smoke.py --art-dex`.
- `.github/workflows/art-dex-windows.yml`: Linux cross-build + two actual Windows hosts.
- `.github/workflows/native-engine.yml`: manual dispatch also calls the new
  reusable Windows DEX qualification workflow.

Planned acceptance includes real raw DEX file mapping, signed APK,
compressed/stored multidex, Hebrew/space paths, malformed headers/checksums/ZIP,
a different structurally valid program, and 64 repeated APK loads with zero
live mappings. AppContainer host/peer denial, token identity, environment/handle
isolation and cleanup remain required. Original logging uses its public logger
hook to avoid corrupting the binary child report. `AdrDexStats` is 112 bytes;
the internal `ChildReport` is now 960 bytes. Guest probe ABI remains version 7.

## What was actually verified in the saved session

- Final Clang 19 + rootless MinGW GCC 14 cross-build passed on Linux.
- Native Windows x64 DLL/executable linked, with high-entropy ASLR/NX.
- DLL imports are only `KERNEL32.dll`, `bcrypt.dll`, `msvcrt.dll`.
- Final DLL: 1,755,136 bytes; SHA-256
  `894346e8d3aac410afdba091eb140a3e1542edf73c5a1953dc6bfe2dc9e7b1eb`.
- Final probe EXE: 1,776,640 bytes; SHA-256
  `5f27cc3f46e9a6c2a4c53d1b4428bbc1a27741faac317a499b45e26f11a6e85e`.
- All three portable engine suites passed with ASan/UBSan: `elf-format`,
  `tls-storage`, `elf-relr`. Set `ASAN_OPTIONS=detect_leaks=0` on this host because
  LeakSanitizer cannot run under its ptrace environment. Leak checks were not
  proved by that portable run.
- Python syntax, workflow YAML and `git diff --check` passed.
- Official Android tools generated and verified an APK v2 signed Java fixture.

**No actual Windows execution of PR #6 has been proved.** GitHub showed zero
checks/runs for this branch despite branch updates, reopening PR #6, and a merge
into the feature branch; API and live Checks/Actions pages agreed. The cause
was not established. Do not invent a quota, permission or billing explanation.
Do not merge PR #6 into main or call it Windows-qualified before real tests pass.

The connected GitHub tools could edit code and read/retry existing CI, but
exposed no first-run workflow dispatch. The browser fallback was logged out;
the user's selected passkey attempt reported partial support and
`Authentication failed`. Manual sign-in takeover was offered, then the user
asked to stop and move to Codex. No login or browser action is required merely
to resume coding in the new environment; use its available GitHub/CLI/Windows
capabilities. No credentials or browser session are included in this handoff.

## Resume in Codex

1. Fetch and check out `codex/art-dex-windows`; read this file, the release
   gates and the DEX Windows design. Preserve unrelated user changes.
2. Obtain actual Windows qualification for this exact code. A prepared manual
   entry point is GitHub Actions → **Independent native engine** → **Run
   workflow** → branch `codex/art-dex-windows`. With authenticated CLI, an
   equivalent dispatch is `gh workflow run native-engine.yml --repo
   4pdara/androdos --ref codex/art-dex-windows`. Read results; do not assume that
   submitting a run means it passed. Fix failures and verify engine/ARM
   regressions as appropriate before merging PR #6.
3. Continue full original Windows ART VM/Java/JNI integration after that gate;
   parsing/inspection and additional diagnostics do not satisfy the Java gate.

An initial Windows syntax preflight of original runtime thread/mutex/runtime/
JNI/heap/interpreter/fault files failed. Real initial blockers include missing
`uint`, `posix_memalign`, `siginfo_t`, and an ABI mismatch: MinGW x64 `pid_t`
is 64 bits, but `mirror::Class::clinit_thread_id_` requires 32 bits and its
original static assertion rejects the build. Preserve the managed layout;
do not suppress assertions or pretend Windows LLP64 is LP64. Native thread,
stack/TLS, fault handling, GC and JNI/native-library closure still need work.
This initial preflight is not a complete runtime dependency audit.

Framework Activity/Binder/services, WebView/media/network workflows, Google
support, general app matrix, clean-machine installer, signing, updates and
distribution remain open. Two old external-alpha smoke failures involved its
obsolete upstream download URL; they are separate from the independent engine.

## Reproduce the DEX cross-build

Linux dependencies used by CI: Clang 18, lld 18, MinGW x64 POSIX C++, Windows
zlib development files, GoogleTest production header, Android SDK/build tools,
and Java. The builder also supports Clang 19/custom rootless toolchains via
`--cxx`, `--sysroot`, `--gtest-header`.

```sh
python3 scripts/art-memmap-fetch.py --output artifacts/windows-art-snapshot
python3 scripts/art-generate-flags.py --snapshot artifacts/windows-art-snapshot --mode production
python3 scripts/art-dex-fixtures.py --output artifacts/windows-dex-fixtures
python3 scripts/art-dex-windows-build.py --snapshot artifacts/windows-art-snapshot --fixtures artifacts/windows-dex-fixtures --output artifacts/windows-dex
```

On actual Windows:

```sh
python scripts/art-dex-windows-tests.py --probe artifacts/windows-dex/androdos-art-dex-probe.exe --fixtures artifacts/windows-dex-fixtures --output artifacts/windows-dex-results
```

Use fresh output directories where scripts require `exist_ok=False`. The
workflow also builds/stages the engine and real Android ELF fixtures, runs
CTest and `engine-smoke.py --art-dex`; standalone DEX tests alone do not prove
AppContainer integration. Generated archives, SDK/toolchains and binaries are
gitignored/reproducible, not committed or published as a release. If the old
workspace remains available, its checkout is
`/workspace/scratch/4d4b58d58755/androdos`; final local build evidence was in
`artifacts/windows-dex-final/report.json`. Do not assume those local artifacts
exist in a new Codex environment.

## Active Windows Java bring-up checkpoint (3 December 2026)

Continue on `codex/art-windows-java`, draft PR #13. The requested stopping point
is actual Java from the signed APK inside the engine's AppContainer on Windows
x64, not compilation, DLL loading or Linux execution. Do not stop after a component.

PR #12 merged as `9c2e8f244a688550a32080fc316f52cedc5500f4`. Full original ART DLL
loading and late-load PE TLS passed Windows 2022/2025 in run 47084499906.
The Java bootstrap adds 592 original/native helper/ICU units and seven genuine
source-built Android boot DEX jars. This is a limited hosted libcore profile;
networking, arbitrary file descriptors, Bignum/Expat, Android UID policy,
framework UI and Google services remain unavailable.

Full run 47089401212 built the native bundle at `93acd6e43008dcc5d66b0796b40c8fc5afe6194f`.
Its first Windows tests stopped at a source LF/CRLF hash mismatch. The checkout
rules were fixed without weakening source hashes. Replay 47092411339 then
passed the negative controls but crashed in original JNI_CreateJavaVM; Java
has **not** run. Replay 47093451231 adds terminal module/RVA/register diagnostics.
The crash is at RVA 0xdf9b5 in the original Heap::AllocObjectWithAllocator during
ClassLinker::InitWithoutImage. A non-moving object was allocated above 4GB,
then its card-table write faulted. Original dlmalloc's WIN32 defaults overwrite
ART's HAVE_MMAP=0 / HAVE_MORECORE=1 with 1 / 0, bypassing the ART MoreCore arena.
The correction preserves explicitly supplied allocator settings and adds
ownership/low-4GB checks and real-growth probes with an original-configuration
negative control. Run 47097294770 passed this test on Windows 2022/2025:
65 owned allocations, 10 MoreCore growths, one shrink, and oversize rejection.
The original configuration correctly failed with no ART MoreCore calls.

The VM then progressed to a String bootstrap-class size mismatch (816 vs 800
bytes). Windows was missing USE_D8_DESUGAR, which the Linux reference sets.
Commit 8cf7583 adds the flag, retaining all class-layout checks. A compiled
Windows layout contract independently emits 816 for legacy and 800 for D8.
Full run 47100391907 is testing this correction. Java still has not been
verified on Windows. Continue through the next actual startup barrier.

Use full builds for native changes:
`gh workflow run art-dex-windows.yml --ref codex/art-windows-java`.
For engine/harness-only changes, replay the verified bundle with
`gh workflow run art-dex-windows.yml --ref codex/art-windows-java -f replay_build=<full-build-run-with-identical-native-inputs>`.
Replay rejects changes to native/boot inputs against the original build commit;
never bypass that check after a native fix. Complete core objects now have a
source/toolchain-keyed cache for later full runs. The replay checks Java before
longer existing native regressions, which still run if Java passes.

Useful local products are under `artifacts/`: `windows-java-ci-93acd6e-build`
contains the actual failing Windows PE libraries, `windows-vm-repro-ss` is the
244-unit original Windows core build, `windows-vm-hashed-runtime` records all
link object hashes, `windows-vm-java` contains the seven boot jars, and
`windows-java-repro` records a 592-unit cross-build/link. The latter is build
evidence, not Java execution. `windows-vm-allocator-fix` is a fresh in-progress
build of the allocator correction. Activate tools with
`source /workspace/.androdos-tools/activate.sh`.


## Next source bring-up research after Java Canvas

Research-only, outside production inputs: artifacts/framework-font-jni-preflight-v1
compiles and links original Typeface, FontUtils, fonts/Font and fonts/FontFamily
with typed bridges. Required corrections: getSupportedAxes returns jintArray
rather than jobject; provide the missing cstring declaration. No font execution
is qualified. SystemFonts uses real hard-coded /system/etc/fonts.xml and
/system/fonts paths; the engine still needs a consistent guest filesystem mount
and pinned font data before normal Typeface/TextView initialization.

The subsequent image-decoding extension now links original BitmapFactory,
ImageDecoder, NinePatch, NinePatchPeeker and ByteBufferStreamAdaptor. Its
279-entry combined ABI audit and four corrupt-table controls pass locally;
artifacts/framework-images-resource-jni-v1/report.json records the linked
provider. Signed ImageProbe tests bounds/MIME/sampling, every PNG pixel, heap
and direct buffers and malformed inputs. Actual Windows qualification passed on both hosts in run 47239701403;
read art/framework/IMAGE-DECODING.md. Do not claim file-descriptor,
hardware/animated decoding or nine-patch rendering from these PNG tests. Research scripts remain under
/tmp/androdos-font-jni-*.py and /tmp/androdos-bitmap-factory-preflight.py.
