# ARM apps on x64

Status, 23 December 2026: **built (stage 1 and most of stage 2)**. On Windows
Server 2022 and 2025 (run 51251449856) the ARM gate and the regression list of
seven ARM-only apps passed, drawn by the CPU and by the GPU path. For Open
Surge that pass proved only its menu: the test's key press had no length, the
game looks at the keys once a frame and missed it, and the menu's moving
background counted as the change the step asked for. In the next full gate
(51268842965) the game did start on windows-2025, and the pause was missed. The
key is now held for 0.4 s, and the steps ask for 40% and 15% of the picture. With
that, on the build of 51268842965, all seven apps passed on both hosts, CPU and
GPU (run 51284754875), and the pictures show the level and the pause menu. The
pictures of the other six apps were looked at on both hosts: each did what its
row below says. Of all 11 ARM apps tried in run 51251449856: Hoop Draw also
passed; MuPDF failed its GPU pass on windows-2025; Flauth opens no window and Helio stays
blank on both hosts. What is in the engine: "As built" below. The
recommendation and the prototype's numbers before it are of 22 December.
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
4. **Our own app library loader is the hook**, not ART's native bridge (which
   the first version of this page proposed): the loader already opens every
   app library and gives ART its entry points, so a second path was not needed.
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

In `packaging/third-party-notices.lock.json`: dynarmic (0BSD), xbyak
(BSD-3-Clause), fmt, mcl, robin-map, zydis and zycore (MIT), Boost headers
(BSL-1.0). No table of Berberis or native_bridge_support was copied; Berberis'
instruction tests (Apache-2.0) are built in CI and not shipped. None asks us to
publish our source. The arm64 bionic, libm and zlib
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

## As built

```
Java (ART, x86-64)
  | JNI entry: a host thunk               | the ordinary JNIEnv table
  v                                       ^
guest_arm64.cpp  <-- run loop -->  AndroDosArm.dll (dynarmic)  <-- arm64 app .so
                                          |        arm64 libc++ (the app's), libc, libm, libdl, libz, liblog
          a branch to a host address <----+----> svc #0 (Linux system call)
  libandroid, jnigraphics, EGL/GLES, OpenSL, ...     bionic_arm64.inc, then bionic_runtime.cpp
```

| Part | Where |
|---|---|
| Translator: dynarmic at a pinned commit with our patch, behind a small C interface | `art/windows/arm/` (`dynarmic.lock.json`, `dynarmic.patch`, `translator.cpp`), built by `scripts/arm64-translator-build.py` as `AndroDosArm.dll` |
| Calls both ways, guest stacks and code ranges | `art/windows/java/guest_arm64.cpp` |
| arm64 system calls, signals, crash report | `art/windows/java/bionic_arm64.inc` |
| ELF loading, variadic JNI | `art/windows/java/app_native.cpp` |
| arm64 `libc`, `libm`, `libdl`, `libz`, `libstdc++`, loader glue: the pinned sources of the x86-64 ones | `scripts/bionic-*-build.py --arch arm64`; in the engine's `system/lib64/arm64` |
| `liblog.so` for the guest (its functions are variadic) | `art/windows/bionic/arm64_log.c` |

`AndroDosArm.dll` is loaded when the first arm64 library is, so an app without
one never has it in its process.

### Which code runs

- One process runs one architecture. An app with x86_64 code runs that. With
  only arm64-v8a code it runs translated, and the log says
  `ANDRODOS_APP_ABI=arm64-v8a translated=1`. 32-bit code alone is refused.
- The app is told the truth about its process: `Build.SUPPORTED_ABIS` is
  `arm64-v8a`, `os.arch` is `aarch64` and the native `uname` says `aarch64`
  (`HostAppAbi`).
- `ANDRODOS_APP_ABI=arm64-v8a` in run-app's environment makes an app that has
  both run its arm64 code. For tests; no other value is passed on.
- The engine's `doctor` says `"arm64_apps":true`. The manager installs an
  arm64-only app only with such an engine, marked "ניסיוני", and chooses the
  `arm64_v8a` split of a bundle that has no `x86_64` one. The manager reads
  `"arm32_apps":true` in the same way for apps with 32-bit ARM code only
  (`ArmCode`). That part of the manager goes into a version only after the
  32-bit gates and real 32-bit apps passed on Windows.

### Calls

The guest branches to host functions at their own addresses; the translator
meets host code there and stops. One rule between the two call conventions
serves every function: integer arguments, floating-point arguments, the stack,
results (`guest_arm64.hpp` has the table). So no typed list of the Android
functions is needed. The variadic JNI functions read their arguments by the
method's signature.

Host code gets a thunk for each guest function. A guest pointer that reaches
the host without one (inside a structure, for example) faults, because guest
memory is never executable for Windows, and the fault handler sends it to the
same entry.

### Memory protection (W^X) and the sandbox

- Guest code is data for Windows: `PROT_EXEC` never makes an executable page.
- The code cache is one pagefile section seen twice: one view is executed and
  never written, the other is written and never executed. No page is ever
  both. ART's own JIT in the same AppContainer works in the same way.
- The AppContainer, its rights and its rules are unchanged. The translator is
  no security boundary, and nothing depends on it being one.

### Faults, signals, threads

- Registers are exact at a fault. The app's handler gets arm64's signal frame;
  without one the process ends as on Android, and the log has
  `ANDRODOS_APP_NATIVE_CRASH signal 11 (SIGSEGV), code 1, fault addr ...`,
  the registers and a backtrace with library names. The manager and
  `scripts/crash-symbolize.py` read these lines.
- A guest thread is a Windows thread with a guest stack. Translators are a
  pool: a thread holds one only while its guest code runs.
- A timer whose signal is for the whole process (GHC's run-time system) runs
  its handler on a thread of its own.
- A signal to another thread (`tgkill`, `pthread_kill`) stops that thread's
  translated code between two blocks and runs the handler there; a wait in a
  system call ends. Garbage collectors of games (Unity's IL2CPP, Mono) stop
  every thread this way. A thread inside host code takes it on its return.

### Limits

- Not carried between the conventions: more than eight floating-point
  arguments, structures over 16 bytes by value (`mallinfo` is handled), and
  structures of two or more floats, between guest and host code. Inside the
  guest all of this works.
- C++ exceptions and `longjmp` over host frames are not supported, as on
  Android.
- `@CriticalNative` methods: as for x86-64 app code.
- `fork` and `setitimer` are not supported (`-ENOSYS`, logged).
- Of `FPSR`, only the saturation bit is reliable. AOSP's one test of the
  "invalid operation" bit fails and is named in the lock file.
- SVE, MTE, FP16 vectors and pointer authentication are not announced
  (`getauxval`, `/proc/cpuinfo`) and not translated.
- Java's `Os.uname()` still says `x86_64`; `ApplicationInfo.primaryCpuAbi` is
  not set.
- The F-Droid store in the manager still lists only apps with x86_64 code or
  none.
- Speed: see the table of the prototype; NEON and call-heavy code is 3 to 6
  times slower than x86-64 code.

## Tests

| Test | Where it runs |
|---|---|
| AOSP's 1,860 arm64 instruction tests: exactly 1,859 pass | the Linux build job, over the same patched dynarmic, whenever the translator is built (`scripts/arm64-instruction-tests.py`) |
| ARM gate: our own arm64-only app (`samples/art-arm64`): JNI both ways, exceptions, threads, atomics, NEON, files, sockets, signals, timers, code it writes itself, sound callbacks, a GL picture that answers a click and a key, and a crash that must be reported | windows-2022 and windows-2025, CPU and GPU (`scripts/arm64-windows-tests.py`) |
| App matrix, kind `arm64`: the required apps below | both hosts, with every app run |
| Kinds `arm64-all`, `arm64-compare`: the other ARM-only apps; the matrix apps that have both ABIs, each by both | on request (`app_arm64`); reports |

### The required apps

From F-Droid, pinned by SHA-256 and signer in
`art/framework/app-arm64.lock.json`. No published version of any of them has
x86_64 code. "Used" is what the test does and what the app did under Wine.

| App | Native code | Used |
|---|---|---|
| Box Smasher 1.1.1 | LÖVE, LuaJIT, Box2D | a level started, a ball shot |
| Turns of War 0.0.3 | libGDX | the first level opened |
| CrossWords 4.4.208 | game rules and robot in C | a new game, the robot played a word |
| Freedoom 0.4.3 | GZDoom, OpenGL ES 1, OpenAL | the first level |
| Open Surge 6.1.3.0 | Allegro 5 | a game started and paused |
| Meshtastic 2.8.3 | SQLite | first screens of the set-up |
| SimpleX Chat 7.1.6 | Haskell core, encrypted SQLite | a local profile created |

Not required: MuPDF viewer 1.28.5a opens its file list. Flauth 1.1.0 (Flutter)
and Hoop Draw 1.0.0 (Godot 4) start, but Wine's shader compiler was too slow to
see their first picture. Helio 3.18 (JUCE) opens with an empty window; not
solved.

## Next

1. The Windows gates, then a beta for the owner.
2. Time and memory on the owner's PC; hosted `memcpy`; limits of
   [STABILITY.md](STABILITY.md) with an ARM app in the set.
3. The owner's own ARM-only apps, from files the owner supplies. An app that
   refuses because of its own protection or Play Integrity is listed as
   "refuses".
4. **32-bit ARM (`armeabi-v7a` only): the owner asked for it on 24 December 2026.** dynarmic has the CPU, but
   our ART is 64-bit: 32-bit pointers force all guest memory, `JNIEnv`, every
   handle and every structure below 4 GB with their own layout, plus an arm
   build of bionic. It is close to a second port. The named app
   is Angry Birds (the owner's file has `x86` and `armeabi-v7a` only;
   [Google Play asks for a 64-bit version beside each 32-bit one](https://developer.android.com/google/play/requirements/64-bit)).
   **The way chosen (25 December 2026), which avoids that second port:** ART and the app's Java code stay
   64-bit, and only the app's own libraries are 32-bit guest code. Guest memory is below 4 GB at the same
   address for guest and host; references are 32-bit tokens; a call from guest code to a host function
   goes through a table of words that are no code, and its arguments are converted by its signature.

   | Part | State |
   |---|---|
   | bionic's libc, libdl, libstdc++, libm and zlib for armv7-a, from the pinned sources (`--arch arm`) | built, twice the same bytes; the C library, thread, lock, signal, network and SQLite suites give the results of the x86-64 one, apart from what differs on every 32-bit ARM device |
   | The translator: `run32` in `art/windows/arm/translator.h`, the instructions dynarmic lacks in `a32_extra.hpp` | done; 44,375 instructions of 799 patterns give QEMU's results (`scripts/arm32-instruction-tests.py`) |
   | System calls with 32-bit structures, the loader for ELF32 | done (`bionic_arm32.inc`, `app_native_arm32.inc`) |
   | JNI (`jni_arm32.inc`), the NDK (`ndk_arm32.inc`, `sles_arm32.inc`; 1,701 functions cross by signatures that `scripts/arm32-signatures.py` reads from the NDK's headers), NativeActivity | done; AAudio is there for no app, 64-bit ones included |
   | Our own app for armeabi-v7a and our own 32-bit native activity, on Windows with ART | passed on windows-2022 and windows-2025 ([run 51780376091](https://github.com/4pdara/androdos/actions/runs/51780376091)) |
   | The manager and the engine | they install and open such apps (`arm32_apps` in the doctor's answer) |
   | 17 real apps (`art/framework/app-arm32.lock.json`) | first run on Windows, 25 December 2026 ([51773744955](https://github.com/4pdara/androdos/actions/runs/51773744955)); the table below |

   | Real app | First run | Cause, and what was done |
   |---|---|---|
   | Wormhole, Router Keygen, Lobsters, Atomize, opsu!, LBalance, WonderDroid X, Working Time Alert, Comics Reader | open and draw, with and without the graphics card | |
   | Wesnoth | opens and draws; the pass with the graphics card counts one frame drawn in software | the app draws that frame itself, with `SurfaceHolder.lockCanvas`. The pass's rule is the owner's and stays, so Wesnoth is no required app |
   | Tanks of Freedom, 2 Player Battle, Cow's Revenge (Godot) | ended when the sound started | a buffer queue's callback got an interface the app never took; it now gets the one it registered through (`opensles.cpp`) |
   | sudokunst (Qt) | ended while it read the theme | Qt reads `NinePatch`'s native memory by its address, which was above 4 GB; it is below now (`images_check.cpp`) |
   | KTrip (Qt) | a library not found | its plugin lies in a folder of its own; a needed library is now found by its name, as bionic does |
   | KOReader | a library not found | it opens `/system/lib/libm.so` itself; `/system/lib` now holds the 32-bit system libraries |
   | HoloPlay (React Native) | ended by a stub | a library with an undefined C++ symbol was loaded; it is refused now, as on a device, and the app takes its other one |

   The corrections were checked here as far as this goes without Windows: KOReader's 47 libraries and KTrip's load, and
   HoloPlay's debug libraries are refused while the release ones load. They then ran on
   Windows in full gate [51788126473](https://github.com/4pdara/androdos/actions/runs/51788126473) (windows-2022 and
   windows-2025, each with and without the graphics card):

   | Real app | After the corrections |
   |---|---|
   | Tanks of Freedom, 2 Player Battle, Cow's Revenge, HoloPlay | open and draw properly (seen in the pictures) |
   | KTrip | passes the automatic checks, but **its screen is empty**: Qt says that a module "is not installed" (`QtQuick` on one server, `QtQuick.Controls` on the other). Open |
   | sudokunst | past the theme; stops because Qt does not find its platform plugin `android`, which lies in the app's library folder and which the same Qt finds in the probe under Wine. Open |
   | KOReader | its libraries load; it then runs the command `chmod`, which AndroDos does not have, and does not expect the error. Open |
   | Router Keygen | works as before; its new step asks for more change in the picture than the page it opens makes (0.0095, not 0.01), so the report marks it as failed |

   So in beta 17 14 of 17 opened and drew properly, Wesnoth with its one software frame among them.

   For beta 18 ([51801920606](https://github.com/4pdara/androdos/actions/runs/51801920606) and
   [51810254008](https://github.com/4pdara/androdos/actions/runs/51810254008), both servers, with and without the
   graphics card; the pictures were looked at):

   | Real app | Cause, and what was done | Now |
   |---|---|---|
   | KTrip, sudokunst (Qt) | a 32-bit app's file number has 32 bits, NTFS's have 64; bionic's `realpath` compared a cut one with a whole one and found no file at all. `stat` cuts it now (`bionic_arm32.inc`) | KTrip shows "Start Journey" whole |
   | sudokunst | then `crc32b` in Thumb, in the system's zlib, which dynarmic knew only in ARM's encoding. CRC32 and CRC32C added (`dynarmic.patch`), compared with QEMU | its board, with the clock running |
   | KOReader | `chmod` run as a command is answered in the app's process (`owned_files.cpp`), in the folder the app changed to | its Quickstart Guide. It fills its window itself, which the graphics card's pass does not accept, so it is no required app |
   | Router Keygen | its step opens the settings now | passes |

   All 17 open and draw. Eleven, each used beyond its first screen by a step that must change the picture, are required in the
   gate since beta 18; 2 Player Battle, LBalance and Wormhole have no such step, HoloPlay
   waits for its server after its first screen ([51816966216](https://github.com/4pdara/androdos/actions/runs/51816966216)), Wesnoth and KOReader are explained above.

## Risks

| Risk | Answer |
|---|---|
| Bank apps detect translation or need Play Integrity | Likely for some. Stage 1 to 3 do not promise them. Say so to the owner before stage 4 |
| dynarmic is made for game consoles and is no security boundary; its authors say it has had no security review | The boundary stays the AppContainer, as for x86-64 app code. Guest code can already do anything its own process can |
| A wrong instruction gives a wrong result without a crash | AOSP and dynarmic tests in CI; compare forced-arm64 apps with x86-64 |
| Small upstream, forks | Pinned source kept by us; small patches and added instructions, offered upstream only if the owner agrees |
| Memory and start time with many threads | Measured 20 MiB and 33 ms per CPU: a pool, as built |
| Heavy games | NEON and call-heavy code is 3 to 6 times slower. Say "may be slower" in the app |
| Installer size | 6.7 MB of files (4.7 the translator, 2 the arm64 libraries), about 1.7 MB compressed |
