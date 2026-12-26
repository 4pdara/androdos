# Stability thresholds (M5)

Fixed on 22 December 2026, before the first measurement. A change of a
threshold is an owner decision with its reason written here; a miss is fixed
in the product, not here.

Measured on the **installed** engine (the Setup a user gets), on windows-2022
and windows-2025, by `scripts/stability-windows-tests.py`
(installer-windows.yml, job "Stability"). Apps, pinned as in the app matrix:
Text Editor, Markor and Fossify Clock.

| What | Threshold |
|---|---|
| Crashes | 20 consecutive opens, uses and closes of each app: every one ends cleanly (exit 0, the engine's proof passed, no fault in the log) |
| Crash while working | none in two hours of continuous work in one app |
| Hangs | the window always answers Windows within 5 seconds (Windows' own "Not Responding" limit), and every typed text is seen on the screen within 5 seconds |
| Response | from typing to seeing it: at most 100 ms in the median, 250 ms for 95 of 100 |
| Memory over time | after 15 minutes of warm-up, the trend over two hours adds at most 10% of the app's private memory (or 32 MB if that is more) |
| Handles over time | after the warm-up, the trend over two hours adds at most 10% (or 50 handles) |
| Saved data | text saved before closing is there after reopening, after a restart and after an upgrade: required already by the engine gate (Markor's restart runs), the owner's reboot test and the installer's upgrade test |

Length of the measurement (owner's decision, 22 December 2026): 40 minutes on
the release's own engine for a beta; the full two hours stay required before
wide distribution. Reason: the 40-minute trial below showed no growth, hang or
crash, and what a beta lacks is a measurement of its own engine, not a longer
one. The thresholds themselves are unchanged; what appears only after more
than 40 minutes of continuous work is not covered by a beta's measurement.

Not measured here: a hardware GPU (hosted runners have none), sleep and
resume, several apps at once, two monitors.

## Results

**The 1.0.0 candidate's own Setup, two hours**, 26 December 2026, run 51945708066 on the
branch: the file a user gets, `AndroDos-Setup-1.0.0-x64.exe` (`726f778d…`, build
51942683009), installed whole, with its engine 0.2.0.19 (`12cc2cf2…`), **120 minutes**.
All thresholds met on both hosts. Not published: a release from main is built again
there, and that file needs its own two hours.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 6,547, none | 6,542, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 46.4 / 73.5 ms | 48.5 / 70.4 ms | 100 / 250 ms |
| Memory trend over two hours | +4.6 MB of 243 MB | +4.5 MB of 244 MB | +32 MB |
| Handles trend over two hours | +1 of 470 | 0 of 483 | +50 |

**The first 1.0.0 candidate's Setup, two hours**, 26 December 2026, run 51918232894 on the
branch: the file a user gets, `AndroDos-Setup-1.0.0-x64.exe` (`537251b6…`, build
51916164283), installed whole, with its engine 0.2.0.19 (`12cc2cf2…`), **120 minutes**.
All thresholds met on both hosts. Replaced by the candidate above after the pass with a
screen reader.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 6,543, none | 6,524, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 46.7 / 75.3 ms | 53.1 / 75.4 ms | 100 / 250 ms |
| Memory trend over two hours | +4.5 MB of 243 MB | +4.3 MB of 243 MB | +32 MB |
| Handles trend over two hours | 0 of 469 | 0 of 483 | +50 |

**Beta 20's engine as it ships, two hours**, 26 December 2026, run 51899694045 on main: the
installed engine 0.2.0.19 (Setup `12cc2cf2…`, gate 51886114774), **120 minutes**. All
thresholds met on both hosts. The response is slower than in beta 19's 40 minutes, and
well inside the thresholds.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 6,494, none | 6,540, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 55.0 / 86.4 ms | 51.2 / 71.1 ms | 100 / 250 ms |
| Memory trend over two hours | +3.3 MB of 244 MB | +4.5 MB of 244 MB | +32 MB |
| Handles trend over two hours | 0 of 470 | 0 of 483 | +50 |

**Beta 19's engine as it ships**, 26 December 2026, run 51870084840 on main: the
installed engine 0.2.0.18 (Setup `8775e2dd…`, gate 51855856695), 40 minutes. All
thresholds met on both hosts. The two-hour measurement is for the final version.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 2,199, none | 2,188, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 46.4 / 65.8 ms | 47.7 / 68.5 ms | 100 / 250 ms |
| Memory trend over two hours | +6.9 MB of 230 MB | +3.6 MB of 231 MB | +32 MB |
| Handles trend over two hours | 0 of 469 | +4 of 483 | +50 |

**Beta 18's engine as it ships**, 25 December 2026, run 51832713047 on main: the
installed engine 0.2.0.17 (Setup `fe8bb0f6…`, gate 51819172338), 40 minutes. All
thresholds met on both hosts. The two-hour measurement is for the final version.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 2,186, none | 2,183, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 45.9 / 73.0 ms | 47.5 / 70.8 ms | 100 / 250 ms |
| Memory trend over two hours | +4.0 MB of 231 MB | +2.6 MB of 231 MB | +32 MB |
| Handles trend over two hours | 0 of 469 | 0 of 483 | +50 |

**Beta 17's engine as it ships**, 25 December 2026, run 51803606590 on main: the
installed engine 0.2.0.16 (Setup `630f89ab…`, gate 51788126473), 40 minutes. All
thresholds met on both hosts. The two-hour measurement is for the final version.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 2,199, none | 2,161, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 43.3 / 64.3 ms | 56.3 / 83.6 ms | 100 / 250 ms |
| Memory trend over two hours | +5.1 MB of 230 MB | +4.6 MB of 231 MB | +32 MB |
| Handles trend over two hours | 0 of 469 | 0 of 483 | +50 |

**Beta 16's engine as it ships**, 25 December 2026, run 51712561341 on main: the
installed engine 0.2.0.15 (Setup `7a659e58…`, gate 51698852495), 40 minutes. All
thresholds met on both hosts. The two-hour measurement is for the final version.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 2,194, none | 2,212, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 45.1 / 63.7 ms | 38.3 / 54.2 ms | 100 / 250 ms |
| Memory trend over two hours | +8.6 MB of 230 MB | +10.7 MB of 230 MB | +32 MB |
| Handles trend over two hours | +6 of 469 | 0 of 484 | +50 |

**Beta 15's engine as it ships**, 24 December 2026, run 51643540339 on main: the
installed engine 0.2.0.14 (Setup `be6cfa68…`, gate 51625691797), 40 minutes. All
thresholds met on both hosts. The memory of the app is a fifth of beta 14's: it no
longer keeps memory aside. The two-hour measurement is for the final version.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 2,210, none | 2,199, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 40.6 / 58.4 ms | 40.1 / 60.5 ms | 100 / 250 ms |
| Memory trend over two hours | +7.1 MB of 229 MB | +15.2 MB of 230 MB | +32 MB |
| Handles trend over two hours | 0 of 470 | +5 of 484 | +50 |

**Beta 14's engine as it ships**, 24 December 2026, run 51525946984 on main: the
installed engine 0.2.0.13 (Setup `e920319e…`, gate 51511075723), 40 minutes. All
thresholds met on both hosts. The two-hour measurement is for the final version.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 2,184, none | 2,208, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 45.2 / 76.3 ms | 33.9 / 58.6 ms | 100 / 250 ms |
| Memory trend over two hours | +6.1 MB of 1,129 MB | +2.3 MB of 1,130 MB | +112 MB |
| Handles trend over two hours | 0 of 392 | 0 of 407 | +50 |

**Beta 12's engine as it ships**, 24 December 2026, run 51460534238 on main: the
installed engine 0.2.0.11 (Setup `7e601efd…`, gate 51431738767), 40 minutes. All
thresholds met on both hosts. The two-hour measurement is for the final version.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 2,199, none | 2,215, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 40.7 / 63.4 ms | 38.4 / 54.7 ms | 100 / 250 ms |
| Memory trend over two hours | +3.0 MB of 1,121 MB | +1.7 MB of 1,122 MB | +112 MB |
| Handles trend over two hours | 0 of 392 | +8 of 408 | +50 |

**Beta 11's engine as it ships**, 23 December 2026, run 51408159397 on main: the
installed engine 0.2.0.10 (Setup `2099cb6b…`, gate 51386475921), 40 minutes. All
thresholds met on both hosts. The two-hour measurement is for the final version.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 2,202, none | 2,216, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 39.3 / 63.1 ms | 38.0 / 54.1 ms | 100 / 250 ms |
| Memory trend over two hours | +4.8 MB of 1,120 MB | +2.5 MB of 1,121 MB | +112 MB |
| Handles trend over two hours | 0 of 384 | 0 of 399 | +50 |

**Beta 9's engine as it ships, two hours**, 23 December 2026, run 51268839568 on
main: the installed engine 0.2.0.9 (Setup `89105505…`, gate 51251449856). All
thresholds met on both hosts: the full measurement that wide distribution
needs. It counts for the final version only if that version carries this very
Setup.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 6,559, none | 6,632, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 47.2 / 71.2 ms | 38.3 / 54.1 ms | 100 / 250 ms |
| Memory trend over two hours | +2.4 MB of 1,121 MB | +1.3 MB of 1,121 MB | +112 MB |
| Handles trend over two hours | 0 of 376 | +1 of 391 | +50 |

**Beta 8's engine as it ships**, 23 December 2026, run 51252365488 on main: the
installed engine 0.2.0.8 (Setup `59203bc7…`, gate 51234057699), 40 minutes. All
thresholds met on both hosts. The two-hour measurement is for the final version.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 2,201, none | 2,210, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 40.3 / 62.1 ms | 39.4 / 55.5 ms | 100 / 250 ms |
| Memory trend over two hours | +1.8 MB of 1,120 MB | +3.5 MB of 1,120 MB | +112 MB |
| Handles trend over two hours | 0 of 375 | 0 of 391 | +50 |

**Beta 7's engine as it ships**, 22 December 2026, run 51167882851 on main: the
installed engine 0.2.0.7 (Setup `ac9035da…`, gate 51144452926), 40 minutes. All
thresholds met on both hosts. This is the very Setup that beta 7 carries. The
two-hour measurement has not been run.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 2,185, none | 2,212, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 45.2 / 76.2 ms | 37.9 / 55.3 ms | 100 / 250 ms |
| Memory trend over two hours | +3.0 MB of 1,119 MB | +2.9 MB of 1,119 MB | +112 MB |
| Handles trend over two hours | 0 of 366 | +8 of 383 | +50 |

**The first beta 7 engine**, replaced before the release, 22 December 2026, run 51087870112: the installed engine
0.2.0.6 (Setup `144a2d4a…`, gate 51071867158), 40 minutes. All thresholds met on
both hosts. The Setup of the first beta 7 was a later build of the same gate's bundle
on main (run 51097986831, `8fef195b…`), not measured again. The two-hour
measurement has not been run.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 2,191, none | 2,215, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 45.3 / 65.1 ms | 34.3 / 55.3 ms | 100 / 250 ms |
| Memory trend over two hours | +2.4 MB of 1,117 MB | +6.5 MB of 1,117 MB | +111 MB |
| Handles trend over two hours | +7 of 364 | +1 of 382 | +50 |

**Beta 6's engine**, 22 December 2026, run 51009497177 on main: the installed
engine 0.2.0.5 (Setup `80089091…`, gate 50987100665), 40 minutes. All
thresholds met on both hosts. The response is slower than beta 5's (by 5 to 15 ms)
and well inside the threshold; one run on a hosted machine does not tell
whether the engine or the machine made the difference. The two-hour
measurement has not been run. The Setup that beta 6 ships is a later build of the
same gate's bundle (run 51021857422, `fd9af7fa…`, after a fix to the installer
test alone): the same 241 files, of which only the 21 that every build signs anew
differ.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 2,202, none | 2,212, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 39.6 / 63.2 ms | 37.9 / 55.3 ms | 100 / 250 ms |
| Memory trend over two hours | 0.0 MB of 1,111 MB | +3.2 MB of 1,112 MB | +111 MB |
| Handles trend over two hours | 0 of 347 | 0 of 364 | +50 |

**Beta 5's engine**, 22 December 2026, run 50928769062 on main: the installed
engine 0.2.0.4 (`5b513d5c…`, gate 50911238620), 40 minutes. All thresholds met
on both hosts. The two-hour measurement has not been run.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 2,223, none | 2,209, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 30.2 / 48.1 ms | 32.9 / 53.5 ms | 100 / 250 ms |
| Memory trend over two hours | +2.7 MB of 1,111 MB | +1.2 MB of 1,111 MB | +111 MB |
| Handles trend over two hours | 0 of 331 | 0 of 349 | +50 |

Trial, 22 December 2026 (Israel time), run 50907532487: 40 minutes instead of
two hours, on the engine of gate 50864380003 (before beta 5's changes). All
thresholds met on both hosts. The trend is computed for two hours from the
25 minutes after the warm-up, so this trial does not replace the full one.

| | windows-2022 | windows-2025 | Threshold |
|---|---|---|---|
| Clean opens, uses and closes | 60 of 60 | 60 of 60 | 60 of 60 |
| Texts typed, not seen within 5 s | 2,235, none | 2,220, none | none |
| Window did not answer | 0 | 0 | 0 |
| Response, median / 95 of 100 | 23.7 / 45.9 ms | 27.7 / 52.2 ms | 100 / 250 ms |
| Memory trend over two hours | +0.5 MB of 1,111 MB | +0.5 MB of 1,112 MB | +111 MB |
| Handles trend over two hours | 0 of 330 | 0 of 345 | +50 |
