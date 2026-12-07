# A6: performance (compiled ART code on Windows x64)

Status: M0 and M2 done (7 December 2026); M1 next. Research on branch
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
- Product runs without CheckJNI (as Android runs non-debuggable apps); tests
  keep it on for the fixture (`ANDRODOS_CHECK_JNI=1`).

## Next: loading compiled code (M1, M-a)

- `ElfOatFile` maps OAT segments with `MAP_FIXED` from the file; the MemMap
  backend must copy them into the reservation (RW, then RX for `.text`) and
  honour `kElfSegmentAlignment` (4 KiB) inside 64 KiB granules. Then test that
  an OAT without `thread-register` (Linux dex2oat) is refused in
  `OatFileBase::Setup`.
- Compiled code probes the stack at `rsp-8192` on entry and relies on implicit
  null checks (dex2oat sets both for x86-64), while the Windows runtime sets
  `implicit_so_checks_`/`implicit_null_checks_` to false: M1 (committed ART
  stacks with a protected region, a vectored handler mapping faults in
  generated code to StackOverflowError/NullPointerException) comes first.
- Compiled code calls quick entrypoints through `Thread` (`call
  *off(%r11)`), so every entrypoint the backend uses must be the System V
  assembly stub; `art_quick_update_inline_cache` takes R11 (JIT only).
- The OAT records the boot class path locations and checksums; compile with
  the `-Xbootclasspath-locations` the engine passes, and keep compiled files
  in the engine-owned read-only location (hash-checked before mapping).
