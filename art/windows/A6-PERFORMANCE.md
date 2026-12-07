# A6: performance (compiled ART code on Windows x64)

Status: M0, M2, M1 and M-a done (7 December 2026); M-b next. Research on branch
`ccr-c55602af-jrd5ji-research-a6` (probes and evidence in
`art/windows/research/a6/` there; Windows CI runs 47721474714, 47721783406).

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


## Next: boot image (M-b) and JIT (M-c)

- M-b: dex2oat.exe compiles the Framework boot class path into a boot image
  on Windows (image writer, `--base`, multi-image); `ImageSpace` must load
  image and oat files by copy (as above) and relocate them; the engine stages
  them read-only with hashes; apps then run without -Xint with compiled boot
  code, and startup, CPU and memory are measured against the baseline.
  Native code that overflows on a committed ART stack now meets the protected
  region (access violation) instead of the OS guard page.
- M-c: a JIT code cache as two views of one pagefile section (RW and RX),
  `FlushInstructionCache`, registration of the cache as a generated-code
  range, and the profile saver in the app's directory;
  `art_quick_update_inline_cache` takes R11, which the M2 backend preserves.
- Optional: unwind data for compiled code (`RtlInstallFunctionTableCallback`)
  so native stack walks and crash dumps cross compiled frames; nterp.
