# A6: performance (compiled ART code on Windows x64)

Status: M0 done (7 December 2026); M1 next. Research on branch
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
- Product runs without CheckJNI (as Android runs non-debuggable apps); tests
  keep it on for the fixture (`ANDRODOS_CHECK_JNI=1`).
