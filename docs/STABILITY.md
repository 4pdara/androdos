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

Not measured here: a hardware GPU (hosted runners have none), sleep and
resume, several apps at once, two monitors.

## Results

None yet.
