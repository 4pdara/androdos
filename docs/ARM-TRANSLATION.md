# ARM apps on x64: design, prototype and stages

Status: design and prototype, 22 December 2026. Nothing is in the engine yet.
Owner decision (docs/CODEX-HANDOFF.md): the final version includes apps whose
native libraries are ARM only.

Only the app's native libraries are translated. Java and Kotlin code, ART and
the framework stay x86-64, so an app is slow only inside its own C/C++ code.

## Recommendation

1. **CPU: dynarmic** (azahar-emu fork, commit `a46601580d55`), linked into the
   engine. It translates AArch64 (and 32-bit ARM) user code to x86-64, builds
   with our MinGW toolchain and already has a Windows back end.
2. **Everything around the CPU stays guest code where it can.** The app's
   arm64 libraries run over an arm64 build of the same original bionic
   (`libc.so`, `libm.so`, `libdl.so`, `libz.so`) we already build for x86-64.
   Its Linux system calls go to our existing dispatcher
   (`art/windows/java/bionic_runtime.cpp`) after a small conversion.
3. **Only Android's own libraries are host thunks**: JNI, `libandroid`,
   `libjnigraphics`, `libEGL`/`libGLESv*`, `libOpenSLES`, `liblog`. The guest
   calls the x86-64 implementations we have.
4. **ART's native bridge interface is the hook.** ART already asks a bridge to
   open a library that `dlopen` refuses and to make typed entry points.
5. **AOSP Berberis (Android 17) and `native_bridge_support` are the reference
   for the boundary**, not for the CPU: arm64 call rules, structure layouts,
   the system call table and typed lists of the NDK functions, Apache-2.0.

One process runs one ABI. An app that has x86_64 libraries keeps using them;
translation is only for an app that has none.

### Why guest bionic and not host thunks for libc

- No thunk is needed for about 1,470 libc functions, no variadic `printf`
  conversion, no `FILE`, `pthread_t`, `jmp_buf` or `DIR` layout to match.
- `qsort`, `pthread_create`, `atexit`, TLS destructors, `setjmp`/`longjmp` and
  C++ exceptions stay entirely in guest code. The prototype proved this.
- The boundary becomes the Linux system call, which we have implemented,
  tested and documented.
- Cost: `memcpy`, `malloc` and `libm` run translated. Hot leaf functions
  (`memcpy`, `memset`, `strlen`) can later jump to the host as an
  optimization. libm stays translated: the results must be bionic's arm64 bits.

## Candidates

| Candidate | ARM on x86-64? | In our process on Windows? | Licence in a closed product | Result |
|---|---|---|---|---|
| [dynarmic](https://github.com/azahar-emu/dynarmic) | Yes: AArch64, ARMv7, Thumb | Yes: library, Win64 calls, SEH, optional W^X | **Compatible.** 0BSD | **Chosen** |
| [AOSP Berberis](https://android.googlesource.com/platform/frameworks/libs/binary_translation) | **No.** The public translator is riscv64 to x86-64 | Linux/Android only | Compatible (Apache-2.0) | Reference for the boundary |
| [QEMU user mode](https://www.qemu.org/docs/master/user/main.html) | Yes | No: Linux and BSD hosts only; a program, not a library | **Not compatible.** GPL-2.0 as a whole; TCG alone is mostly BSD/MIT, its ARM front end is not a separate product | Rejected; used for comparison only |
| [Unicorn](https://github.com/unicorn-engine/unicorn) | Yes | Yes | **Not compatible.** GPL-2.0; linking it would put the engine under the GPL | Rejected |
| [FEX](https://github.com/FEX-Emu/FEX), [box64](https://github.com/ptitSeb/box64) | No: they run x86 on ARM | - | - | Wrong direction |
| Eden's work on dynarmic | Yes | Yes | The Eden project is GPL-3.0: take nothing from its tree | Rejected |
| libhoudini, libndk_translation | Yes | Android only | Proprietary, no redistribution right | Not used, not downloaded |
| Our own translator | - | - | Ours | Years of work for what dynarmic already does |

Facts behind the table:

- Berberis in `android17-qpr2-release` (`863b583`, 9 September 2026) contains
  arm64 guest state, call rules, system calls, loader and bridge glue, but
  `cpu_emulation/decoder`, `lite_translator`, `heavy_optimizer`, `interpreter`
  and `translator` hold only riscv64. An arm64 decoder and translator are not
  published. (Checked in the tree, not taken from the README.)
- The original repository `merryhime/dynarmic` could not be fetched on
  22 December 2026, so we depend on forks. The azahar-emu fork's last commit is
  26 September 2026. We pin a commit and keep the source archive ourselves, as
  for the AOSP inputs. Plan as if we maintain it.

### Licence duties

Add to `packaging/third-party-notices.lock.json`: dynarmic (0BSD), xbyak
(BSD-3-Clause), fmt, mcl, robin-map, zydis and zycore (MIT), Boost headers
(BSL-1.0), and Berberis and native_bridge_support (Apache-2.0) if we copy their
tables. None asks us to publish our source. The arm64 bionic, libm and zlib
have the same licences as the x86-64 builds we ship. Third-party code is on the
list that a lawyer must review before launch (AGENTS.md).

## What the prototype proved

Built outside the repository. Machine: Linux container, Xeon 2.1 GHz, shared
with other work, best of five, three rounds. Android NDK r30 for all arm64
code. The times are for comparison between columns, not for the owner's PC.

**A. An arm64-v8a `.so` in a host process** (own loader: `PT_LOAD`, `RELATIVE`,
`GLOB_DAT`, `JUMP_SLOT`, `ABS64`, RELR; guest addresses equal host addresses).
All checks pass on Linux, and in a **Windows x64 build made with our MinGW
compiler, run under Wine**, with the code cache never writable and executable
at once:

- the constructor runs; a `Java_*` entry with int, long, float, double and
  stack arguments is called through a typed trampoline;
- the guest calls a `JNIEnv`-like table, including a variadic
  `CallIntMethod(...)` read by its shorty, and an imported `snprintf`;
- `RegisterNatives` gives the host a pointer it calls like any C function;
- host to guest to host to guest: `qsort` in the host with a guest comparator;
- NEON code; `nbody` in double gives bit-equal results to native code that
  also fuses multiply-add;
- the guest writes code, runs it, changes it and runs it again;
- four guest threads (`ldaxr`/`stlxr`) and one host thread add to one counter:
  exact total;
- a bad guest pointer arrives as a guest fault with its address, not a crash.

**B. A static arm64 Android program with real bionic, scudo and libc++**
(Linux only). Its system calls are renumbered and passed on. Correct: stdio,
four `std::thread`s with a mutex, thread-local storage, C++ exceptions through
11 frames with destructors, `setjmp`/`longjmp`, `std::map`, `sin`/`pow`, `stat`.

Speed of B against the same source built for x86-64 Android:

| Work | x86-64 | dynarmic, default | dynarmic, no global monitor | the same, exact faults | QEMU 8.2 (Cortex-A57) |
|---|---|---|---|---|---|
| SHA-256, 1 MiB | 4.1 ms | 10.6 (2.6x) | 10.6 (2.6x) | 14.6 (3.6x) | 16.0 (3.9x) |
| 13M floats, NEON | 2.0 | 10.7 (5.3x) | 10.7 (5.3x) | 11.5 (5.7x) | 141 (70x) |
| n-body, double | 7.6 | 10.0 (1.3x) | 9.8 (1.3x) | 12.7 (1.7x) | 72.7 (9.6x) |
| `fib(30)`, calls | 2.1 | 9.9 (4.7x) | 10.1 (4.8x) | 11.1 (5.2x) | 16.0 (7.6x) |
| heap sort | 9.3 | 19.8 (2.1x) | 20.7 (2.2x) | 19.6 (2.1x) | 20.2 (2.2x) |
| virtual calls | 9.4 | 29.4 (3.1x) | 28.2 (3.0x) | 30.6 (3.3x) | 78.8 (8.4x) |
| `malloc`/`free` | 9.5 | 109 (11.5x) | 41.7 (4.4x) | 43.9 (4.6x) | 102 (10.8x) |
| C++ exceptions | 23.2 | 174 (7.5x) | 169 (7.3x) | 196 (8.5x) | 286 (12.4x) |

Boundary cost (A, Linux): guest to host 10 ns when the host function runs
inside the translated code's callback and 54 ns when it leaves it; host to
guest and back 61 ns (90 ns under Wine). One more guest CPU costs 33 ms and
20 MiB. First call of a small function: 1 to 4 ms.

Published numbers: we found none for dynarmic. The QEMU project's own
measurement (QEMU 5.1-rc2) is
[16.3 host instructions for one AArch64 instruction](https://ahmedkrmn.github.io/TCG-Continuous-Benchmarking/Measuring-QEMU-Emulation-Efficiency)
on average, which counts instructions, not time.

**C. AOSP's own arm64 instruction tests** (Berberis `tests/inline_asm_tests`,
Android 17, 1,860 tests), run in the same way as B: **1,819 pass, 41 fail**.
QEMU passes all of them. The failures are:

- 40: baseline ARMv8.0 instructions that dynarmic does not have: `sqdmlal` and
  `sqdmlsl` (all forms), vector and scalar `sqrshl`/`uqrshl`, and the scalar
  forms of `sqdmull`, `sqrshrn`, `sqrshrun`, `uqrshrn`. An app may use these
  without asking, so **we must add them**. They are fixed-point NEON, typical
  of sound and picture codecs.
- 1: the "invalid operation" bit of `FPSR` after a comparison. dynarmic says
  its `FPSR` is approximate. Few programs read it.

The first run also crashed the translator itself (`INT64_MIN / -1` between two
constants); fixed, see the table below. LSE atomics (`cas`, `casp`,
`ldadd`, `swp` and the others) pass through a small fallback we wrote outside
translated code: correct, but slow. dynarmic's own test suite passes with our
patches (123 cases, 202,200 checks).

**D. Instructions in real apps.** Three apps in our matrix have no x86_64. Every
instruction of four of their libraries (MuPDF: `libmupdf_java`; Meshtastic:
`libsqliteJni`, `libjniMaplibreNativeC`, `libmaplibre-native-c`) was given to
dynarmic's decoder: 4,014,489 instructions. Not translated: 8 LSE atomics, 2 `ldapurh` and
a few MTE and shadow-stack instructions, all in compiler runtime functions that
test the CPU first, plus `brk`/`udf` traps and data. SimpleX (a Haskell core)
keeps data inside its code, so a listing cannot count it. This shows decoding,
not execution.

### Problems the prototype found in dynarmic

| Problem | What we do |
|---|---|
| **Crash in the translator** when a guest divides `INT64_MIN` by -1 and both are constants: the host division traps | Fix 1, `ir/opt/constant_propagation_pass.cpp`, `FoldDivide`: divisor -1 negates instead of dividing |
| 40 AOSP tests: the missing baseline NEON instructions (C) | Add them to dynarmic in stage 1; the AOSP tests are the proof |
| Load-acquire (`ldar`) of up to 64 bits was done with `lock xadd`, a write. It faults on read-only pages; bionic's `malloc` hits this at once | Fix 2, `backend/x64/emit_x64_memory.h`, `EmitReadMemoryMov`: a plain `mov` up to 64 bits (store-release is `xchg`, so the order holds) |
| On Windows with W^X the constructor writes to the code cache after it became read-only and crashes | Fix 3, constructors in `backend/x64/a64_emit_x64.cpp` and `a32_emit_x64.cpp`: `SetFastmemCallback` before `PreludeComplete` |
| Old MinGW headers lack fields that xbyak's cache topology code uses | Build with `XBYAK_CPU_CACHE=0` |
| ARM ignores the top byte of an address. arm64 scudo uses this | Address space of 56 bits with mirroring. The table above includes this cost |
| The global exclusive monitor takes a lock on each `ldxr`/`stxr` | `Unsafe_IgnoreGlobalMonitor`: a `cmpxchg` on the loaded value. The remaining difference from ARM is ABA only, the usual limit of translators; needs a stress test |
| Registers in a fault are not exact by default | `check_halt_on_memory_access`: exact, cost in the table |
| LSE atomics, `ldapr`, non-hint PAC, FP16 vectors, SVE, MTE and `cntvct_el0` are missing | Do not announce them (`getauxval`, `/proc/cpuinfo`). LSE and `ldapr` get the fallback from the prototype in stage 1 and real translations in stage 3; `cntvct_el0` in stage 1. An unknown instruction stops with its name, like our loud stubs |
| Each CPU object has its own translations and code cache | A pool, not one per thread forever (below) |

### Not proven

- Real Windows, and an AppContainer. Wine is not Windows. ART's own JIT already
  creates executable memory in the app's AppContainer
  (`art/windows/vm/jit_platform.cpp`), so we expect it to work.
- Anything inside ART: real `JNIEnv`, class loading, GC, a real app.
- The arm64 shared `libc.so` with our loader glue; it was a static libc.
- A guest signal handler, `cancel` of a thread, 32-bit ARM on real code.
- Meshtastic, MuPDF, SimpleX and every bank app: decoded at most, never run.
- The instruction tests (C) and the program (B) ran on Linux only.

## Design in our code

```
Java (ART, x86-64)
  | JNI entry, typed by the shorty        | JNIEnv table for the guest
  v                                       ^
arm/bridge.cpp  <---- run loop ---->  dynarmic  <- arm64 app .so
                                          |        arm64 libc++, libc, libm, libdl, libz
          svc #n (thunk stubs) <----------+----------> svc #0 (Linux system call)
  libandroid, EGL/GLES, OpenSL, log              bionic_runtime.cpp
```

New directory `art/windows/arm/` (C++, same module as ART, like the rest of the
app native layer):

| File | Work |
|---|---|
| `cpu.cpp` | dynarmic set-up, the run loop, the pool, guest stacks, cache invalidation |
| `bridge.cpp` | `NativeBridgeCallbacks`, typed trampolines, guest `JNIEnv`/`JavaVM` |
| `elf_arm64.cpp` | arm64 relocations and stubs |
| `syscalls_arm64.cpp` | numbers and layouts, then `adr_bionic` dispatch |
| `thunks_*.cpp` | typed lists for the Android libraries |

### Loading

`AndroDosAppElfOpen` (`art/windows/java/app_native.cpp`) refuses a machine other
than x86-64. Its parsing, packed relocations, hashing, dependency order,
`dlopen`/`dlsym` and `dl_iterate_phdr` stay shared. Different for arm64:
relocation types; no `%fs` or `syscall` rewriting at all (`elf_rewrite.hpp` is
x86 only); TLS descriptors; and **the image is never executable for Windows**
(guest code is data: read-only). A stray jump from the host then faults at once.

### ART hook

- `libnativeloader/native_loader.cpp` is linked into our VM
  (`scripts/art-vm-windows-link.py`) and its host path already does what we
  need: `dlopen` fails, `NativeBridgeIsSupported`, `NativeBridgeLoadLibrary`.
- `libnativebridge/native_bridge.cc` is linked too, but
  `art/windows/vm/runtime-dependencies.patch` closes it with "translation is
  unavailable on Windows". Replace that with a built-in callback table (no
  `dlopen` of a bridge file), only when the process ABI is arm64.
- `JavaVMExt` then asks `getTrampolineWithJNICallType(handle, name, shorty)`.
  The shorty tells which arguments are integer, float or double. This also
  covers `@FastNative` and `@CriticalNative` (no `JNIEnv`, no class).
- `RegisterNatives` from the guest goes through our table: the shorty comes
  from the signature, the pointer becomes a host trampoline before ART sees it.

### Calls

- **Guest to host.** Each host function has a guest address holding
  `svc #n; ret` (n from 1; 0 is Linux). A function that cannot call back runs
  directly; any other stops translated code first, because dynarmic must not be
  entered twice on one CPU. All JNI calls count as "may call back".
- **Host to guest.** Set `x0..`, `v0..`, stack, `lr` = a return stub, run until
  that stub. Nested calls recurse in our loop, outside dynarmic.
- **Types.** arm64 and x86-64 Android share sizes of `int`, `long`, pointers and
  `double`, but not the registers, small structures by value, `long double`
  users, or variadics. Lists must be typed. native_bridge_support
  (`e84e7de`) has them for arm64 to x86-64: `libGLESv2` 843 automatic and 2 by
  hand, `libEGL` 108 and 1, `libandroid` 475 and 12, `libjnigraphics` 37 and 2,
  `libmediandk` 210 and 6. We need only the functions we implement.
- **Variadic JNI** (`CallObjectMethod(...)`, `NewObject(...)`): read by the
  method's shorty from the arm64 registers and stack (or the arm64 `va_list`),
  then the `A` forms, as the existing x86-64 shadow table does.
- **Callbacks**: `RegisterNatives`, `ALooper`, `AChoreographer`,
  `ANativeActivity`, OpenSL queues, GL debug callbacks. Each one is wrapped when
  it is registered. A library function pointer returned by `eglGetProcAddress`
  is wrapped the other way.
- `longjmp` and C++ exceptions are ordinary inside the guest. Crossing a host
  frame is refused with a clear message; it is undefined on Android as well.

### System calls

`adr_bionic::host_syscall` already takes a number and six arguments. Before it:

- arm64 numbers to x86-64 numbers (arm64 has no `open`, `stat`, `pipe`, only
  the `*at` and `2` forms);
- `struct stat` 128 bytes, not 144; `epoll_event` 16, not 12; different values
  of `O_DIRECTORY`, `O_NOFOLLOW`, `O_DIRECT` in `openat` and `fcntl`;
- `clone`: the TLS and child-tid arguments change places;
- `rt_sigaction`, `rt_sigreturn`: the arm64 `ucontext`;
- `uname` says `aarch64`.

`mmap`/`mprotect` with `PROT_EXEC` never makes host-executable pages.
`munmap`, `mprotect`, `mremap` and `ic ivau` drop translations of that range on
every CPU. An unknown call stays `-ENOSYS` and is logged.

### Threads, faults and memory

- The guest thread pointer is `tpidr_el0`, one word per CPU: no TEB slot, no
  `%fs`. A Java thread that enters guest code for the first time gets a guest
  stack and an arm64 bionic TCB (`androdos_ld.cpp` built for arm64).
- `clone` starts a Windows thread on its normal stack; only the guest stack is
  bionic's. This is simpler than the x86-64 path, which swaps the real stack.
- **Pool:** a CPU object belongs to a thread while guest code is on its stack,
  then returns to the pool with its translations. Guest registers and TLS stay
  with the thread. Limit and code cache size are set in stage 3.
- **Exception order on Windows.** Our vectored handlers
  (`bionic_runtime.cpp`, ART's fault platform) run before dynarmic's frame
  handler. They must pass on a fault whose address is in the translated code.
  dynarmic then reports the guest address; we build the guest signal frame and
  run the guest handler, or end the process as today.
- **Asynchronous signals** are delivered when the CPU next stops
  (`HaltExecution`), never in the middle of a translated block.
- **W^X:** use the project's two-view cache (`CreateJitViews`) instead of
  changing page protection for every block.
- **Pages** are 4 KB on both sides. Libraries aligned to 16 KB load unchanged.
- **Memory order:** x86 is stronger than ARM, so ordinary accesses are right.

### ABI selection

| Place | Change |
|---|---|
| `src/AndroDos.Core/AppBundles.cs` (`RequireX64Code`, split choice), `LibraryService.cs` | Accept `arm64-v8a` when there is no `x86_64`; refuse 32-bit only with its own message |
| `src/AndroDos.Desktop/Services/FormatHelper.cs`, install and details views | "Runs through ARM translation, may be slower" instead of "will not run" |
| `HostActivityLauncher.extractNativeLibraries` | Extract the ABI chosen for the app |
| `art/windows/java/system_properties.hpp` | `ro.product.cpu.abi` and `abilist` follow the process ABI. An ARM process says only `arm64-v8a`, so loaders such as SoLoader pick the right files |
| `os.arch`, `primaryCpuAbi` | `aarch64`, `arm64-v8a` in an ARM process |

The app is told the ABI it really runs with. We do not hide that it is
translated and do not imitate a named phone.

## Stages

Each stage ends with a beta for the owner. Gates run on windows-2022 and
windows-2025, inside the AppContainer, beside the full existing gate.

A test tool for all stages: an engine option, for tests only, that forces
`arm64-v8a` for an app that has both ABIs. 27 of the 50 matrix apps have both,
so each can be compared with its own x86-64 run.

**Stage 1: first ARM app.** CPU, loader, arm64 bionic, system calls, bridge,
JNI, `liblog`. The installer accepts arm64 apps, marked "experimental".
- The three prototype fixes, and dynarmic's own tests, pass in CI on Windows.
- AOSP's arm64 instruction tests: 1,859 of 1,860 pass (all but the `FPSR` bit).
- The NDK fixture built for arm64 gives the same exact strings as x86-64:
  threads, exit order, exceptions, libm, libz and the C library suite.
- KeePassDX forced to arm64 opens the same database (Argon2 in native code).
- An x86-64 app never loads the translator, and its start time does not change.

**Stage 2: apps with pictures and sound.** `libandroid`, `libjnigraphics`,
`libEGL`/`libGLESv*`, `libOpenSLES`, `NativeActivity`.
- MuPDF shows a test page that matches a reference picture made with the same
  MuPDF version.
- Meshtastic opens and draws its map; SimpleX opens.
- The OpenGL fixture for arm64 passes; matrix apps forced to arm64: no app
  fails that passes as x86-64, or the reason is written down.

**Stage 3: speed and staying power.** CPU pool, two-view cache, exact faults and
guest signals, no global monitor, LSE and `ldapr` translated, host `memcpy` family.
- Thresholds of [STABILITY.md](STABILITY.md) with an ARM app in the set.
- Memory of an ARM app with 60 threads that used native code: a limit fixed
  before measuring.
- Atomics stress test: 8 threads, one hour, no wrong result.
- The table above measured on the owner's PC, and an app start compared.

**Stage 4: the owner's apps.** Bank and other ARM-only apps, from files the
owner supplies, in the order the owner chooses.
- For each: installs, starts, main screen, one real use, or a written reason.
- An app that refuses because of its own protection or Play Integrity is
  listed as "refuses". We do not work around it.

**Stage 5: 32-bit ARM (`armeabi-v7a` only) - decide first.** dynarmic has the
CPU, but our ART is 64-bit: 32-bit pointers force all guest memory, `JNIEnv`,
every handle and every structure below 4 GB with their own layout, plus an arm
build of bionic. It is close to a second port. No app in our matrix needs it
(the three without x86_64 all have arm64), and
[Google Play asks for a 64-bit version beside each 32-bit one](https://developer.android.com/google/play/requirements/64-bit).
- Gate to start: a named app the owner needs that has only `armeabi-v7a`.
- Until then such an app is refused with a clear message.

## Risks

| Risk | Answer |
|---|---|
| Bank apps detect translation or need Play Integrity | Likely for some, and not ours to defeat. Stage 1 to 3 do not promise them. Say so to the owner before stage 4 |
| dynarmic is made for game consoles and is no security boundary; its authors say it has had no security review | The boundary stays the AppContainer, as for x86-64 app code. Guest code can already do anything its own process can |
| A wrong instruction gives a wrong result without a crash | AOSP and dynarmic tests in CI; compare forced-arm64 apps with x86-64 |
| Small upstream, forks | Pinned source kept by us; small patches and added instructions, offered upstream only if the owner agrees |
| Memory and start time with many threads | Measured 20 MiB and 33 ms per CPU: the pool is required, not optional |
| Heavy games | NEON and call-heavy code is 3 to 6 times slower. Say "may be slower" in the app |
| Engine size | About 5 MB for the test program with dynarmic, plus arm64 bionic |
