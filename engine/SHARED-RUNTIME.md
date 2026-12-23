# The shared copy of the runtime, and where a start's time goes

Until beta 8 every `run-app` made a copy of the whole runtime for itself (engine, ART, ICU,
Framework, boot image, fonts, certificates, ANGLE, system apps: about 230 files, 380 MB),
hashed what is pinned, gave every file an ACL, and removed it all when the app closed. The app's
process then loaded DLLs and the boot image from files Windows had never seen, so a virus
scanner read them again at every start, and each system app's process did the same once more.

Now a data folder has one copy, made once per content and used by every app and every run:

    DATA_ROOT\.runtime\                    the user and the system only
      <first 16 digits of the key>-<random>\   the same
        in-use                             open while a run uses the copy
        copy.txt                           what is in it; renamed into place last
        runtime\...                        read and execute for AndroDos' capability

`engine/src/shared_runtime.cpp` holds it; `choose_shared_runtime` in `sandbox.cpp` fills it with
the same staging functions, and so the same checks, as a run's own copy. The app's APKs, its
libraries and its data stay the app's own and are staged for each run as before.

## What holds

- **An app only reads it.** Each file's ACL is protected and names the system, the user, and one
  reader: a capability of AndroDos' own (`runtime_capability_sid`, the SID Windows makes of the
  name `androdosRuntimeRead`), with read and execute only. Every process of `run-app` that runs
  from the copy gets that capability; no other AppContainer has it. An app's own SID is not in
  the copy, and neither is `ALL APPLICATION PACKAGES`. The folders above `runtime`, the record
  and the lock file are closed to apps.
- **It is what was pinned.** The staging functions check the Framework, the boot image, the
  system apps and the bionic libraries against their pins as they copy. The finished copy is
  read again: the Framework and the system apps against their pins once more, and the SHA-256
  of every file goes to `copy.txt`. A boot image that is refused makes no shared copy.
- **Every start checks all of it**: exactly the recorded files and folders, no link, every size,
  SHA-256 and ACL, on up to eight threads, through handles that stay open without write or
  delete sharing until the app has ended. So what was checked is what runs. A difference is
  logged (`replaced="changed file ..."`) and a new copy is made.
- **Making is atomic.** `copy.txt` is written, flushed and renamed into place after everything
  else; a folder without it does not count. (Renaming the folder itself fails while a virus
  scanner has any of its files open.) One run at a time makes a copy, under a named mutex that an
  AppContainer cannot open; a second start waits and uses the result.
- **An update** has another key: the engine's SHA-256, the pinned digests, and the names, sizes
  and times of the installed files. An app that runs keeps the old copy.
- **Removing.** After an app has closed, the engine removes every copy but the one used last, if
  it gets `in-use` for itself, which a run that uses the copy prevents.
- **Whatever goes wrong**, the run makes its own copy as before: no shared copy could be made or
  read, or the app's process ended before its VM started. `ANDRODOS_SHARED_RUNTIME=0` does the
  same (tests).

The app's working directory is the copy's `runtime` folder and `ANDROID_DATA` leads from there to
its own data. The app sees the guest paths it saw before. Its class path APK is now
`/data/app/<APP_ID>/base.apk` (a system process: its APK in `/system`), so no APK is needed
beside the runtime.

## What was considered

- *Hard links of one copy in each run's folder:* a link of a DLL that another app has loaded
  cannot be deleted, links share one ACL anyway, and 230 links and their removal are work at
  each start.
- *Running from the installed folder:* the installer would have to give apps access to the
  program folder, the layout differs, and an update replaces files under a running app.
- *An ACE for each app's SID:* the ACL of 230 files would change with each new app, while others
  use them.
- *Comparing only sizes and times at a start:* faster by the hashing, but a changed file with its
  old time would run.

## Where the time goes

One line per run, when the first frame is there (or at the end, without one):

    ANDRODOS_START_TIMES runtime=shared engine_ms=62 prepare_ms=65 apks_ms=7 runtime_ms=704 process_at_ms=818 vm_at_ms=1252 first_frame_at_ms=2011

| Field | Milliseconds |
| --- | --- |
| `runtime` | `shared` (used), `made` (made by this run), `per-run` (the run's own copy) |
| `engine_ms` | from the creation of the engine's process until it begins the run |
| `prepare_ms` | the app's folders are ready; this and every `_at_` count from the creation of the engine's process |
| `apks_ms` | copying the app's APKs (beside `runtime_ms`) |
| `runtime_ms` | finding and checking, or making, the shared copy |
| `own_runtime_ms` | making the run's own copy, when there is no shared one |
| `hub_ms` | connecting to the system apps' host |
| `process_at_ms`, `vm_at_ms`, `first_frame_at_ms` | the app's process created, its VM running, its first frame; -1: never |

`ANDRODOS_RUNTIME_COPY shared= made= files= bytes= [replaced=]` or `shared=0 reason=` tells which
copy it was. No line has a path.

Measured before the change (stability gate, run 51167882851, 60 starts on each hosted runner with
4 cores): launch to first frame about 2.9 s on Windows Server 2025 and 3.4 s on 2022, of which
about 2.4 s passed before the VM started. Files in the copy are also staged on up to eight threads
now, also for a run's own copy, and Windows' WebView2 runtime is looked for (its signature
checked) while the files are.

## Tests

- `androdos-shared-runtime-tests` (ctest, `engine/tests/shared_runtime_tests.cpp`): made once and
  used again, faster; a changed byte with the old size and time, a missing, added or shorter
  file, an added folder, a damaged record and a changed ACL are found; four starts at once make
  one copy; an update while a run uses the old one; and from two AppContainers with the
  capability every kind of write, delete, rename, new file and ACL change is refused, and without
  it also reading.
- The Framework gate's product run: runs 1 and 2 make and use the copy, run 3 finds a changed byte
  in `core-libart.jar`. Start times are recorded there, in the app gate and in the stability gate
  (`start_times`, `start_seconds`); no time is a threshold.
