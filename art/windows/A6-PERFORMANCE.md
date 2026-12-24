# A6: performance (compiled ART code on Windows x64)

Status: M0, M2, M1, M-a, M-b and M-c (JIT) done (7 December 2026). Research on branch
`ccr-c55602af-jrd5ji-research-a6` (probes and evidence in
`art/windows/research/a6/` there, now archived in `tools/research/a6/`; Windows CI runs 47721474714, 47721783406).

## Baseline

Interpreter-only ART (switch interpreter; no nterp, JIT, AOT or boot image),
CPU rendering. Runs 47717529343 and 47719288155
(`docs/validation/windows-resources-baseline-2026-12-07.json`): window in
3.1-4.4 s, CPU about 2 s (fixture) and 3-8.5 s (Markor), peak working set
560-650 MB per app process.

Measured on Linux with the same pinned ART (core-oj CPU workload): switch
interpreter 3.38 s, nterp 1.59 s, JIT 0.16 s steady state (21x). Startup gains
will be smaller (VM without an image, class verification, resources and CPU
drawing also count); they are measured at milestone M-b.

## Thread register

ART's x86-64 compiled code and assembly read `Thread*` fields through `%gs`.
On Windows `%gs` is the TEB, and the FS base is reset to 0 on every context
switch (measured, run 47718794297), so neither can hold `Thread*`. Today the
port expands each `%gs:X` in the assembly into a 4-load PE TLS chain with
register saves (`art/windows/vm/port_assembly.py`, `thread_tls.cpp`).

Chosen: `Thread*` in a fixed TEB TLS slot (index 63, `%gs:0x1678`), each
access a two-instruction sequence (`movq %gs:0x1678,%r11; op off(%r11)`).
Measured on Windows 2022/2025 (also in an AppContainer): 0-0.02 ns per access,
like a reserved register, about 30x cheaper than the current expansion; the
slot is free at startup and reads correctly under preemption. Sites: 37
`gs()` uses in the optimizing compiler/JNI/trampoline code, 60 lines of
runtime assembly (1,560 instructions after macro expansion), nterp's rSELF.
A reserved callee-saved register (R15) stays a later optimization.

## Milestones (each proven in Windows CI on 2022 and 2025)

1. **M0, thread slot:** reserve TLS slot 63 when the VM DLL loads (fail
   closed to the current path if taken); `Thread::Current` and the assembly
   through `%gs:0x1678`. All existing gates pass; no other `%gs` access left.
2. **M1, faults and stacks:** implicit stack-overflow probes (compiled code
   requires them) and null checks through a vectored handler on generated
   code ranges; fully committed ART thread stacks with a protected region.
3. **M2, compiler for Windows:** the optimizing compiler built with MinGW from
   the same tree (same layout as the runtime), the 37 thread sites patched,
   an OAT header key for the slot.
4. **M-a, AOT:** `dex2oat.exe`; the fixture's odex loaded (segments copied to
   RW then RX memory first; shared 64 KiB-aligned views later); a static
   method runs compiled.
5. **M-b, boot image:** a boot image for the Framework boot classpath, built
   in CI on Windows; startup, CPU and memory measured against the baseline.
6. **M-c, JIT:** dual-mapped code cache (RW and RX views of a pagefile
   section), instruction cache flush, profile saver in the app's directory.

Optional: nterp (measured 2.1-2.6x over the switch interpreter), unwind
registration for compiled code (`RtlInstallFunctionTableCallback`).
Estimated 40-60 working days to M-c.

## Constraints

- Compiled OAT/boot image files live in an engine-owned, read-only location
  (never in the app's writable data) and are verified by hash before mapping;
  the JIT stays W^X through two views. The AppContainer allows dynamic code
  (no ACG; measured `ProhibitDynamicCode=0`).
- Managed code, assembly entrypoints, `JNICALL` natives and app ELF libraries
  stay System V; Win32, CRT, thread entry functions and the VM's internal C++
  stay Windows-convention.
- Binaries must not be marked CET-compatible (`art_quick_do_long_jump`).

## Done already

- **M0 done** (run 47723357956 at 851502b, Windows 2022 and 2025, all gates;
  `docs/validation/windows-a6-m0-thread-slot-2026-12-07.json`): TLS slot 63
  reserved when the VM DLL loads (fail closed), `Thread::Current` and all
  ported assembly read `%gs:0x1678`; the build rejects any other `%gs`
  form or emulated TLS for the thread pointer. CPU and memory unchanged
  within noise (expected: the interpreter rarely reads `Thread*` from
  assembly; compiled code will).
- **M2 done** (run 47739821500 at 773c3ef, workflow
  `art-compiler-windows.yml`, Windows 2022 and 2025;
  `docs/validation/windows-a6-m2-compiler-2026-12-07.json`; the existing
  `art-dex-windows.yml` gates pass with the runtime change, run 47739820381):
  - `scripts/art-compiler-windows-build.py` builds ART's optimizing compiler
    (x86-64 backend, plus the x86 group ART always builds with it; no ARM or
    RISC-V), the disassembler, dex2oat, oatdump and a codegen probe with the
    runtime's own compiler command, and links each `.exe` statically with the
    very objects of `AndroDosArtVm.dll`. ART's layout generator
    (`asm_defines`, 176 Thread/ArtMethod/mirror/frame constants) run with the
    compiler's flags must equal the runtime's header byte for byte.
  - The x86-64 backend has no GS prefix any more
    (`art/windows/compiler/compiler-thread.patch`): `LoadThreadRegister`
    emits `movq %gs:0x1678, reg` and every Thread access is `op off(reg)`
    (code generator, intrinsics, JNI macro assembler, trampolines; 30 call
    sites). R11 (TMP) carries the argument of the inline-cache stub and of
    the arraycopy mark call: those use RAX (clobbered by the stub) and an
    extra temporary; the clinit check at method entry uses RAX; the JNI
    Runnable-to-Native transition uses a saved callee-save register.
  - dex2oat writes the OAT key `thread-register=windows-teb-tls-slot-63` and
    compiles x86_64 only. The runtime (`art/windows/vm/runtime-aot.patch`)
    admits AOT-compiler mode for dex2oat and refuses any ELF OAT file without
    that key.
  - On both hosts `dex2oat.exe` compiles imageless (`-Xbootclasspath`,
    `--base`, `-Xmx256m`, `-Xusejit:false`) the signed fixture APK
    (5 methods, 18,328-byte odex), okhttp.jar (2,211 methods, 1,876 code
    bodies) and conscrypt.jar (3,028 methods with 309 JNI stubs); the odex
    files are bit-identical on 2022 and 2025. `scripts/art-compiler-code-gate.py`
    reads the OAT header from the ELF file, walks every compiled body
    (OatQuickMethodHeader, CodeInfo code size), stops at each body's constant
    area and disassembles with llvm-objdump (Windows) and GNU objdump
    (Linux): 35,080 slot loads in the OAT files and 1,584 in 206 probe
    trampolines and JNI stubs, no other GS or FS access.
  - Open: oatdump.exe builds but cannot open OAT files yet (ELF segments are
    mapped `MAP_FIXED` from the file, which the Windows MemMap backend
    refuses; M-a). The runtime key check is therefore not yet exercised by a
    load.
- **M1 and M-a done** (workflow `art-compiler-windows.yml` runs 47775334967
  at ea5da77 and 47780253557 at f031c0e, Windows 2022 and 2025;
  `docs/validation/windows-a6-m1-ma-compiled-2026-12-07.json`):
  - Loading (`art/windows/vm/runtime-compiled.patch`): `ElfFileImpl::Load`
    copies each OAT segment into the loader's reservation (read-write pages,
    then the segment's protection, read-execute for `.text` with an
    instruction-cache flush); `VdexFile::OpenAtAddress` copies the vdex into
    the range the ELF file already mapped. Nothing is file-mapped at a fixed
    address, so 4 KiB segments fit inside 64 KiB granules.
  - Faults and stacks: implicit null and stack-overflow checks are on
    (suspend checks stay explicit, as upstream on x86-64). Each ART thread's
    stack is committed from ART's protected region up, its guard page dropped
    and the TEB `StackLimit` lowered to match; the protected region is
    `PAGE_NOACCESS` (`thread_platform.cpp`). winpthreads already commits the
    requested size of threads ART creates (no reserved pages left); attached
    threads and the guard pages account for 5.6 MB committed and 216 KiB of
    guard in the test process. The existing vectored handler and FaultManager
    turn faults in generated code into NullPointerException and
    StackOverflowError.
  - Overflow gap: `ART_STACK_OVERFLOW_GAP_x86_64` is 16 KiB (runtime and
    compiler; the probe is `testq %rax, -0x4000(%rsp)`). With 8 KiB, a
    compiled-code StackOverflowError left 3.2-3.6 KiB above the protected
    region (run 47770991456). With 16 KiB, on a zeroed stack bottom, the
    handler, throw and delivery wrote nothing lower than 11.2 KiB above it
    on Windows 2025, and on 2022 in runs 47779139254 and 47780253557; in
    three earlier 2022 runs one write sat 3.1 KiB above the protected region
    with either gap (it did not move with the gap, so it is not the throw
    path's own use). The test requires the protected region to stay
    untouched, and it does in every run on both hosts.
  - Proof (`art-compiled-test`, `scripts/art-compiled-windows-tests.py`):
    `samples/art-compiled` is built with the pinned D8, compiled on Windows by
    dex2oat.exe with the engine's boot class path, locations and `PCL[]`,
    staged read-only beside the engine-owned runtime with SHA-256 checks, and
    run without -Xint in the AppContainer. Four methods run compiled (entry
    point is optimized code in the executable odex with a matching
    `OatQuickMethodHeader`); `checksum` agrees with the interpreted copy and
    C++ for 5 inputs; a compiled null dereference raises a NullPointerException
    that compiled code catches; compiled recursion raises a StackOverflowError
    at depth about 153,500 that compiled code catches; a compiled loop stops
    for 20 collections on another thread (pTestSuspend); the copy whose odex
    carries `thread-register=linux-gs-thread-pointer` is refused by
    `OatFile::Open` and runs interpreted. Thread entrypoints the compiled
    fixture calls (code gate): pTestSuspend, pAllocArrayResolved32,
    pAllocObjectResolved, pInitializeStaticStorage, pResolveType; every
    `QuickEntryPoints` setter takes an `ART_RUNTIME_ABI` (System V) function
    type, so a non-System V entrypoint does not compile.
  - Apps keep running interpreted (`-Xint` in the product run, the Framework
    probe and the Java fixture); the existing `art-dex-windows.yml` gates with
    every probe, Markor and KeePassDroid included, pass with these runtime
    changes (run 47780250350 at f031c0e).

- Product runs without CheckJNI (as Android runs non-debuggable apps); tests
  keep it on for the fixture (`ANDRODOS_CHECK_JNI=1`).

- **M-b done** (branch `ccr-c55602af-jrd5ji-a6-boot`; `art-dex-windows.yml`
  run 47828288845 with every probe and app at 0be4a12, `art-compiler-windows.yml`
  run 47828293369, Windows 2022 and 2025; the same with full page heap for the
  engine: run 47836044781;
  `docs/validation/windows-a6-mb-boot-image-2026-12-07.json`):
  - Build: the compiler build also links `profman.exe`
    (`art/windows/compiler/compiler-image.patch`: the image writer avoids
    libstdc++'s `std::all_of` over stride iterators, which divides by a zero
    stride for a class without fields; profman opens profiles binary; dex2oat
    opens `--preloaded-classes` without the `"e"` mode the Windows CRT refuses).
    The inputs are Android's own boot image profiles and preloaded-class lists
    (ART's `build/boot/` and frameworks/base's `boot/`, pinned by commit and
    SHA-256 in `art/windows/boot-image/inputs.lock.json`); every class of
    `androdos-host.jar` is added in full.
  - On each Windows host (`scripts/art-boot-image-windows.py`, about 6 s):
    profman.exe writes the binary boot profile; dex2oat.exe compiles the
    engine's 9-jar boot class path (same order and `boot/...` locations) into a
    multi-image boot image, `speed-profile`, uncompressed, `--base=0x70000000`,
    the thread-register key in the first oat file. 27 files: 23.3 MB images,
    16.3 MB oat, 101.8 MB vdex (the dex files, which the interpreter otherwise
    extracts from the jars); 29,946 compiled bodies, every one through the
    TEB-slot code gate (2.7 M instructions, the 7 oat trampolines included).
    Bit-identical on both hosts.
  - Address and budget: the runtime moves the image by a random multiple of
    64 KiB within ±16 MiB of 0x70000000, so the whole reservation must end below
    0x7ffe0000 (KUSER_SHARED_DATA), at most about 239 MiB; the build refuses a
    larger one. The MemMap ledger grows from 1 GiB to 1.25 GiB for it (with only
    1 GiB, Markor's own dex extraction failed beside the -Xmx384m semispaces).
  - Loading (`art/windows/vm/runtime-image.patch`): `ImageSpace` copies each
    .art file into its part of the reservation (no fixed-address file views),
    oat and vdex by copy as in M-a; relocation rewrites the copies. The later
    oat files of a multi-image boot image have no key-value store upstream: one
    is admitted only inside a boot image reservation (or opened without
    executable code to validate it), and the first component's oat file must
    carry the Windows thread-register key.
  - Staging (`engine/src/sandbox.cpp`, run-app only): the manifest
    `boot/boot-image.sha256` names the SHA-256 of each of the 9 jars and the
    SHA-256 and size of each of the 27 files. The engine hashes the staged jars
    (the Framework by the digest the caller verified), copies each image file
    with its hash checked into `boot/x86_64` of the read-only runtime copy
    (since beta 9 one for all runs, `engine/SHARED-RUNTIME.md`) and sets `ANDRODOS_BOOT_IMAGE=1` for the child. Anything missing or
    different: no image, `ANDRODOS_BOOT_IMAGE_STAGE=rejected <reason>`, and the
    app runs interpreted (`-Xint`) as before.
  - Run: with the image, RunApp passes `-Ximage:boot/boot.art` and the
    boot class path locations and drops `-Xint`; boot class path code runs
    compiled (33,091 methods of the image enter compiled code when the window
    is up), the app's own dex is interpreted. The tests require every product
    and app run to have used the image (`ANDRODOS_BOOT_IMAGE loaded=1`).
    Faster code exposed a host gap: `ActivityThread.sMainThreadHandler` was
    never set (ActivityThread.main sets it), so KeePassDroid's database thread
    failed in SharedPreferences listener delivery; the activity host now sets
    it after attach as main does.
  - Measured (medians; interpreted = run 47801311096 at the base commit,
    same hosts): time to window 3.3-4.1 s -> 2.3-3.1 s; CPU per run fixture
    2.4-2.5 s -> 0.66-0.81 s, Markor 2.8-3.1 s -> 0.66-0.83 s, KeePassDroid
    2.6-2.8 s -> 0.44-0.92 s, MetroVault 19-21 s -> 10-13 s; peak working set
    560-580 MB -> 231-252 MB for the fixture and KeePassDroid's later runs,
    about the same (616-634 MB, +30-50 MB) for the runs whose heap grows
    (Markor, MetroVault, KeePassDroid's first run); peak commit +35 MB. The
    run-app staging (141 MB copied and hashed) is inside the time to window.
  - Deferred: compiling each app's dex at install time. dex2oat.exe would have
    to run in the app's AppContainer over the untrusted APK, write into an
    engine-owned location the app can only read, and be pinned per APK; this
    measures the boot-image-only gain first. The app's dex stays interpreted.


- **M-c done** (branch `ccr-c55602af-jrd5ji-a6-jit`; `art-dex-windows.yml`
  runs 47895503949 and 47913138359 at 058d25b and 47890737739 at a8f9af8
  (same code, weaker real-app check) with every probe and app, full page heap:
  run 47918491002 (JIT evidence and code gate in every run there too), `art-compiler-windows.yml` run
  47895528651, Windows 2022 and 2025;
  `docs/validation/windows-a6-mc-jit-2026-12-07.json`). JIT, not install-time
  dex2oat: the original JIT needs no new sandbox, no extra writable or
  executable files and no per-APK state, and it also compiles boot class path
  methods the speed-profile image left out.
  - Compiler in the app runtime: as libart links libart-compiler, the shipped
    `AndroDosArtVm.dll` links the compiler objects dex2oat.exe links (built from
    the same runtime build, hashes checked; `art-vm-windows-java-build.py
    --compiler`) and `art/windows/compiler/jit_factory.cpp`, which registers
    `jit_create()` with the runtime (`art/windows/vm/jit_platform.h`). The core
    runtime (interpreter tests, dex2oat) has no compiler; asking it for the JIT
    fails at startup. The DLL grows from 12.3 to 15.6 MB.
  - Code cache (`art/windows/vm/runtime-jit.patch`, `jit_platform.cpp`): ART's
    dual-view layout with a pagefile section in place of the memfd. One
    `SEC_RESERVE` section; a read-only data view and a read-execute code view
    side by side below 4 GiB (placed atomically with `VirtualAlloc2`
    placeholders and `MapViewOfFile3`; compiled code reads root tables through
    32-bit absolute addresses), and one read-write view elsewhere through
    which ART writes code and data. No view is writable and executable; the
    views are not MemMap ledger regions, so ART's mprotect cannot reach them,
    and with two views ART never re-protects them. A self-check at creation
    requires shared pages and the exact view protections. Pages are committed
    when the mspaces grow (`JitMemoryRegion::MoreCore`): MetroVault's cache
    grew from 64 KiB to 4 MiB. Every commit of code flushes the instruction
    cache of the executable range and calls `FlushProcessWriteBuffers` (the
    sync-core membarrier counterpart). The executable view is registered as
    generated code through ART's own path (`AddGeneratedCodeRange`), so the
    vectored handler turns implicit null and stack checks in JIT code into
    exceptions as for AOT code. One JIT worker thread; no zygote paths.
  - Options (run-app, only with the verified boot image): `-Xusejit:true`, the
    thresholds ART used by default in Android 7 to 9 (`-Xjitwarmupthreshold:5000
    -Xjitthreshold:10000`; with today's 0xffff only MetroVault and Markor's
    first run reached them in run 47882944179) and no mini debug info (nothing
    on Windows reads the GDB JIT interface). The MemMap ledger grows by 128 MiB
    to 1408 MiB for the compiler's arenas. The profile saver stays off.
  - Evidence (every product and app run, both hosts): run-app prints ART's own
    `JitCodeCache::Dump` (`ANDRODOS_JIT_ART`) and the app's methods whose entry
    point is JIT code (`ANDRODOS_JIT`, `ANDRODOS_JIT_APP_METHOD`). The tests
    require JIT compilations in every run, the fixture's own hot method
    (`JitProbe.mix`, new in the signed fixture) as JIT code with its exact
    result in every run, and app methods with JIT code in every run of each real
    app: per run fixture 1 (with OSR), Markor 162-163 / 36 / 36, KeePassDroid
    31 / 18 / 23, MetroVault 912-922 (711 baseline, 285 optimized and 4 OSR
    compilations, 1.6 MB of code).
  - Run-time code gate: with `ANDRODOS_JIT_CODE_DUMP=1` (tests only; the engine
    forwards only that exact value, only to run-app) the app writes every JIT
    body (methods, OSR code, JNI stubs) to its data directory after its window
    closed, with code collection stopped first; the test disassembles each
    body with llvm-objdump on the Windows host (`art-compiler-code-gate.py`
    `check_jit_dump`, same rule and constant-area handling as for oat files).
    Over the three runs: 4,729 bodies, 1.87 M instructions, 112,421 TEB-slot
    loads on Windows 2022 (4,661, 1.85 M, 111,237 on 2025), no other GS or FS
    access.
  - Measured (medians over the three runs per host; M-b = run 47828288845; CPU
    is the whole app process, JIT thread included): time to window about the
    same (2022: fixture 2.3 -> 2.4 s, Markor 2.6 -> 2.6 s, KeePassDroid
    2.3 -> 2.4 s, MetroVault 3.3 -> 2.8 s; 2025: 3.1 -> 2.6, 2.8 -> 2.6,
    2.8 -> 2.6, 2.8 -> 2.8 s). CPU: MetroVault 10.3 -> 6.3 s (2022) and
    13.3 -> 4.1 s (2025); short runs on 2022 pay for their compilations
    (Markor 0.66 -> 1.08 s, KeePassDroid 0.44 -> 0.78 s, fixture 0.66 -> 0.78 s,
    which now also runs JitProbe), on 2025 about even (0.83 -> 0.94, 0.92 -> 0.86,
    0.81 -> 0.73 s). Peak working set +4 to +10 MB.
  - Left: the profile saver (an app profile in the app's directory, then a
    profile-guided install-time compilation); unwind data for compiled frames
    (`RtlInstallFunctionTableCallback`) for native stack walks and crash dumps;
    the views are kept for the life of the process (one code cache per process).

- **Disk of every app** (24 December 2026, goal item 4; **measured on Windows**, 51669065921, `disk` of each app's report).
  48 real apps after their runs: the APK, unpacked libraries, compiled code, WebView's and the app's own files. Until beta 13 an installed app had its APK on the
  disk twice, once in the library and once in its folder; it is one file under two names now (the apps gate checks it: `ANDRODOS_APP_APKS_SHARED`). The test
  copies the APK from outside, so "before" is its files with the APK counted twice, and "now" with it once:

  | | Before | Now |
  | --- | --- | --- |
  | The middle app | 27.3 MB | 15.4 MB |
  | All 48 together | 3,021 MB | 1,884 MB (38% less) |
  | Wikipedia | 233.6 MB | 126.6 MB |
  | Organic Maps | 149.6 MB | 83.6 MB |
  | Forkgram | 127.2 MB | 83.1 MB |
  | Metrolist | 46.2 MB | 32.2 MB |
  | AntennaPod | 36.2 MB | 19.6 MB |
  | Clock (DeskClock) | 14.7 MB | 7.4 MB |

  What an app downloads for itself later is not in this, and neither is the runtime that all apps share.

- **Memory of every app** (24 December 2026, goal item 4; **measured on both hosts**).
  The same 32 real apps, each with and without the GPU (64 runs a host), beta 14 (51511075723) and beta 15's code (51612424991):

  | Median (smallest-largest) | Beta 14 | Beta 15 |
  | --- | --- | --- |
  | Committed, Server 2025 | 1,143 MB (1,086-1,382) | 289 MB (232-472) |
  | Committed, Server 2022 | 1,146 MB (1,085-1,380) | 289 MB (231-472) |
  | Peak working set, Server 2025 | 626 MB (601-823) | 245 MB (191-401) |
  | Peak working set, Server 2022 | 622 MB (598-819) | 241 MB (187-397) |

  The time to the window is about the same (3.1 and 3.1 s on 2025, 2.8 and 2.6 s on 2022). Peaks of short runs, not of a day's use.
  Before (run 51554859680, Windows 2025, six real apps): 1,104-1,210 MB committed and a peak working set of 604-717 MB for each app.
  Three causes, three changes:
  - *The Java heap.* Both semispaces of 384 MB were committed when the runtime started, 768 MB in every app. They are reservations now
    (`androdos_art_on_demand`, `androdos_art_backed` in `memmap/backend.cpp`; `runtime-memory.patch`): a space takes memory by the megabyte as objects
    reach it, before the pointer moves, so no system call ever meets a page without memory; it gives everything back when it is emptied. When
    Windows has no more, the allocation fails as a full heap does.
  - *Every collection wrote 384 MB of zeros.* ART empties a space with `memset` and then `madvise` wherever it is not Linux (`kMadviseZeroes`), so the first
    collection put the whole space into the app's working set. The pages given back come zeroed from Windows; nothing is written.
  - *The boot image's vdex files, 102 MB, were copied into every app.* They are read-only views of the files in the shared runtime copy now, one set of pages
    for all apps (`MAP_SHARED` with `PROT_READ` in the backend, `runtime-compiled.patch`); the range kept for them in the oat file gives its memory back. The images (24 MB,
    relocated) and oat files (17 MB) are still copies. Uncompressed dex files in an APK are such views too (`art-dex-windows-build.py`).

## Next

- Native code that overflows on a committed ART stack meets the protected
  region (access violation) instead of the OS guard page.
- App code at startup: the JIT compiles it only once hot; profile-guided
  install-time dex2oat.exe (sandboxed, engine-owned output, per-APK hashes)
  would also cover the first run's cold code, with the JIT's profile as input.
- Memory: images and oat files of the boot image are still copied into every app (41 MB); sharing them needs 64 KiB-aligned segments
  and one address for all apps. Compressed dex files of an APK are unpacked into every process's memory.
- The JIT profile saver in the app's directory.
- Optional: unwind data for compiled code (`RtlInstallFunctionTableCallback`)
  so native stack walks and crash dumps cross compiled frames; nterp.
