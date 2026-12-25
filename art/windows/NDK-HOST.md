# A4: app native libraries (NDK) on Windows

Status: first acceptance passed (run 47710512928 at 062faa3, 6 December 2026). First acceptance (docs/RELEASE-X64.md): an
NDK library that uses pthreads, mmap and files runs from a Java APK through
`System.loadLibrary`, inside the app's AppContainer, on Windows 2022 and 2025.

Language (owner decision, 8 December 2026; docs/CODEX-HANDOFF.md): the
syscall layer, the bionic subset and the ELF loader stay C++, because they
run inside the app's AppContainer next to the app's own native code; new
broker-side code outside the AppContainer that handles app requests is
written in Rust and fuzzed.

## Why it comes now

By the owner's priority (banks, WhatsApp, Waze, Chrome), every target app
ships native libraries (`lib/<abi>/*.so`): crypto, media, maps, Chromium.
None of them runs without A4. WebView and media (rest of A7) are native too.

## What an app library is

An Android ELF64 shared object built by the NDK against bionic
(`libc.so`, `libm.so`, `libz.so`, `libdl.so`, `liblog.so`, `libandroid.so`, ...),
compiled for the SysV x86-64 ABI (AArch64 on ARM). It exports JNI functions
(`JNI_OnLoad`, `Java_*`) and calls the JNI function table it is given.

## Design

1. **Loading.** ART's native loader (`art/windows/vm/loader_platform.cpp`)
   opens the library the app asks for. A PE file keeps today's path
   (`LoadLibraryExW`, the engine's own libraries). An ELF file goes to the
   ELF loader: the engine's linker (`engine/src/dynamic.cpp`, `image.cpp`,
   qualified in docs/ENGINE-LINKER-VALIDATION.md and ENGINE-TLS-VALIDATION.md)
   built for the MinGW side as well, so the loader and the bionic subset live
   in the same module as ART. Libraries load from the app's own
   `nativeLibraryDir` only (extracted from the APK by the installer path,
   x86_64 on x64 hosts); `DT_NEEDED` app libraries resolve in that directory.
2. **bionic subset.** Imports of the NDK system libraries bind to functions
   implemented on Windows with `__attribute__((sysv_abi))` (the app's calling
   convention): memory (`malloc` family, `mmap`/`munmap`/`mprotect` over
   `VirtualAlloc`/file mappings), files (`open`/`read`/`write`/`close`/
   `lseek`/`fstat` through the same guest mounts and owned descriptors as
   libcore), threads (`pthread_create`/`join`/`mutex`/`cond`/`key`/`once`),
   time, `errno` (`__errno`), strings, `dlopen`/`dlsym` within the app's
   libraries, `__android_log_print`, stdio over `__sF`, the C.UTF-8 locale
   and 32-bit `wchar_t` text, `stat`, `syscall` (futex, gettid, getrandom),
   rwlocks and `dl_iterate_phdr` (for the C++ unwinder). An import with no
   implementation is bound to a loud stub: the load log names it, and a call
   stops the process with its name (never a silent result).
3. **JNI table.** ART calls native methods and `JNI_OnLoad` in the System V
   convention (`JNICALL`), but its `JNIEnv`/`JavaVM` tables hold
   Windows-convention functions (AOSP's `jni.h` declares the table members
   without `JNICALL`; confirmed by disassembly: `CheckJNI` entries read
   `rcx`/`rdx`/`r8`). An ELF library therefore gets shadow tables: a shadow
   `JNIEnv`/`JavaVM` is `{System V table, real pointer}`; generic adapters
   move up to six integer arguments to the Windows registers and call the
   real entry; functions with floating-point arguments, `RegisterNatives`,
   `GetJavaVM`, the invoke interface and the variadic/`va_list`
   `Call*Method`/`NewObject` forms (arguments read from the System V va_list
   by the method's parameter kinds, then the `A` forms) are specific.
   Every entry point ART calls (`Java_*` found by `dlsym`, `JNI_OnLoad`,
   methods given to `RegisterNatives`) is reached through a thunk that swaps
   the real `JNIEnv`/`JavaVM` for its shadow.
   A `@CriticalNative` method gets neither `JNIEnv` nor class: its first argument may be a
   number, so the thunk replaces it only when it is this thread's real `JNIEnv` (check `ndk_critical`).
4. **Thread pointer.** NDK code reads the stack-protector canary at
   `%fs:0x28` (bionic's TLS slot). Windows x64 has no settable FS base, so the
   loader rewrites each such instruction in the library's executable
   segments, before they become executable, to the same instruction on a
   RIP-relative canary next to the image (same length, NOP padded). Other
   FS-relative absolute accesses (bionic's thread pointer at `%fs:0`) are
   counted and reported in the load log (`fs_other`); they are not rewritten
   yet (the original-bionic research measured their forms). With the
   original libc.so (below), every `%fs` access of every library is
   rewritten to a TEB slot through `%gs`, and an app library's ELF TLS
   (PT_TLS) is a dynamic TLS module of libc ("Native gaps" below); the
   subset refuses PT_TLS.
5. **Isolation.** Nothing changes at the boundary: the code runs in the app's
   AppContainer process with its ACLs; files resolve through the guest
   mounts; no new capability.

## Acceptance (first)

The resource fixture gains `libfixturenative.so`, built with the official
NDK (x86_64), loaded by `System.loadLibrary("fixturenative")`. Its JNI method
starts two pthreads that each fill an anonymous `mmap` region and write a file
in the app's files directory, joins them, reads the files back and returns a
checksum string; the app writes it to `native.txt`; the product run requires
the exact value on every run. Later: real apps' libraries (the priority list).

## Thread exit and FORTIFY (run 47729720749, 7 December 2026)

For real apps' libraries (KeePassDroid's argon2 and AES-KDF threads end
through `pthread_exit`): `pthread_exit`, pthread key destructors and
`__cxa_thread_atexit_impl` destructors run at thread exit in bionic's order
(a fiber-local slot callback, so Java threads that set a keyed value are
covered too); `pthread_self` equals the `pthread_t` from `pthread_create`.
The `__*_chk` entry points check the compiler-known destination size and
stop the process with `ANDRODOS_APP_NATIVE FORTIFY: ...` on overflow, as
bionic does. The fixture requires `exit=7 dtor=5 self=1` in every run
(`docs/validation/windows-ndk-thread-exit-fortify-2026-12-07.json`).

## Original bionic (research, 7 December 2026)

Measured on the official Android 16 x86_64 image: the hand-written subset
covers about 12% of libc's public API and none of libm. libm.so has no
syscalls and no TLS and fits the loader as it is, so it comes first: built
from AOSP source (BSD), staged as `/system/lib64/libm.so`, and loaded for
any library that needs libm (the subset remains the fallback). The original
libc.so (237 syscall numbers, about 1,000 %fs accesses, the linker's private
setup) is a time-boxed proof of concept next.

**libm done** (run 47725813820 at dbc4ac2, Windows 2022 and 2025,
`docs/validation/windows-original-libm-2026-12-07.json`):
`scripts/bionic-libm-build.py` builds libm.so from the pinned AOSP sources
(`art/framework/bionic-libm-inputs.lock.json`, NDK 30.0.16248370, output
hash pinned); `scripts/bionic-libm-compare.py` runs 896,736 cases over all
285 exported functions under Google's own linker64 and libc.so, once with
Google's libm.so (CI only, never shipped) and once with ours: bit-identical
in round-to-nearest (values and flags); 819 directed-rounding differences,
each listed with a ULP bound. The engine stages it as
`/system/lib64/libm.so` (pinned hash); the fixture's `libfixturemath.so`
must return Google's exact bits for 26 functions in every product run.

**libz done** (run 47763941940 at 731cb5f, Windows 2022 and 2025,
`docs/validation/windows-original-libz-2026-12-07.json`):
`scripts/bionic-libz-build.py` builds Android's own zlib (`external/zlib`,
Chromium's fork, 1.3.0.1-motley) from the pinned AOSP sources
(`art/framework/bionic-libz-inputs.lock.json`: tree hashes, the same NDK,
output hash pinned) with the flags of its `Android.bp` for the shared `libz`
on android_x86_64 (SSSE3 adler32, SSE4.2/PCLMUL crc32 chosen at run time,
`afdo: true` without a profile, Soong's future API target); its exports (92,
no version node), imports and DT_NEEDED equal Google's libz.so.
`scripts/bionic-libz-compare.py` runs `tests/bionic/libz-compare.c` (14,874
result lines: checksums, deflate at every level, strategy, wrapper and
memLevel over text, random, zeros and a 1 MB mix, inflate of every output,
streaming flushes, dictionaries, damaged streams, gzip files) under Google's
linker64 and libc.so with Google's libz.so (CI only, never shipped) and
with ours: identical. The engine stages it as `/system/lib64/libz.so`
(pinned hash); the loader loads `libz.so` only from there (no subset: if
it is not staged the load fails naming it), and a library that needs an
Android system library AndroDos does not implement yet (`libandroid.so`,
`libjnigraphics.so`, `libEGL.so`, `libGLESv2.so`, `libOpenSLES.so`,
`libmediandk.so`, ...) fails to load naming it instead of binding stubs.
The fixture's `libfixturezlib.so` must return Google's exact result in every
product run.

## FS base on Windows (measured, 7 December 2026)

Branch `ccr-c55602af-jrd5ji-research-fsbase` (probe archived in `tools/research/fsbase/`), run 47718794297, Windows 2022
(Intel) and 2025 (AMD), normal and in an AppContainer: the CPU and Windows
report FSGSBASE; `wrfsbase`/`rdfsbase` work in user mode and `%fs:0`/`%fs:0x28`
read what was written; but every real context switch resets the FS base to
0 (never to another thread's value, so a lost base always faults at a low
address). A vectored handler that restores the base and retries the
instruction kept every read correct (0 wrong values in billions of checks),
at about 1.3 us (2022) to 2.6 us (2025) per restore. Plan for original
bionic: rewrite `%fs` accesses at load time (all measured forms are
rewritable to TEB slots through `%gs`; zero runtime cost, no reliance on
undocumented behaviour), with the restoring handler only as a safety net.

## Original libc.so (proof of concept, 8 December 2026)

Branch `ccr-c55602af-jrd5ji-bionic-libc`. The original bionic `libc.so` and
`libdl.so`, built from AOSP source, run app native code on Windows inside the
app's AppContainer process. (Since the native gaps, 9 December 2026, the
original is the default and the subset the fallback: "Default C library"
below. What follows describes the proof of concept.) The hand-written subset stayed the default;
`ANDRODOS_BIONIC_LIBC=original` selects the original (forwarded by the
engine to app processes with the resource JNI, the fixture's runs and
`run-app`, exact values `original` and `subset` only). Every app
process logs its choice once: `ANDRODOS_BIONIC_LIBC=original reason=requested`,
`ANDRODOS_BIONIC_LIBC=subset reason=default` (or `reason=unrecognized-value`);
a request for the original when `/system/lib64/libc.so`, `libdl.so` or
`ld-android.so` is not staged fails the load naming the file (no silent
fallback). The fixture's product runs use the original; real apps keep the
subset (see "Real apps" below).

Windows evidence (73c8718, the last code change, both windows-2022 and
windows-2025): the full gate with all nine probes, run 48113886704, passes
(before it, run 48102769562 at f09db9c); in each of its nine
product runs of the fixture (three plain, three self-check-fail, three
device-lost) every native library loads over the original libc.so and the C
library suite equals Google's result; KeePassDroid, Markor and MetroVault
pass over the subset. The fast-lane probe, run 48113877984 at 73c8718 (loader and
runtime outside ART), passes normally, under full page heap and with the
relative files directory the engine gives apps. Recorded in
`docs/validation/windows-original-libc-2026-12-08.json`.

### Build (`scripts/bionic-libc-build.py`)

Pinned in `art/framework/bionic-libc-inputs.lock.json`: tree hashes of
`bionic/libc`, `bionic/libdl`, `bionic/libstdc++`, `external/scudo`,
`external/gwp_asan`, `external/llvm-libc`, `system/core` (libcutils headers,
the property info parser), `system/logging` (liblog headers) and the 30
`external/rust/android-crates-io` crates of bionic's ICU4X wrapper; single
files for the Android.bp files, `ld_android.cpp`, `fs_config_generator.py`,
the release-flag declaration `select()` reads, and the Soong flag sources;
the NDK (30.0.16248370, as libm and libz) and the Rust toolchain
(1.83.0, Soong's `RustDefaultVersion`; commit 90b35a6, the same as Google's
`libc.so` `.comment`); the three outputs by SHA-256 and size.

Nothing is hand-picked: the script parses every Android.bp (with `select()`
on release flags, evaluated at the pinned declaration's default; no android-16
release configuration overrides it), resolves `libc` (shared) and its
`whole_static_libs` closure (26 modules, one of them the Rust
`libicu4x_bionic`, plus the prebuilt `libunwind-exported`) for the android_x86_64 platform
APEX variant the way Soong layers properties, and compiles each source with
Soong's flag composition (`cc/builder.go`: global common, C/C++/assembler,
local, system-include and no-override flags; `cc/compiler.go`:
`-nostdlibinc`, `-D__ANDROID_APEX__`, `-DANDROID_STRICT` outside `external/`;
the libraries' own exported include directories; whole-static re-exports),
with relative `__FILE__` paths as Soong has them. Generated sources come from
bionic's own generators (`gensyscalls.py`, `generate-version-script.py`,
`fs_config_generator.py aidarray`). The Rust crates are compiled with rustc as
Soong's `rust/` rules do (GlobalRustFlags, device and x86_64 flags,
editions, features, cfgs; proc macros for the host).

Substitutions, recorded in report.json: the NDK's clang 21 instead of the
platform clang 20 (one newer warning, `-Wunterminated-string-initialization`,
is not an error); the NDK's compiler-rt builtins; `libunwind-exported` (a
platform clang prebuilt of LLVM libunwind with default visibility) is the
NDK's `libunwind.a` with its hidden symbols set to default visibility
(`llvm-objcopy --set-symbols-visibility`) under the platform's archive name
(deviceGlobalLdflags hide an archive called `libunwind.a`); the upstream Rust
1.83.0 standard library for x86_64-linux-android instead of Android's own
prebuilt (it brings Rust's backtrace printer for panics: libc.so is 1,513,488
bytes against Google's 1,145,648, also because ours keeps a larger symbol
table); no debug information.

`ld-android.so` from AOSP is only a stub the linker shadows; libc.so and
libdl.so link against it as on Android. What runs instead is the AndroDos
loader glue `art/windows/bionic/androdos_ld.cpp`, compiled by the same script
against the same bionic private headers (libc_bionic's include directories
and flags, hidden visibility, no stack protector, no FORTIFY) and linked with
no dependency: its view of `libc_shared_globals`, `StaticTlsLayout`,
`bionic_tcb`, `bionic_tls` and `pthread_internal_t` is libc's own by
construction.

Against Google's prebuilt (`scripts/bionic-libc-compare.py`, CI only, never
shipped): libc.so's 1,471 exports are the same names with the same version
nodes (LIBC ... LIBC_V, LIBC_36, LIBC_37, LIBC_PRIVATE, LIBC_PLATFORM,
LIBC_DEPRECATED) and the same symbol types (2 IFUNC: memset, __memset_chk);
its 13 imports (`__loader_*` from ld-android.so, `dl*` and
`android_dlopen_ext` from libdl.so, the weak `__scudo_default_options`) and
DT_NEEDED (`ld-android.so`, `libdl.so`) are the same; so are libdl.so's
exports, imports and DT_NEEDED. The PT_TLS block is the same 8 bytes
(gwp_asan's `ThreadLocalPackedVariables`), with the same single
`R_X86_64_TPOFF64`; the syscall and `%fs` site counts match (below).

### `%fs` to TEB rewrite at load time

bionic reaches its thread through `%fs:0` (`__get_tls()`), the compiler reads
the stack canary at `%fs:0x28`, and libc.so's own initial-exec TLS is read
through `%fs:(reg)` with a TPOFF from the GOT. Windows x64 keeps no FS base
across context switches (measured above), so in original mode the loader
rewrites every such instruction of every ELF library before its pages become
executable:

| Form | Rewrite | libc.so | Google's libc.so (same forms) |
|---|---|---|---|
| `%fs:0x0` absolute (`mov %fs:0,%reg`) | `0x64`→`0x65` and the displacement → `TEB.TlsSlots[tp_slot]`: the thread's bionic TCB (same length) | 119 | 119 |
| `%fs:0x28` absolute (the canary; `mov/sub/xor/cmp`) | the same operation RIP-relative on the library's canary (prefix and SIB removed, two NOPs in front: same length) | 865 | 867 |
| `%fs:(reg)`, `%fs:disp8(reg)` (initial-exec TLS: `mov`, `and`, `andb`) | `0x64`→`0x65`; libc.so's TPOFF64 resolves to the TEB offset of a second TLS slot that holds its 8-byte block (initialized from `.tdata` in every thread) | 29 | 29 |
| other absolute `%fs:disp`, `moffs`, `%fs` on no memory operand | counted (`fs_unrewritten`), never found in code | 0 | 0 |

Sites are found by decoding instructions, not by byte patterns:
`art/windows/java/x86_decode.hpp` (a table-driven x86-64 length decoder:
legacy prefixes, REX, VEX, EVEX, 0F/0F38/0F3A maps, ModRM/SIB/displacement,
immediates, direct branch targets) and `elf_rewrite.hpp` (linear decoding of
the executable sections inside the executable segments, or of the segments
when a file has no usable section headers, resynchronized at every function
start from `.eh_frame_hdr`'s FDEs; branch targets collected first). The
section limit matters for gold-linked app libraries, which put `.rodata` and
`.eh_frame` in the R+X segment: decoded as code, KeePassDroid's
`libfinal-key.so` and `libargon2.so` showed 45 and 14 spurious `%fs` "sites"
(experiment run 48102793818); limited to `.text` and `.plt` they decode with
no undecodable byte and their 34 and 44 canary sites are exactly objdump's. Coverage is proven in
CI by `scripts/bionic-rewrite-coverage.py`, which compiles the same headers
for Linux (`tests/bionic/x86-decode-check.cpp`) and compares with
llvm-objdump: inside every FDE range the instruction starts are exactly
objdump's (216,477 instructions of libc.so; also 180,686 of libc++_shared.so,
36,566 of libm.so, 16,729 of libz.so checked locally), and the `%fs` and
`syscall` instruction sets are exactly objdump's. Per library, the load log
gives `fs_tp`, `fs_canary`, `fs_tls`, `fs_unrewritten` (required 0).

The TEB slots are two `TlsAlloc` indices below 64 (TEB.TlsSlots, read as
`%gs:0x1480+8*i`; ART keeps slot 63). A vectored handler is only the safety
net: an access violation at an instruction with a `%fs` prefix inside
rewritten code sets the FS base to the thread's TCB (`wrfsbase`, when the CPU
and Windows report FSGSBASE) and retries; each restore is counted and logged
as `ANDRODOS_BIONIC_FS_RESTORE`, and the product run and the probe require
none.

### System calls (`art/windows/java/bionic_runtime.cpp`, C++)

Each `syscall` instruction (230 in libc.so, all in the patchable form) is
replaced by a 5-byte jump into a stub next to the library: the instructions
the jump displaced (`mov $N,%eax`, or `mov 8(%rsp),%r9` in `syscall()`),
then the red zone skipped, the resume address in r11, a call of
`adr_bionic_syscall_entry`, which saves what Linux preserves and the Windows
convention does not (rdx, r8-r10, xmm0-5) and calls the dispatcher with the
System V registers. A site the plan cannot patch (a branch target in the
window, a RIP-relative or branch instruction to move) would become `ud2`
(`syscall_traps`, required 0), never a jump into the NT kernel with a Linux
number. Results are `-errno` in rax, as from the kernel.

Implemented over Windows, inside the app process, in the same guest file
system as libcore and the subset (`guest_system_mount.hpp`: the runtime
directory as `/`, with `/system`, `/data`, `/storage/emulated/0` and the
i18n/tzdata modules mounted over it; a name relative to the working
directory `/`, an 8.3 short name or `..` never reaches another host
directory, Windows ACLs decide inside; merged at a0216a3, 9 December:
`readlink` of `/proc/self/fd/N` gives the open file's guest path, pipes,
sockets and anonymous inodes as Linux names them, and `/proc/self/cwd` and
`root` are `/`, so the original libc.so's `realpath` works; the libc's
`environ` is the app's Android environment, `guest_environment.hpp`, never
the Windows process block): an owned descriptor table
with Linux numbering (lowest free number, standard streams 0-2, no Windows
handle exposed); anonymous memory as reservations committed on demand,
top-down (the low 4 GiB stay ART's), with `MAP_FIXED` inside its own
mappings, partial `munmap`, `mprotect` committing reserved pages and
`MADV_DONTNEED` zeroing; futexes over `WaitOnAddress` (private, bitset,
relative and absolute timeouts, `FUTEX_CLOCK_REALTIME`); threads through
`clone` (only the thread form `CLONE_VM|FS|FILES|SIGHAND|THREAD`): a Windows
thread enters bionic's own stack (the TEB's stack bounds set to bionic's
mapping, as fibers do) at the instruction after the syscall with rax 0, and
leaves it on `exit` for its own Windows stack before it clears the child tid
(`CLONE_CHILD_CLEARTID`, honouring `set_tid_address`) and before a deferred
`munmap` of the stack it ran on (`_exit_with_stack_teardown`); time (realtime,
monotonic, process and thread CPU time, high-resolution sleeps); signals
(`rt_sigaction`, `rt_sigprocmask`, `sigaltstack`, delivery to handlers of
synchronous faults and of signals a thread sends itself, `rt_sigreturn`; a
signal with the default action of ending the process ends it with 128+N,
logged, as `abort()`); sockets, readiness, record locks and devices ("Native
gaps" below); `getrandom` (RtlGenRandom). Everything else returns `-ENOSYS` and is
logged with its number and name (`ANDRODOS_BIONIC_SYSCALL_UNIMPLEMENTED nr=...
name=...`); an implemented call given an option it refuses answers as a kernel
without it would and is logged (`ANDRODOS_BIONIC_SYSCALL_OPTION`). Of the 237
numbers libc.so uses, 146 are handled (including those that refuse with
-EPERM by design), 91 return -ENOSYS (before the native gaps: 100 and 137;
before the NDK apps round: 125 and 112; before M3 round 4: 141 and 96).

The table (generated from the dispatcher; "logged" means each call is
reported on standard error with its number and name):

| Number | Name | Status | Notes |
|---|---|---|---|
| 0 | read | implemented | owned descriptors; fd 0 reads end of file |
| 1 | write | implemented | owned descriptors; fd 1, 2 to the process standard error |
| 3 | close | implemented |  |
| 5 | fstat | implemented | Windows file information; fd 0-2 as character devices |
| 8 | lseek | implemented | directories: rewind only |
| 9 | mmap | implemented | anonymous: reserve, commit, MAP_FIXED(_NOREPLACE) inside own mappings and over the pages of a loaded library (packed with UPX: Anker soundcore; `samples/native/own_pages.h`), top-down; files: views at any page-aligned offset, pages past the end of the file raise SIGBUS; MAP_FIXED of a file gives a copy of its pages (a shared writable one is refused, logged) |
| 10 | mprotect | implemented | commits reserved pages on demand |
| 11 | munmap | implemented | partial: decommit; whole: release; own stack: after the thread left it |
| 12 | brk | -ENOSYS (logged) |  |
| 13 | rt_sigaction | implemented | handlers recorded; synchronous faults in ELF code and self-directed signals delivered (see "Signals"); SIGPIPE starts ignored as in an app process |
| 14 | rt_sigprocmask | implemented | per-thread mask; unblocking delivers pending self-directed signals as the call ends |
| 15 | rt_sigreturn | implemented | restores the full ucontext (registers, FXSAVE state, mask) of a delivered fault frame |
| 16 | ioctl | implemented | FIONBIO, FIONREAD (files, pipes, sockets); TCGETS gives ENOTTY; others ENOTTY (logged) |
| 17 | pread64 | implemented | position kept |
| 18 | pwrite64 | implemented | position kept |
| 19 | readv | implemented |  |
| 20 | writev | implemented |  |
| 24 | sched_yield | implemented | SwitchToThread |
| 25 | mremap | implemented | anonymous mappings: shrink in place, grow with MREMAP_MAYMOVE (pages and protections moved); MREMAP_FIXED, MREMAP_DONTUNMAP and file mappings -EINVAL (logged) |
| 26 | msync | implemented | returns 0 (views are written back by the cache) |
| 27 | mincore | -ENOSYS (logged) |  |
| 28 | madvise | implemented | DONTNEED zeroes private pages; hints accepted; others EINVAL (logged) |
| 29 | shmget | -ENOSYS (logged) |  |
| 30 | shmat | -ENOSYS (logged) |  |
| 31 | shmctl | -ENOSYS (logged) |  |
| 32 | dup | implemented | shares the open file (offset) |
| 35 | nanosleep | implemented | high-resolution waitable timer |
| 36 | getitimer | -ENOSYS (logged) |  |
| 38 | setitimer | -ENOSYS (logged) |  |
| 39 | getpid | implemented |  |
| 40 | sendfile | -ENOSYS (logged) |  |
| 41 | socket | implemented | AF_INET/AF_INET6 TCP and UDP over Winsock (non-blocking underneath); AF_UNIX in process; other families -EAFNOSUPPORT, raw/other types -EPROTONOSUPPORT (logged) |
| 42 | connect | implemented | blocking and non-blocking (EINPROGRESS, then the outcome, EALREADY, EISCONN as Linux); AF_UNIX to in-process names and /dev/socket/dnsproxyd (the netd DNS proxy) |
| 44 | sendto | implemented | with or without an address; MSG_DONTWAIT, MSG_NOSIGNAL (else SIGPIPE on EPIPE) |
| 45 | recvfrom | implemented | sender address; MSG_PEEK, MSG_WAITALL, MSG_DONTWAIT; datagram truncation |
| 46 | sendmsg | implemented | iovec gather; on AF_UNIX SCM_RIGHTS and SCM_CREDENTIALS; other control messages -EINVAL (logged) |
| 47 | recvmsg | implemented | iovec scatter; MSG_TRUNC in msg_flags; on AF_UNIX SCM_RIGHTS (MSG_CTRUNC, MSG_CMSG_CLOEXEC) and, with SO_PASSCRED, SCM_CREDENTIALS |
| 48 | shutdown | implemented | SHUT_RD/WR/RDWR |
| 49 | bind | implemented | ports below 1024 -EACCES (an unprivileged app); AF_UNIX abstract names and paths in process (a path leaves a socket file in the app's data) |
| 50 | listen | implemented | an unbound TCP socket gets an ephemeral port, as Linux |
| 51 | getsockname | implemented | unbound: the wildcard address, as Linux |
| 52 | getpeername | implemented |  |
| 53 | socketpair | implemented | AF_UNIX stream, seqpacket and datagram pairs in process; AF_INET -EOPNOTSUPP |
| 54 | setsockopt | implemented | SOL_SOCKET, IPPROTO_TCP/IP/IPV6 options translated (timeouts, linger, buffers, keepalive, nodelay, TTL, multicast, V6ONLY); others -ENOPROTOOPT (logged) |
| 55 | getsockopt | implemented | as setsockopt, and SO_TYPE, SO_DOMAIN, SO_PROTOCOL, SO_ERROR, SO_ACCEPTCONN, SO_PEERCRED |
| 56 | clone | implemented | threads only (CLONE_VM|FS|FILES|SIGHAND|THREAD): a Windows thread on bionic's stack; fork/vfork-style -ENOSYS (logged) |
| 58 | vfork | -ENOSYS (logged) |  |
| 59 | execve | -ENOSYS (logged) |  |
| 60 | exit | implemented | the calling thread ends (clone children leave their stack first; CLONE_CHILD_CLEARTID) |
| 61 | wait4 | implemented | -ECHILD (no child processes) |
| 62 | kill | implemented | own process: a handled signal goes to the calling thread (SI_USER); default actions as Linux (fatal ones end the process, 128+N, logged) |
| 63 | uname | implemented | Linux 6.6.0-androdos x86_64 |
| 64 | semget | -ENOSYS (logged) |  |
| 66 | semctl | -ENOSYS (logged) |  |
| 67 | shmdt | -ENOSYS (logged) |  |
| 68 | msgget | -ENOSYS (logged) |  |
| 69 | msgsnd | -ENOSYS (logged) |  |
| 70 | msgrcv | -ENOSYS (logged) |  |
| 71 | msgctl | -ENOSYS (logged) |  |
| 72 | fcntl | implemented | F_DUPFD(_CLOEXEC), F_GETFD/SETFD, F_GETFL/SETFL, F_GETLK/SETLK/SETLKW and F_OFD_GETLK/SETLK/SETLKW (Linux semantics in process, mirrored to LockFileEx at 2^62 + offset), F_GETPIPE_SZ/SETPIPE_SZ |
| 73 | flock | implemented | an open file description lock on the whole file (as F_OFD_SETLK/SETLKW); LOCK_NB answers EAGAIN |
| 74 | fsync | implemented | FlushFileBuffers |
| 75 | fdatasync | implemented | FlushFileBuffers |
| 76 | truncate | implemented |  |
| 77 | ftruncate | implemented |  |
| 79 | getcwd | implemented | "/" (an app process's working directory), or what chdir set |
| 80 | chdir | implemented | for native code: a guest directory; Java's user.dir stays "/" |
| 81 | fchdir | implemented | as chdir |
| 91 | fchmod | implemented | the owner write bit as the read-only attribute |
| 93 | fchown | -ENOSYS (logged) |  |
| 95 | umask | implemented |  |
| 96 | gettimeofday | implemented |  |
| 97 | getrlimit | implemented | via prlimit64 |
| 98 | getrusage | implemented | self and thread times |
| 99 | sysinfo | implemented | GlobalMemoryStatusEx |
| 100 | times | -ENOSYS (logged) |  |
| 101 | ptrace | -ENOSYS (logged) |  |
| 102 | getuid | implemented | 10000 (AID_APP_START) |
| 103 | syslog | -ENOSYS (logged) |  |
| 104 | getgid | implemented | 10000 |
| 105 | setuid | refused (-EPERM, logged) | -EPERM (logged) |
| 106 | setgid | refused (-EPERM, logged) | -EPERM (logged) |
| 107 | geteuid | implemented | 10000 |
| 108 | getegid | implemented | 10000 |
| 109 | setpgid | refused (-EPERM, logged) | -EPERM (logged) |
| 110 | getppid | implemented | 1 |
| 112 | setsid | refused (-EPERM, logged) | -EPERM (logged) |
| 113 | setreuid | refused (-EPERM, logged) | -EPERM (logged) |
| 114 | setregid | refused (-EPERM, logged) | -EPERM (logged) |
| 115 | getgroups | implemented | none |
| 116 | setgroups | refused (-EPERM, logged) | -EPERM (logged) |
| 117 | setresuid | refused (-EPERM, logged) | -EPERM (logged) |
| 118 | getresuid | implemented |  |
| 119 | setresgid | refused (-EPERM, logged) | -EPERM (logged) |
| 120 | getresgid | implemented |  |
| 121 | getpgid | implemented | own pid |
| 122 | setfsuid | refused (-EPERM, logged) | -EPERM (logged) |
| 123 | setfsgid | refused (-EPERM, logged) | -EPERM (logged) |
| 124 | getsid | implemented | own pid |
| 125 | capget | -ENOSYS (logged) |  |
| 126 | capset | -ENOSYS (logged) |  |
| 127 | rt_sigpending | implemented | this thread's pending self-directed signals |
| 128 | rt_sigtimedwait | implemented | signals of a POSIX timer, of tgkill by another thread, and the thread's own |
| 129 | rt_sigqueueinfo | -ENOSYS (logged) |  |
| 130 | rt_sigsuspend | implemented | |
| 131 | sigaltstack | implemented | used by SA_ONSTACK delivery; EPERM while on it |
| 135 | personality | -ENOSYS (logged) |  |
| 137 | statfs | implemented | the volume of the path (FileFsFullSizeInformation); f_type ext4 |
| 138 | fstatfs | implemented | as statfs, for the descriptor's handle |
| 140 | getpriority | implemented | nice 0 |
| 141 | setpriority | implemented | -EACCES (logged) |
| 142 | sched_setparam | implemented | priority 0 only |
| 143 | sched_getparam | implemented | 0 |
| 144 | sched_setscheduler | implemented | SCHED_OTHER/0 only; others -EPERM (logged) |
| 145 | sched_getscheduler | implemented | SCHED_OTHER |
| 146 | sched_get_priority_max | implemented |  |
| 147 | sched_get_priority_min | implemented |  |
| 148 | sched_rr_get_interval | -ENOSYS (logged) |  |
| 149 | mlock | implemented | VirtualLock; -ENOMEM past Windows' working set limit |
| 150 | munlock | implemented | VirtualUnlock |
| 151 | mlockall | -ENOSYS (logged) |  |
| 152 | munlockall | -ENOSYS (logged) |  |
| 157 | prctl | implemented | PR_SET_NAME/GET_NAME, PR_GET/SET_DUMPABLE; PR_SET_VMA -EINVAL (logged); others -ENOSYS (logged) |
| 158 | arch_prctl | implemented | ARCH_SET_FS/GET_FS: the thread pointer TEB slot |
| 159 | adjtimex | -ENOSYS (logged) |  |
| 160 | setrlimit | refused (-EPERM, logged) | -EPERM (logged) |
| 161 | chroot | -ENOSYS (logged) |  |
| 162 | sync | -ENOSYS (logged) |  |
| 163 | acct | -ENOSYS (logged) |  |
| 164 | settimeofday | -ENOSYS (logged) |  |
| 165 | mount | -ENOSYS (logged) |  |
| 166 | umount2 | -ENOSYS (logged) |  |
| 167 | swapon | -ENOSYS (logged) |  |
| 168 | swapoff | -ENOSYS (logged) |  |
| 169 | reboot | -ENOSYS (logged) |  |
| 170 | sethostname | -ENOSYS (logged) |  |
| 171 | setdomainname | -ENOSYS (logged) |  |
| 175 | init_module | -ENOSYS (logged) |  |
| 176 | delete_module | -ENOSYS (logged) |  |
| 179 | quotactl | -ENOSYS (logged) |  |
| 186 | gettid | implemented | Windows thread id |
| 187 | readahead | -ENOSYS (logged) |  |
| 188 | setxattr | implemented | -EOPNOTSUPP: the guest file systems keep no extended attributes |
| 189 | lsetxattr | implemented | -EOPNOTSUPP: the guest file systems keep no extended attributes |
| 190 | fsetxattr | implemented | -EOPNOTSUPP: the guest file systems keep no extended attributes |
| 191 | getxattr | implemented | -ENODATA (no attribute) |
| 192 | lgetxattr | implemented | -ENODATA (no attribute) |
| 193 | fgetxattr | implemented | -ENODATA (no attribute) |
| 194 | listxattr | implemented | an empty list (0) |
| 195 | llistxattr | implemented | an empty list (0) |
| 196 | flistxattr | implemented | an empty list (0) |
| 197 | removexattr | implemented | -EOPNOTSUPP: the guest file systems keep no extended attributes |
| 198 | lremovexattr | implemented | -EOPNOTSUPP: the guest file systems keep no extended attributes |
| 199 | fremovexattr | implemented | -EOPNOTSUPP: the guest file systems keep no extended attributes |
| 202 | futex | implemented | WAIT(_BITSET), WAKE(_BITSET), WAKE_OP (M3 round 5), private, absolute/relative, CLOCK_REALTIME; PI and requeue -ENOSYS (logged) |
| 203 | sched_setaffinity | refused (-EPERM, logged) | -EPERM (logged) |
| 204 | sched_getaffinity | implemented | active processors |
| 217 | getdents64 | implemented | FindFirstFile listing with . and .. |
| 218 | set_tid_address | implemented | records the clear-tid address of clone children |
| 220 | semtimedop | -ENOSYS (logged) |  |
| 221 | fadvise64 | -ENOSYS (logged) |  |
| 222 | timer_create | implemented | SIGEV_THREAD (bionic: SIGEV_THREAD_ID) and SIGEV_NONE; SIGEV_SIGNAL for arm64 code, its handler on a thread of its own, else -ENOSYS (logged) |
| 223 | timer_settime | implemented | as timerfd_settime |
| 224 | timer_gettime | implemented |  |
| 225 | timer_getoverrun | implemented |  |
| 226 | timer_delete | implemented |  |
| 227 | clock_settime | -ENOSYS (logged) |  |
| 228 | clock_gettime | implemented | REALTIME, MONOTONIC(_RAW/_COARSE), BOOTTIME, CPU time of the process, of the thread and of another thread (pthread_getcpuclockid) |
| 229 | clock_getres | implemented |  |
| 230 | clock_nanosleep | implemented | relative and TIMER_ABSTIME |
| 231 | exit_group | implemented | the process ends (logged) |
| 233 | epoll_ctl | implemented | ADD/MOD/DEL; regular files -EPERM; EPOLLET, EPOLLONESHOT, EPOLLRDHUP |
| 234 | tgkill | implemented | as tkill |
| 247 | waitid | implemented | -ECHILD |
| 254 | inotify_add_watch | implemented | ReadDirectoryChangesW: CREATE, DELETE, MODIFY, CLOSE_WRITE, MOVED_FROM/TO, DELETE_SELF, MOVE_SELF; no OPEN, ACCESS, CLOSE_NOWRITE, ATTRIB |
| 255 | inotify_rm_watch | implemented | IGNORED |
| 257 | openat | implemented | guest mounts; O_CREAT/EXCL/TRUNC/APPEND/DIRECTORY/CLOEXEC/PATH; /dev/null, /dev/zero, /dev/urandom, /dev/random |
| 258 | mkdirat | implemented |  |
| 259 | mknodat | implemented | FIFOs (a marker file joined to an in-process channel, "M3 round 4") and regular files; device nodes -EPERM (logged) |
| 260 | fchownat | -ENOSYS (logged) |  |
| 262 | newfstatat | implemented | AT_EMPTY_PATH |
| 263 | unlinkat | implemented | AT_REMOVEDIR |
| 265 | linkat | -ENOSYS (logged) |  |
| 266 | symlinkat | -ENOSYS (logged) |  |
| 267 | readlinkat | implemented | no symbolic links: -EINVAL for existing paths |
| 268 | fchmodat | implemented | as fchmod |
| 269 | faccessat | implemented | existence, W_OK against read-only |
| 270 | pselect6 | implemented | pipes, sockets, eventfds, files; the temporary signal mask |
| 271 | ppoll | implemented | every descriptor kind (one readiness engine; Winsock sockets through WSAPoll), timeouts, the temporary signal mask |
| 272 | unshare | -ENOSYS (logged) |  |
| 275 | splice | -ENOSYS (logged) |  |
| 276 | tee | -ENOSYS (logged) |  |
| 277 | sync_file_range | -ENOSYS (logged) |  |
| 278 | vmsplice | -ENOSYS (logged) |  |
| 280 | utimensat | -ENOSYS (logged) |  |
| 281 | epoll_pwait | implemented | level- and edge-triggered, one-shot, the temporary signal mask |
| 283 | timerfd_create | implemented | REALTIME, MONOTONIC, BOOTTIME (and _ALARM); TFD_NONBLOCK, TFD_CLOEXEC |
| 285 | fallocate | implemented | mode 0 (extends the size) and FALLOC_FL_KEEP_SIZE (NTFS allocation); other modes -EOPNOTSUPP |
| 286 | timerfd_settime | implemented | relative and TFD_TIMER_ABSTIME, periodic; expirations counted from the clock |
| 287 | timerfd_gettime | implemented |  |
| 288 | accept4 | implemented | SOCK_NONBLOCK, SOCK_CLOEXEC |
| 289 | signalfd4 | -ENOSYS (logged) |  |
| 290 | eventfd2 | implemented | counter and EFD_SEMAPHORE modes, EFD_NONBLOCK, EFD_CLOEXEC |
| 291 | epoll_create1 | implemented | EPOLL_CLOEXEC |
| 292 | dup3 | implemented |  |
| 293 | pipe2 | implemented | an in-process channel (64 KiB, F_SETPIPE_SZ): readiness, O_NONBLOCK, atomic writes up to PIPE_BUF, EPIPE/SIGPIPE |
| 294 | inotify_init1 | implemented | `bionic_inotify.inc` |
| 295 | preadv | implemented |  |
| 296 | pwritev | implemented |  |
| 297 | rt_tgsigqueueinfo | implemented | as tgkill |
| 299 | recvmmsg | implemented | MSG_WAITFORONE; a timeout -EINVAL (logged) |
| 302 | prlimit64 | implemented | reads (stack 8 MiB, files 32768, ...); setting -EPERM (logged) |
| 305 | clock_adjtime | -ENOSYS (logged) |  |
| 306 | syncfs | -ENOSYS (logged) |  |
| 307 | sendmmsg | implemented |  |
| 308 | setns | -ENOSYS (logged) |  |
| 309 | getcpu | implemented | GetCurrentProcessorNumber |
| 310 | process_vm_readv | -ENOSYS (logged) |  |
| 311 | process_vm_writev | -ENOSYS (logged) |  |
| 314 | sched_setattr | -ENOSYS (logged) |  |
| 315 | sched_getattr | -ENOSYS (logged) |  |
| 316 | renameat2 | implemented | flags 0 and RENAME_NOREPLACE |
| 318 | getrandom | implemented | rand_s (RtlGenRandom) |
| 319 | memfd_create | implemented | a delete-on-close file; no seals and no huge pages (EINVAL) |
| 321 | bpf | -ENOSYS (logged) |  |
| 325 | mlock2 | -ENOSYS (logged) |  |
| 326 | copy_file_range | -ENOSYS (logged) |  |
| 327 | preadv2 | -ENOSYS (logged) |  |
| 328 | pwritev2 | -ENOSYS (logged) |  |
| 332 | statx | -ENOSYS (logged) |  |
| 424 | pidfd_send_signal | -ENOSYS (logged) |  |
| 434 | pidfd_open | -ENOSYS (logged) |  |
| 436 | close_range | -ENOSYS (logged) |  |
| 438 | pidfd_getfd | -ENOSYS (logged) |  |
| 440 | process_madvise | -ENOSYS (logged) |  |
| 441 | epoll_pwait2 | implemented | as epoll_pwait, with a timespec |
| 462 | mseal | -ENOSYS (logged) |  |

Implemented numbers libc.so does not use itself: 7 poll, 22 pipe, 23 select,
43 accept, 200 tkill, 213 epoll_create, 232 epoll_wait, 284 eventfd,
439 faccessat2

### Initialization (the loader's part)

What bionic's linker does for a process whose executable has no PT_TLS
(`linker_main.cpp`, `linker_tls.cpp`, `__libc_init_main_thread.cpp`), the
AndroDos loader and glue do when the first library needs libc.so: load the
glue as `ld-android.so` and call `androdos_bionic_init` with the host table
(memory, the thread pointer slot, dlopen and friends, progname
`/system/bin/app_process64` so libc does not start GWP-ASan, as for an app
process before the zygote decides, the app's environment: an Android 16
app process's, the same table Java's `System.getenv` reads, from
`guest_environment.cpp` (merged at a0216a3, 9 December; it held only
`ANDROID_DATA`, `ANDROID_ROOT` and a short `PATH` before), 16 random bytes); it fills `libc_shared_globals`
(auxv: AT_PAGESZ, AT_RANDOM, AT_SECURE 0, AT_UID/GID 10000, AT_PLATFORM,
AT_EXECFN, no AT_SYSINFO_EHDR so time calls are system calls; the static TLS
layout: bionic_tcb then bionic_tls). Each thread that enters ELF code without
libc's `pthread_create` (the loading thread, Java threads through the JNI
entry thunks) gets its static TLS block and `pthread_internal_t`, initialized
as `__init_tcb`, `__init_tcb_dtv`, `__init_tcb_stack_guard` and
`__init_bionic_tls_ptrs` do; the first is libc's main thread
(`__libc_init_common` adds it to the thread list). Then libdl.so and libc.so
load; their relocations include libc's TPOFF64 (a TEB slot offset) and IFUNC
memset, whose resolvers run once the code is rewritten and executable;
`__libc_preinit` runs from libc's `.init_array` first. libdl's `__loader_*`
calls reach the ELF loader: dlopen of the app's libraries (by name from the
caller's directory, by guest path) and of the original system libraries,
dlsym (handle and its dependencies breadth-first, RTLD_DEFAULT, RTLD_NEXT),
dladdr, dlerror; libraries never unload. Symbol lookup for a library is
breadth-first over its dependencies (bionic's local group), then itself;
liblog stays the subset's.

### Evidence

- Linux, every CI run (`scripts/bionic-libc-compare.py`): the fixture's C
  library suite `samples/art-resource/jni/fixturelibc.c` (stdio formatting and
  scanning, memory and file streams; strings, `strerror`/`strsignal`;
  C.UTF-8 with Hebrew, Greek, CJK and emoji through bionic's ICU4X tables;
  4,000-block malloc/realloc/calloc/aligned stress; pthread create/join,
  mutexes, condition variables, keys with destructors, once, barriers,
  semaphores, rwlocks, recursive and error-checking mutexes, timed waits,
  detached threads, thread names; clocks, sleeps, gmtime/timegm/strftime/
  strptime; files in app storage: open/read/write/pread/pwrite/lseek/fstat/
  dup/rename/truncate/readdir/append/pipe/rmdir; qsort/bsearch; strtod/
  strtof/strtold/strtol families; getrandom, arc4random, environment, dlsym,
  dladdr) gives the same full text (342 lines) under Google's linker64 with
  Google's libc.so and with ours, and its result line equals `FIXTURE_LIBC`
  in `scripts/framework-windows-tests.py`.
- Windows, every product run of the fixture (three runs, and the
  self-check-fail and device-lost variants): `ANDRODOS_BIONIC_LIBC=original`,
  libc.so loaded with `fs_unrewritten=0 syscall_traps=0 stubbed=0`, every
  library of the fixture (native, math over the original libm, zlib, C++ over
  libc++_shared, libc) loaded over the original libc with no stub and its
  existing exact result, no FS base restore, and `native-libc.txt` equal to
  `FIXTURE_LIBC`.
  Run 48113886704 (73c8718; also 48102769562 at f09db9c), windows-2022 and windows-2025: all nine product
  runs on each host meet this; 11 libraries loaded over the original libc in
  each (ld-android.so glue, libdl, libc, libm, libz, libc++_shared and the
  fixture's five), `fs_unrewritten=0 syscall_traps=0 stubbed=0` everywhere,
  0 FS base restores. The only system call the layer did not implement was
  `socket` (nr 41, once per run: libc's async-safe logging tries
  `/dev/socket/logdw`; it gets -ENOSYS and the message goes to stderr), and
  the only refused option `prctl(PR_SET_VMA)` (3 per run: scudo and
  gwp_asan naming anonymous mappings, -EINVAL as on kernels without
  CONFIG_ANON_VMA_NAME).
- Windows probe (`.github/workflows/bionic-libc-windows.yml`,
  `scripts/bionic-libc-probe.py`, run 48113877984 at 73c8718): the loader
  and the runtime outside ART run the suite on the main thread and on a
  second Windows thread, normally, under full page heap, and with a
  relative files directory, and require Google's result.
- Two defects the full gate found and fixed on the way: libc passes
  `AT_FDCWD` in a 32-bit register (the 64-bit argument is `0xffffff9c`), so
  descriptors and `dirfd` are now read as ints; and the engine gives apps a
  host-relative files directory (`ANDROID_DATA=../first`), so relative names
  stay relative as libcore's files and the subset's `open()` treat them
  (drive letters, streams and UNC/device prefixes are refused). Log lines are
  written with one `WriteFile` so Java's `System.err` cannot split them.

bionic's own unit tests (`bionic/tests`) were not run: they need gtest,
libbase and other platform libraries built for the device and an executable
entry the loader does not offer (it loads shared objects); not attempted in
this time box.

### AddressSanitizer

Not available with the project's toolchain: clang-18 compiles the loader and
the runtime with `-fsanitize=address` for `x86_64-w64-windows-gnu`, but the
link needs compiler-rt's ASan runtime for that target
(`libclang_rt.asan_dynamic-x86_64.dll.a`,
`libclang_rt.asan_dynamic_runtime_thunk-x86_64.a` under
`/usr/lib/llvm-18/lib/clang/18/lib/windows/`), which Ubuntu's LLVM packages
do not ship (they carry only the Linux runtimes), and GCC's MinGW has no
libasan for Windows. The probe build tries it every run and records the link
error (`probe.json`). Getting it means building compiler-rt's ASan for MinGW
from source in CI or adopting a MinGW LLVM distribution that ships it; until
then the probe runs under full page heap.

### Real apps

Real apps keep the subset (`ANDRODOS_BIONIC_LIBC` unset; app-windows-run.py
removes it from their environment). `--bionic-libc-experiment`
(workflow input `bionic_libc_experiment`) runs each pinned real app once more
over the original libc.so, reported in the app report and never a gate.

What happened when we tried (experiment run 48113934943 at 73c8718,
windows-2022 and windows-2025): KeePassDroid, the one pinned app with native
code, passes its whole flow over the original libc.so on both hosts (create
a database, wrong password refused, reopen; all three runs):
`libfinal-key.so` and `libargon2.so` load over the original libc with
`fs_canary=34` and `44`, `fs_unrewritten=0`, `stubbed=0`, no FS base restore,
no unimplemented system call; only `prctl(PR_SET_VMA)` is refused. Markor and
MetroVault have no native libraries, so the setting does not reach them;
they pass as well. The first attempt (run 48102793818 at f09db9c) also
passed but showed `fs_unrewritten=45` and `14` in KeePassDroid's libraries:
data in the R+X segment decoded as code (fixed above). On windows-2025 the
same experiment run's regular Markor GPU run crashed once in HWUI's
RenderThread on WARP (`pc=0x100000000`, no ELF code loaded in that process,
the subset not involved); the rerun of that job is recorded in the
validation file. KeePassDroid is not switched in this proof of concept: one
clean pass at the final code is the only evidence, and the general gaps
below (sockets, readiness, locks, signals) still decide for other apps.
Switching it is a one-line change in `app-windows-run.py` for the owner to
decide. (Done with the native gaps: "Default C library" below.)

### What remains

- Sockets, readiness, record locks, signal delivery and ELF TLS: done for
  the original libc ("Native gaps" below), with what remains of each there.
- System calls: `timerfd`, `signalfd`, `mremap`, POSIX timers,
  `utimensat`, `fork`/`exec`, `close_range` (xattrs,
  `statfs`, `flock` and `fallocate`: "NDK apps" below).
- System properties (`/dev/__properties__`) are read-only and only the
  ones of `system_properties.hpp` ("M3 round 5" below); `dladdr` names are sonames; libraries never
  unload. (Java threads: libc knows them, and ends them, since 25 December 2026:
  "Java threads in libc" below.)
- Linker namespaces (`android_create_namespace` and friends stop the process
  naming the call), CFI (`__loader_cfi_fail`).
- ASan (above), and the loader itself is not yet fuzzed.

## Native gaps (9 December 2026)

Branch `ccr-c55602af-jrd5ji-native-gaps`. What real apps' native code needs
from the kernel beyond files and threads (WhatsApp's and banks' networking and
crash reporters, SQLite bundled in native code, thread-local variables), in
the original-libc system call layer (`bionic_runtime.cpp`, C++, inside the
AppContainer) and the loader (`app_native.cpp`); the subset is unchanged.
Evidence: "Native gaps: evidence" below and
`docs/validation/windows-native-gaps-2026-12-09.json`.

### Descriptors

The owned descriptor table holds, besides files and directories: in-process
byte channels (pipes, AF_UNIX connections and pairs, the DNS proxy), Winsock
sockets, eventfd counters, epoll instances and devices (`/dev/null`,
`/dev/zero`, `/dev/urandom`, `/dev/random`). `pipe2` is now an in-process
channel (64 KiB as Linux, `F_GETPIPE_SZ`/`F_SETPIPE_SZ`, writes of at most
PIPE_BUF atomic, `O_NONBLOCK`, EPIPE) instead of a Windows anonymous pipe,
so its readiness is exact. `fstat` reports S_IFIFO, S_IFSOCK, character
devices (1:3, 1:5, 1:9) and anonymous inodes as Linux does.

### Sockets

- AF_INET and AF_INET6, TCP and UDP, are Winsock sockets kept non-blocking
  underneath; a blocking call waits in WSAPoll, honouring SO_RCVTIMEO and
  SO_SNDTIMEO. Calls: socket, connect (EINPROGRESS, then the outcome once,
  EALREADY, EISCONN, as Linux), bind (ports below 1024 refused with EACCES:
  an app has no CAP_NET_BIND_SERVICE), listen (an unbound socket gets an
  ephemeral port), accept/accept4 (SOCK_NONBLOCK, SOCK_CLOEXEC), send,
  sendto, sendmsg, sendmmsg, recv, recvfrom, recvmsg (MSG_TRUNC), recvmmsg,
  shutdown, getsockname (the wildcard address before bind), getpeername,
  getsockopt and setsockopt (SOL_SOCKET, IPPROTO_TCP/IP/IPV6 translated;
  others ENOPROTOOPT, logged), MSG_PEEK, MSG_WAITALL, MSG_DONTWAIT,
  MSG_NOSIGNAL, FIONREAD, FIONBIO. Addresses, option values, poll bits and
  errno values are translated between Linux and Winsock. IPv6 sockets are
  dual stack (IPV6_V6ONLY off), as on Linux. Winsock's end-of-stream POLLHUP
  becomes POLLIN|POLLRDHUP, and POLLHUP only once both directions are shut,
  as Linux reports it.
- AF_UNIX lives in the process (Windows' AF_UNIX has other semantics and no
  path namespace inside an app's AppContainer): socketpair (stream,
  seqpacket and datagram with message boundaries), and bind/listen/connect/
  accept over names registered in the process, SO_PEERCRED. A path leaves a
  small marker file where Linux leaves the socket: stat reports S_IFSOCK,
  open ENXIO, a second bind EADDRINUSE until unlink, and a connect after the
  listener closed ECONNREFUSED; the name is the file's identity, so a rename
  or another spelling reaches the same socket. Names of different types are
  apart, as on Linux. A connect waits while the backlog is full (EAGAIN when
  non-blocking or after SO_SNDTIMEO); SO_RCVTIMEO bounds reads and accept.
  Connecting to a missing path gives
  ENOENT, to a missing abstract name ECONNREFUSED; libc's async-safe log
  (`/dev/socket/logdw`) therefore falls back to standard error as before,
  without the former `socket` -ENOSYS line. No name reaches outside the
  process: another app, or a daemon of Android's in /dev/socket, is not there.
- Descriptors (SCM_RIGHTS) and credentials (SCM_CREDENTIALS, this process's
  only) travel with AF_UNIX data as the kernel moves them: a stream's read
  ends with the piece descriptors came with, a plain read closes them, and
  those nobody received close with the socket.
- Java has the same sockets (`unix_sockets.h`, exported by the VM's module as
  `AndroDosArtVmUnixSockets`): libcore's `Os.socket(AF_UNIX)` and `socketpair`,
  and `LocalSocket`/`LocalServerSocket` (LocalSocketImpl's natives,
  `owned_sockets.cpp`), so Java and native code of one app can connect to each
  other. The two sides keep separate descriptor tables (a regular file of Java's is known to native code by its
  number, 32768 and up: `java_slot`): a descriptor sent
  from Java to native code or back is closed, with MSG_CTRUNC and a log line.
- Network access is the AppContainer's: without the internetClient
  capability Windows refuses the connections and the queries, as for the
  Java path (`owned_sockets.cpp`). Loopback inside the app's own process
  works with and without the capability (the product run's three runs).
- Not yet: other families (AF_NETLINK, which bionic's `getifaddrs` uses,
  AF_PACKET: EAFNOSUPPORT, logged), raw and ICMP sockets, AF_UNIX datagrams to an address,
  IP_PKTINFO-style ancillary data, edge-triggered epoll on Winsock sockets
  only re-arms after the app has seen EAGAIN.

### Name resolution

On Android, bionic's `getaddrinfo`, `gethostbyname` and `gethostbyaddr` ask
netd through `/dev/socket/dnsproxyd`, reached through `libnetd_client.so`'s
`dnsOpenProxy` that libc loads at start-up (`NetdClient.cpp`); netd resolves
for the app's network and refuses apps without network access. AndroDos keeps
bionic's code path unchanged and plays netd's part in process: the loader
gives libc a `libnetd_client.so` (a handle the loader owns) whose only
function is `netdClientInitDnsOpenProxy`; its `dnsOpenProxy` returns a
descriptor connected to the in-process proxy, which speaks netd's
DnsProxyListener protocol (`getaddrinfo`, `gethostbyname`, `gethostbyaddr`;
code 222 and the records, or 401 on failure) and answers with Windows'
resolver (GetAddrInfoW, GetNameInfoW): the same resolver, hosts file and
policy as the Java path's InetAddress, under the same AppContainer rule.
Without internetClient the query fails and the app gets EAI_NODATA (7), as an
app without the INTERNET permission gets from netd. libc's other netd hooks
(socket, connect, accept4, send* for fwmark, netIdForResolv) stay libc's own.
Each query is logged (`ANDRODOS_BIONIC_DNS getaddrinfo family=... result=...`,
without the name).

### Readiness

poll, ppoll, select, pselect6, epoll_create/epoll_create1, epoll_ctl,
epoll_wait/epoll_pwait/epoll_pwait2, eventfd/eventfd2 and pipe/pipe2 share one
readiness engine: in-process objects (channels, counters, AF_UNIX listeners,
epoll instances) are evaluated directly and wake waiters through one
process-wide generation; Winsock sockets are waited for with WSAPoll (in 5 ms
slices when in-process objects are waited for in the same call). Level and
edge triggering (EPOLLET: again on new readiness bits or a new arrival),
EPOLLONESHOT, EPOLLRDHUP, POLLNVAL for closed descriptors, regular files always
ready (EPERM in epoll, as Linux), and the temporary signal mask of ppoll,
pselect6 and epoll_pwait. Timeouts are monotonic.

### Record locks

fcntl F_GETLK/F_SETLK/F_SETLKW (POSIX locks: owned by the process, never
conflicting with its own, all released when any of its descriptors of the
file is closed) and F_OFD_GETLK/F_OFD_SETLK/F_OFD_SETLKW (owned by the open
file description; bionic's fcntl passes them through). Linux semantics are
kept in process: each owner's locks are non-overlapping ranges, split and
merged as the kernel does (upgrade, downgrade, unlock of a middle part,
`l_len` 0 to the end and beyond, SEEK_CUR and SEEK_END, negative lengths,
EBADF for a lock the descriptor's mode does not allow, EINVAL for an OFD
request with `l_pid`). Each owner holds the same ranges as Windows byte-range
locks (LockFileEx) on a handle of its own (ReOpenFile), so owners exclude each
other through Windows, in this process and across processes. Windows locks
are mandatory: they are placed at 2^62 + the Linux offset, where nothing is
read or written, so I/O is never refused because of a lock (Linux locks are
advisory). F_GETLK reports an owner in this process exactly (POSIX: the
process's pid; OFD: -1) and one in another process from a probe lock (the
type, the requested range, pid -1). F_SETLKW waits on unlocks in this process
and polls every 10 ms for other processes. Not yet: deadlock detection
(EDEADLK), F_SETLKW interrupted by signals.

File mappings needed for SQLite's WAL index: MAP_SHARED views at any
page-aligned offset (the view starts at the 64 KiB granularity below), and
pages past the end of the file raise SIGBUS (BUS_ADRERR) as on Linux.

### Signals

Delivery to the app's handlers, as the kernel does it:
- A synchronous fault in ELF code (access violation: SIGSEGV with
  SEGV_MAPERR or SEGV_ACCERR; a page of a file mapping past the end of the
  file: SIGBUS BUS_ADRERR; misalignment: SIGBUS BUS_ADRALN; illegal
  instruction: SIGILL ILL_ILLOPN; privileged instruction or non-canonical
  address: SIGSEGV SI_KERNEL; integer division and overflow: SIGFPE
  FPE_INTDIV; x87 and SSE traps: SIGFPE by MXCSR; int3: SIGTRAP after the
  instruction) whose signal has a handler and is not blocked. The vectored
  handler (the same one as the FS safety net, registered first) records the
  fault and resumes the thread at a trampoline below the frame's place,
  because Windows' exception dispatcher still lives there; the trampoline
  writes the kernel's rt_sigframe (return address `sa_restorer`; ucontext
  with every register, err, trapno, cr2, the FXSAVE state and the mask;
  siginfo with si_code and si_addr), below the red zone or on the
  sigaltstack (SA_ONSTACK), and enters the handler. The handler may leave with
  siglongjmp, or return: bionic's `__restore_rt` calls `rt_sigreturn`, which
  restores the whole ucontext, changes included. sa_mask, SA_NODEFER and
  SA_RESETHAND apply. A stack overflow is delivered only to a SA_ONSTACK
  handler with a sigaltstack.
- Faults outside ELF code (ART's implicit null checks and stack overflow
  checks in managed code, ART's own faults), faults with no handler, and
  blocked synchronous signals go on to the process's other vectored handlers
  unchanged; the registration order is the same as before (the runtime's
  handler first, installed when the first ELF library loads).
- Signals a thread sends itself (raise, `tgkill`/`tkill` to its own thread,
  kill of its own process: SI_TKILL or SI_USER, the pid and uid) are queued
  and delivered as the system call ends, or when `rt_sigprocmask` unblocks
  them; `rt_sigpending` reports them. A broken pipe raises SIGPIPE (not with
  MSG_NOSIGNAL). SIGPIPE starts ignored, as in every Android app process.
- Signals to another thread of the process (`bionic_signals.inc`; Boehm's garbage
  collector in Unity's IL2CPP and Mono stops every thread with one, and waits in
  `sigsuspend`): a wait in a system call ends (a futex as woken; the others with
  EINTR, or from the start with SA_RESTART), translated arm64 code stops between two
  blocks, and x86_64 code is suspended and continued in the handler with every register
  (upper ymm halves and the red zone too). A thread in host code (Java, a driver) takes
  the signal when it comes back; if it waits there without end, it does not. AVX-512
  registers are not kept. Test: `samples/native/stop_threads.h`, in both test apps.
- Not yet: signalfd; the red zone of a function that faulted (not of one that a signal
  stopped)
  function is not kept when the handler returns (Windows' dispatcher has
  written below rsp by then), and AVX state above the FXSAVE area is not part
  of the ucontext.

### ELF TLS in app libraries

The NDK compiles `thread_local`/`__thread` at API 29 and later to ELF TLS: on
x86_64, general dynamic (exported variables) and local dynamic (static ones),
both through `__tls_get_addr` (R_X86_64_DTPMOD64, R_X86_64_DTPOFF64). The
loader gives an app library's PT_TLS segment to the glue
(`androdos_bionic_register_tls`), which registers it as bionic's linker
registers a dlopened library's (a dynamic module: `static_offset` SIZE_MAX,
the next generation, libc's copy of the generation updated, under libc's own
TLS table lock); libc's own `__tls_get_addr` then allocates and initializes
each thread's block on first use and frees it at thread exit, exactly as on
Android. The initial-exec model in an app library (R_X86_64_TPOFF64) is
refused with bionic's message ("TLS symbol ... in dlopened ... using IE access
model"), and R_X86_64_TLSDESC as bionic's x86_64 linker refuses it (bionic
implements TLSDESC on arm64 and riscv64 only; the NDK does not emit it for
x86_64). `dl_iterate_phdr` reports the module ID. The load log gives
`tls_module=N`. Not yet: Java threads that leave do not free their dynamic
TLS blocks (as their bionic TLS, above).

### Process exit

A daemon thread can still be inside the layer (a socket wait, a DNS query)
when the app's window closes and the VM shuts down. The first ELF load pins
the module that holds the loader, the subset and the layer
(GetModuleHandleEx with the PIN flag: the ELF libraries never unload either),
and the layer's process-wide tables are never destroyed, so no static
destructor runs under such a thread. Found by the owner-scripts check of run
48239961768 on windows-2022: the fixture was closed while its native thread
waited in GetAddrInfoW, and the process ended with an access violation at an
unmapped address when the call returned. The probe now also exits the process
while the native-gaps suite runs on another thread and requires status 0.

With the native-gaps checks on their own thread (ca48b27), two threads entered
ELF code at once and exposed an older loader bug: `emit_thunk` re-protected the
thunk page read-write (not executable) to add a thunk while another thread ran
one on it (an execute fault at the thunk; gate 48248959009, windows-2025).
Thunks now live in sections mapped twice, written through a read-write view and
run through a read-execute view that never changes (70ff2e5).

### Native gaps: evidence

The fixture gains two libraries, built with the NDK at API 35:
- `libfixturesys.so` (`samples/art-resource/jni/fixturesys.c`, with Android's
  own SQLite amalgamation from the pinned `external/sqlite`, 3.44.3, compiled
  as an app bundles it): TCP round trips over IPv4 and IPv6 loopback (a
  non-blocking connect, accept4, 256 KiB from a second thread, MSG_PEEK and
  MSG_WAITALL, half-close and POLLRDHUP), UDP datagrams (sender address,
  truncation, a connected socket), a refused connection, numeric
  getaddrinfo, AF_UNIX pairs, abstract names and socket files (backlog,
  timeouts, shutdown), SCM_RIGHTS and SCM_CREDENTIALS; pipes, eventfd,
  poll/ppoll/select timeouts, epoll level/edge/one-shot and a native event
  loop over an eventfd, a pipe and an AF_UNIX socket fed by another thread,
  then a TCP listener, a TCP connection and a pipe in one epoll; POSIX and OFD
  locks (merging, splitting, close semantics, I/O under a lock, errors) and
  two threads contending in F_OFD_SETLKW; SQLite in WAL mode (the -wal and
  -shm files, a reader's snapshot during a commit, two writer threads with
  their own connections, checkpoint, integrity check, reopen); SIGSEGV
  (unmapped, read-only, PROT_NONE), SIGBUS (past the end of a file mapping),
  SIGFPE (division by zero, INT_MIN / -1), SIGILL with SA_SIGINFO, a ucontext
  whose rip dladdr names, siglongjmp out, a handler that returns after moving
  rip past ud2 and changing rbx, SA_RESETHAND, SA_NODEFER, SA_ONSTACK on a
  sigaltstack, raise, pthread_kill and kill to the calling thread, a blocked
  signal delivered on unblock, SIGPIPE and MSG_NOSIGNAL. Each section's
  FNV-1a hash is `FIXTURE_SYS` in `scripts/framework-windows-tests.py`.
- `libfixturetls.so` (`fixturetls.c`): general- and local-dynamic
  thread-local variables (`.tdata` and `.tbss`, a 64-byte aligned one) from
  the calling thread and four threads alive at the same time; its exact text
  is `FIXTURE_TLS`.
- `nativeNet`: getaddrinfo of Android's connectivity check host and an HTTP
  request over TCP from native code.

The references come from Linux: `scripts/bionic-libc-compare.py` runs both
libraries under Google's linker64 with Google's libc.so and with ours (the
real kernel underneath) and requires identical full text equal to the pinned
values (run 48208434320 gave `FIXTURE_SYS`; the source-built libc.so gave the
same text). Windows: the probe (`scripts/bionic-libc-probe.py`, outside ART)
runs both suites normally, under full page heap and with a relative files
directory, each also from a second Windows thread, on windows-2022 and
windows-2025 (run 48209860966: all equal, no unimplemented system call, no
FS base restore). The product run requires `FIXTURE_SYS` and `FIXTURE_TLS`
in every run of the fixture, and the native network check: with the
internetClient capability, `dns=N tcp=HTTP/1.1 204`; without it,
`dns-error=7` (the Java check fails at the lookup in the same run). The
results of the full gate: run 48223668647 at 9369ae3 (all nine probes) passed
on windows-2022 and windows-2025; in all 18 fixture product runs (three
plain, three self-check-fail, three device-lost on each host)
`native-sys.txt` equals `FIXTURE_SYS` and `native-tls.txt` equals
`FIXTURE_TLS`, including the runs without internetClient (loopback inside the
app's process works without the capability); `native-net.txt` is
`dns-error=7` in those runs (the native checks run on their own thread since
ca48b27), where the Java check fails at the lookup
(UnknownHostException), and `dns=1 tcp=HTTP/1.1 204 No Content` with the
capability; no system call was unimplemented, no FS base was restored; the
only refused option is `prctl(PR_SET_VMA)`. Probe run 48223671391 and compiler
run 48223674207 at the same commit passed. At the final code commit 70ff2e5
(after the default switch and the two exit and thunk fixes below): full gate
48257646586, probe 48257650350 and compiler 48257654365 passed on both hosts,
with the same results in all 18 product runs, the real-app gate over the
original libc by default, the subset fallback in the experiment and the
owner-scripts check; details in the validation file.

### Default C library (9 December 2026)

The evidence the proof of concept lacked is there: in run 48223668647
(9369ae3) KeePassDroid, the pinned real app with native code
(`app-probes.lock.json`), passed its whole flow over the original libc.so in
all three runs on windows-2022 and windows-2025 (no unimplemented system
call, no stub, no FS base restore), as it did in run 48113934943; Markor and
MetroVault have no native code. So the original libc.so is now the default
for apps with native code: `ANDRODOS_BIONIC_LIBC` unset selects it (logged
`ANDRODOS_BIONIC_LIBC=original reason=default`); `subset` is the fallback
flag (`reason=requested`); `original` still fails the load when the libraries
are not staged, while the default then runs the subset and says so
(`ANDRODOS_BIONIC_LIBC=subset reason=original-not-staged missing=...`).
Apps without native code never load an ELF library and are not affected. The
real-app gate requires, for an app with native code, the default selection in
every run and every library loaded over the original libc; the workflow input
`bionic_libc_experiment` now runs each app once more over the subset fallback
(reported, never a gate).

## libandroid.so (14 December 2026, merged at ffb7c09)

The M3 app matrix (run 49181225572) stopped four apps at load because their
libraries link `libandroid.so`: FlorisBoard (`libfl_native.so`, which imports
nothing from it), Aves (`libflutter.so`, `libmediakitandroidhelper.so`,
`libmpv.so`), Organic Maps (`liborganicmaps.so`) and Element
(`librealm-jni.so` first, then React Native and MapLibre libraries).
Building the whole original `frameworks/base/native/android` is not feasible
here: it needs libbinder, libgui, libinput, the sensor and thermal services
and a native Looper. So `libandroid.so` is a library this module provides,
in both C library modes: a library that links it loads, its imports from it
bind to the subset below in the System V convention, and every other
libandroid function is the loud stub (`ANDRODOS_APP_NATIVE unimplemented
function called: <name>`), as for any import without an implementation.

| Function | Implementation |
| --- | --- |
| `AAssetManager_fromJava`, `AAssetManager_open`, `AAssetManager_openDir`, `AAssetDir_getNextFileName`, `AAssetDir_rewind`, `AAssetDir_close`, `AAsset_read`, `AAsset_seek`, `AAsset_seek64`, `AAsset_close`, `AAsset_getBuffer`, `AAsset_getLength`, `AAsset_getLength64`, `AAsset_getRemainingLength`, `AAsset_getRemainingLength64`, `AAsset_isAllocated` | The original `native/android/asset_manager.cpp` (frameworks/base 99b01a65, pinned in `art/framework/native-inputs.lock.json`), compiled into the resource module beside the original AssetManager JNI and androidfw it uses; `art/framework/windows/ndk_assets.cpp` hands its functions to the forwarders in `app_native.cpp` (the app's System V JNIEnv is replaced by the real one for `AAssetManager_fromJava`; offsets and lengths are the 64-bit variants, as Android x86_64's `off_t`) |
| `ALooper_forThread` | NULL, as for a thread without a Looper: no AndroDos thread has a native Looper (the Java MessageQueue waits on Windows events, `framework_queue.cpp`); logged once as `ANDRODOS_APP_NATIVE libandroid ALooper_forThread=null` |

`libjnigraphics.so` is provided the same way (Librera's `libdjvu.so`,
`libtiff.so`, `libpdfiumandroid.so` and `libmupdf.so` link it; run 49233299806):
`AndroidBitmap_getInfo`, `AndroidBitmap_lockPixels` and
`AndroidBitmap_unlockPixels`, with the rules of the original
`native/graphics/jni/bitmap.cpp` over hwui's `apex/android_bitmap.cpp`
(formats and alpha flags from the Skia image info, a locked bitmap keeps a
reference until it is unlocked, unlocking notifies the pixel change of a
mutable bitmap, a hardware bitmap has no pixels to lock), implemented in
`ndk_assets.cpp` over the original Bitmap JNI's `GraphicsJNI`. The rest of
libjnigraphics is given since "The rest of the NDK's system libraries" below.

Since the NDK apps step (below, merged at a50a85f) the window functions are
given: ANativeWindow_fromSurface, _acquire, _release, _getWidth, _getHeight,
_getFormat, _setBuffersGeometry, _lock and _unlockAndPost (Organic Maps,
Aves' Flutter and mpv, Element's MapLibre draw into a Surface), over the app
GL layer's windows.

Not given (loud stub when called): `AAsset_openFileDescriptor(64)` (its
descriptor would be the resource module's C runtime one, not one the app's C
library knows), the other `ALooper_*` functions (Flutter's and Realm's message
loops add descriptors to a Looper; both are given since). `AChoreographer_*`,
`AThermal_*`, `APerformanceHint_*`, `AStorageManager_*` and `AHardwareBuffer_*`
are given since "The rest of the NDK's system libraries" below.
`ANativeActivity_*`, `AInputQueue_*`, `AInputEvent_*`, `AKeyEvent_*`,
`AMotionEvent_*`, `AConfiguration_*` and `ASensor*` are given since "Activities
in native code" below. The imports seen in the four apps'
x86_64 libraries: FlorisBoard none; Aves `AAssetManager_fromJava`,
`AAssetManager_open`, `AAsset_close`, `AAsset_getBuffer`, `AAsset_getLength`,
`AAsset_isAllocated`, `AAsset_read`, `ALooper_acquire`, `ALooper_addFd`,
`ALooper_forThread`, `ALooper_pollOnce`, `ALooper_prepare`, `ALooper_release`,
`ALooper_removeFd`, `ALooper_wake`, `ANativeWindow_acquire`, `_fromSurface`,
`_getFormat`, `_getHeight`, `_getWidth`, `_lock`, `_release`,
`_setBuffersGeometry`, `_unlockAndPost`; Organic Maps `ANativeWindow_fromSurface`,
`_release`, `_setBuffersGeometry`; Element `AAssetManager_fromJava`,
`AAssetManager_open`, `AAsset_close`, `AAsset_getBuffer`, `AAsset_getLength`,
`AAsset_getLength64`, `AAsset_read`, `ALooper_acquire`, `ALooper_addFd`,
`ALooper_forThread`, `ALooper_pollOnce`, `ALooper_prepare`, `ALooper_release`,
`ALooper_removeFd`, `ALooper_wake`, `ANativeWindow_fromSurface`,
`ANativeWindow_release`.

## NDK apps: EGL and OpenGL ES, libOpenSLES.so, libstdc++.so (merged at a50a85f)

**Result** (Windows evidence): the matrix's apps missing a system library
went from 8 to 0, and F-Droid apps passing every pass on both hosts from 24
to 30 of 50 (full gate with the matrix 49346088875 and compiler 49346093836
at 1069b70, green on windows-2022 and windows-2025, app-regression
included; earlier runs 49305481314, 49322216182, 49344282023; after the
merge of main 02175c6: 49369399500 and 49369404656 at 729ba05, green, 30 of 50). Organic Maps
(liborganicmaps.so: EGL, GLES and a native thread that attaches to the VM),
Delta Chat, Shattered Pixel Dungeon and Unciv (libGDX over EGL10/GLES20 and
libstdc++.so) pass every pass now. Per app: docs/APP-COMPATIBILITY.md ("M3
NDK apps").

Branch `ccr-c55602af-jrd5ji-ndkapps` (from main at bdda4fb). The M3 app
matrix stopped eight apps on NDK system libraries the engine did not give and
two on android.opengl's JNI (run 49278704350; docs/APP-COMPATIBILITY.md).
Their x86_64 libraries were read from the pinned F-Droid APKs (lib/x86_64
only, by range requests: DT_NEEDED and undefined symbols) before the work:
VLC's libvlc.so links libEGL.so, libGLESv2.so, libandroid.so and
libmediandk.so; Organic Maps libEGL.so and libGLESv2.so; OsmAnd libEGL.so,
libGLESv3.so and libstdc++.so; Shattered Pixel Dungeon, Unciv and Mindustry
(libGDX, Arc) libstdc++.so, and Mindustry libOpenSLES.so; Luanti
libOpenSLES.so, libGLESv1_CM.so and libGLESv2.so and a NativeActivity's
sensors and looper; Element and Delta Chat WebRTC's libEGL.so (Element also
MapLibre's libEGL.so/libGLESv3.so); Aves Flutter's libEGL.so/libGLESv2.so,
mpv's libmediandk.so, libvulkan.so and libOpenSLES.so.

### EGL and OpenGL ES for apps

One layer in the resource module (`art/framework/windows/app_gl.cpp`) serves
both ways apps draw with OpenGL ES:

- **The original GL JNI.** `android_opengl_EGL14.cpp`, `EGL15`, `EGLExt`,
  `GLES10`, `GLES10Ext`, `GLES11`, `GLES11Ext`, `GLES20`, `GLES30`, `GLES31`,
  `GLES31Ext`, `GLES32` and `com_google_android_gles_jni_EGLImpl.cpp` /
  `GLImpl.cpp` (EGL10 and GL10, what GLSurfaceView uses) of frameworks/base
  android-16.0.0_r1, pinned in `art/framework/app-gl-inputs.lock.json`
  (profile `appgl` of framework-native-sources.py), registered with the
  module's other JNI. `art/framework/windows-app-gl-jni.patch` changes only
  what Windows needs: every table entry through MAKE_JNI_NATIVE_METHOD (1194
  natives; made with scripts/jni-table-convert.py, EGLImpl's macro-built
  signatures by hand), the three getters that take `glGetBooleanv`,
  `glGetFloatv` and `glGetIntegerv` as template arguments name
  `ANDRODOS_APP_GL_GETTER(...)` instead, and the two
  `glGetDebugMessageLog*` natives that are declared to return bionic's
  `uint` for a Java `int` return `jint` (the signature checker rejects the
  mismatch; both only throw UnsupportedOperationException). Every JNI table
  matches the natives of the pinned framework's classes (checked with javap
  against android-all 16 before the build: 14 classes, 1194 natives, none
  missing either way). Stand-in headers (`art/framework/windows/appgl`) give
  android_view_Surface_getNativeWindow, SurfaceTexture_getProducer (a
  window over the SurfaceTexture's queue, GPU-HOST.md), and
  egl_get_init_count.
- **libEGL.so, libGLESv1_CM.so, libGLESv2.so, libGLESv3.so for ELF
  libraries.** A library that links one of them loads (both C library modes);
  its imports bind to the layer's System V entry points
  (`AndroDosAppGlSysvSymbol`), and so do dlopen/dlsym of those names and
  eglGetProcAddress, which answers null for a function ANGLE does not have.
  glDebugMessageCallback(KHR) gets the app's System V callback through a
  trampoline; eglDebugMessageControlKHR and eglSetBlobCacheFuncsANDROID take
  System V callbacks ANGLE cannot call and are not offered (logged).
- **The table.** `scripts/app-gl-names.py` reads the original headers
  (frameworks/native/opengl/include, the HWUI profile's pinned copy) and
  writes one slot per function (1182: 157 EGL, 1025 GLES); the JNI units are
  compiled with `app_gl_rename.h`, which makes each call go through its slot.
  A slot starts at a loader: the first call loads ANGLE (the staged copies
  beside the module, as HWUI loads them) and fills every slot with ANGLE's
  entry point, or the loud stub (`ANDRODOS_APP_NATIVE unimplemented function
  called: <name>`, the process stops) for one ANGLE does not have.
- **The display.** `eglGetDisplay(EGL_DEFAULT_DISPLAY)` is an ANGLE display
  of its own (EGL_ANGLE_platform_angle_display_key), apart from HWUI's and the
  presenter's, with HWUI's D3D11 feature override, on the adapter the process
  selected for its GPU path, or on WARP (Direct3D's software rasterizer) when
  the process draws its windows in software: apps' own GL always runs, as on
  Android. eglInitialize and eglTerminate are counted per display as
  Android's libEGL counts them (EGLImpl.getInitCount reads the count). A
  request for an OpenGL ES 2 context gets ES 3 (backward compatible;
  EGL_KHR_create_context allows it and Android's drivers do it), as HWUI's
  contexts do, or the request as made when ES 3 cannot be had.
- **Windows.** ANativeWindow_fromSurface (libandroid.so) and the JNI's
  android_view_Surface_getNativeWindow give an ANativeWindow over the buffer
  queue behind the android.view.Surface (the compositor's bridge,
  framework_surface.cpp, as a codec's output Surface). Its CPU path:
  ANativeWindow_setBuffersGeometry (RGBA_8888, RGBX_8888, RGB_565),
  ANativeWindow_lock (a buffer that keeps its contents, refused while EGL is
  connected, as Surface::lock refuses) and ANativeWindow_unlockAndPost;
  getWidth, getHeight, getFormat, acquire and release. One Surface has one
  such window while anyone holds it, so that a pointer says whether a resized
  surface is still the same; the geometry goes with its last EGL surface, as
  Surface::disconnect drops it.
- **Window surfaces.** eglCreateWindowSurface (and the platform variants) of
  such a window is an ANGLE pbuffer of the window's buffer size;
  eglSwapBuffers reads the frame back from the current context's default
  framebuffer (the app's framebuffer, pixel pack buffer, pack alignment and
  pack rows saved and restored; ES 1, 2 or 3 from GL_VERSION) and queues it
  to the window as a producer's frame (counted apart from the app's View
  frames, as a video's pictures are), at most one per 16.6 ms, as Android's
  queue paces a producer. A config without alpha is opaque. A resized window
  gets a new pbuffer before the next frame. eglChooseConfig asks for configs
  that make pbuffers too, and drops EGL_RECORDABLE_ANDROID and
  EGL_FRAMEBUFFER_TARGET_ANDROID (frames are read back, any config may feed
  an encoder; both answer EGL_TRUE); EGL_NATIVE_VISUAL_ID answers the window
  format. Extensions that reach into a window's buffers (partial update,
  buffer age, sub-buffer posts, D3D share handles) are not listed;
  EGL_ANDROID_presentation_time and swap with damage are (the whole frame is
  queued). eglCreatePixmapSurface fails (no native pixmaps, as on Android).
- **Diagnostics** are `ANDRODOS_APP_GL*` lines (display, window, surface,
  first and every 100th swap): never `ANDRODOS_GPU*`, which the CPU pass's
  check reads as the framework's GPU path having run.

Not given: the window
functions not listed above (ANativeWindow_setBuffersTransform, _setFrameRate,
AHardwareBuffer), shared GPU frames for apps' surfaces (each frame is read
back), Vulkan. EGL images of Android buffers: `art/framework/GPU-HOST.md`,
"Hardware buffers".

**EGL fences (25 December 2026; `ndk_fences` passes on both servers, [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)):** ANGLE's Direct3D 11 back end says EGL 1.5 and refuses `EGL_SYNC_FENCE`
(`EGL_KHR_fence_sync` is not among its extensions), which no Android device does; Chromium's own ANGLE called an empty pointer for it (BROWSERS.md). `egl_fences.h`
makes them over OpenGL ES 3's fences: `eglCreateSync`, `eglClientWaitSync`, `eglGetSyncAttrib`, `eglWaitSync`, `eglDestroySync` and their `KHR` names, with `EGL_KHR_fence_sync`
and `EGL_KHR_wait_sync` listed. A thread with a context outside the share group, or with none, borrows a context that the group gets with its first fence. An
OpenGL ES 2 context, or a group that can have no such context, finishes its commands as the fence is made (`ANDRODOS_APP_GL_FENCES=<GL fences> finished=<others>`). `eglWaitSync` has nothing
to do: all contexts of a display use one immediate context of Direct3D. Fences with file descriptors (`EGL_ANDROID_native_fence_sync`) are still not offered. Checks:
`samples/native/egl_fences.h` in the test app (`ndk_fences`), and on Linux `tests/egl-fences/linux.cpp`.

### libOpenSLES.so

AOSP's own OpenSL ES (frameworks/wilhelm) was not built: its Android
back end needs libaudioclient's AudioTrack and AudioRecord through binder,
the media player service for URI and file-descriptor players, libstagefright
decoders and IStreamSource; its desktop back end (SDL, OutputMixExt) is not
built by any Android.bp and would still need an audio sink. The subset the
apps' audio back ends use is implemented (`art/framework/windows/opensles.cpp`)
with the original headers and interface ID table (`OpenSLES_IID.cpp`,
`MPH.h`; frameworks/wilhelm android-16.0.0_r1, pinned in
`art/framework/opensles-inputs.lock.json`): slCreateEngine,
slQueryNumSupportedEngineInterfaces, slQuerySupportedEngineInterfaces and
every SL_IID_* of libOpenSLES.map.txt; an engine (SLObjectItf, SLEngineItf);
an output mix; audio players of PCM (8, 16 or 32-bit integer, or
SL_ANDROID_DATAFORMAT_PCM_EX float; mono or stereo) from a buffer queue
(SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE or SL_DATALOCATOR_BUFFERQUEUE) to
the output mix, with SLPlayItf, SLAndroidSimpleBufferQueueItf,
SLBufferQueueItf, SLVolumeItf and SLAndroidConfigurationItf. A player plays
through the media host's AudioTrack (TRANSFER_SYNC writes on a thread of its
own, as wilhelm's player feeds libaudioclient's AudioTrack); each consumed
buffer is reported to the queue's callback, which runs the app's System V
code after entering ELF code (`AndroDosArtVmEnterElfThread`); a pause, stop
or flush keeps the unplayed rest of the buffer. Audio recorders (beta 7) take
the default microphone into a simple buffer queue of PCM (SLRecordItf,
SLAndroidSimpleBufferQueueItf, SLAndroidConfigurationItf with the recording
preset) through the host AudioRecord (art/framework/MEDIA-HOST.md, "The
microphone"); without the user's decision Realize fails, as wilhelm's does. Not given (an error result,
logged once as `ANDRODOS_OPENSLES unsupported=...`): other data sources and
formats, MIDI, LED, vibra, 3D and effect
objects, stereo position, play-event markers.

### libstdc++.so

bionic's libstdc++.so (operator new and delete, `std::nothrow`, the
static-local guards and `__cxa_pure_virtual`; bionic/libc/Android.bp
"libstdc++", its x86_64 version script) is built by
scripts/bionic-libc-build.py from the same pinned bionic as libc.so, linked as
Soong links a cc_library (crtbegin_so/crtend_so, the static libasync_safe)
against the libc.so built beside it, pinned in
`art/framework/bionic-libc-inputs.lock.json` and the engine
(engine/src/sandbox.cpp), staged in /system/lib64 and loaded in
original-libc mode like libc.so. libGDX's libgdx.so imports nothing from it
(its DT_NEEDED must load).

### Other gaps closed here

- **libmediandk.so** loads (VLC's libvlc.so links it and looks its functions up
  with dlsym). Its functions came later: "The rest of the NDK's system
  libraries" below.
- **memfd_create** (libcore's Linux.memfd_create, KISS): a delete-on-close
  file of the AppContainer's temporary directory, owned by libcore's table.
- **statfs, fstatfs** (the original libc's system call layer, Material Files):
  the volume of the file's handle (FileFsFullSizeInformation, f_type ext4);
  **getxattr** finds no attribute (ENODATA), **listxattr** an empty list,
  setxattr and removexattr EOPNOTSUPP: the guest file systems keep none.
- **flock** (Delta Chat's database lock): an open file description lock on
  the whole file, over the record locks' Windows byte-range locks.
- **fallocate** (Realm's posix_fallocate, Element): mode 0 extends the file
  to the range's end, FALLOC_FL_KEEP_SIZE reserves NTFS allocation; hole
  punching and the other modes answer EOPNOTSUPP.
- **Threads ELF code creates, attaching to the VM** (Organic Maps): such a
  thread runs on the stack bionic mapped for it, and its TEB now gives
  DeallocationStack as the mapping's bottom and StackLimit a few pages above
  it, so ART's SetThreadStackGuarantee (32 KiB of exception headroom on
  attach) places its guard pages inside the mapping instead of failing with
  ERROR_INVALID_ADDRESS.
- **The runtime's JNI libraries stay loaded after DestroyJavaVM**
  (libjavacore.so, libopenjdk.so, libicu_jni.so): a daemon thread still in
  one of their natives (the resource fixture's network check in
  getaddrinfo) returned into unmapped code at process end.
- **Audio policy natives**: AudioProductStrategy's list (Delta Chat) and
  AudioPortEventHandler's callback (Luanti) answer as the original JNI does
  without an audio policy service.
- **media_session**: the host service keeps an app's own MediaSession and its
  controller (HostMediaSessionService.java).

### A native Looper (done in M3 round 4, below)

ALooper_prepare/addFd/pollOnce over the original system/core Looper is
feasible for an app's own threads: the original libc's system call layer
has epoll and eventfd (NDK-HOST.md, "Readiness"), so Looper.cpp and
frameworks/base native/android/looper.cpp built for x86_64 Android with the
NDK and loaded as a system library would run unchanged. The apps that link
ALooper need more: Flutter (Aves) adds a timerfd (not implemented by the
system call layer) to the main thread's looper and Realm and React Native
(Element) add descriptors to it, and on Android the main thread's native
Looper is the one Java's MessageQueue polls. Here MessageQueue waits on
Windows events (framework_queue.cpp), so the main thread's descriptors
would never be polled. ALooper_forThread stays NULL (no thread has a Looper)
until MessageQueue runs on a native Looper.

## Libraries that keep data in their code and decrypt themselves (22 December 2026)

Block Blast's protection library stopped with Scudo's "corrupted chunk header" on the owner's PC
(beta 7), and its load line showed five system call sites and 651 `%fs` sites that could not be
rewritten: numbers of encrypted bytes, not of code. **The working hypothesis**, not proven on the
app itself (the file is only on the owner's PC): the loader rewrote chance matches inside encrypted
data, and the library then decrypted damaged bytes. Nothing of the library's protection is bypassed
or answered; it gets back the bytes its own file holds, as on Android.

- **Data between code is left alone** (`elf_rewrite.hpp`). A site counts as data when it is outside
  every function of `.eh_frame` and at least 3 of the 32 instructions on either side of it cannot
  be in app code (port and privileged instructions, far transfers, `moffs`, odd `%fs` forms). In
  4 MB of random bytes the old plan found 16 system calls and about 5,880 `%fs` sites, the new one
  none. In 943 real x86-64 libraries it loses 2 sites, both canary reads in the NDK's copy of musl,
  which no Android app loads. A load line says how many places were left:
  `ANDRODOS_APP_NATIVE_DATA name ...`.
- **Every change is recorded** and given back when the library asks `mprotect` for a writable page
  of its executable segments; what is there when the page becomes executable is rewritten before it
  runs (`ANDRODOS_APP_NATIVE_CODE name wrote its own code ...`). Writable and executable at once is
  served one at a time, by the page faults; a page that writes itself, or changes 16 times, stays
  both with the rewrites it has. Stubs go to new pages of the library's 256 KiB stub area, so a
  library that rewrites itself without end runs out of it and gets ENOMEM.
- **Limits.** A function decrypted alone in the middle of bytes that are still encrypted looks like
  data and is not rewritten: its `%fs` reads go through the safety net, but a system call
  instruction of its own would not be served. Code in anonymous memory is not covered here.
- **Test:** `packed_code` in the app patterns fixture (`samples/art-apps/jni/packed.c`): random
  bytes with 48 system call look-alikes around encrypted code; it sums its section, decrypts, runs,
  encrypts again and runs from an executable-only mapping. Passed on Windows 2022 and
  2025 (run 51175150876). Block Blast itself is still the owner's to try.

## M3 round 6: app libraries the app still holds open; the report at a native exit (merged at ece3cce)

Branch `ccr-c55602af-jrd5ji-apps6` (from main at 8b4fab6). Evidence:
docs/validation/windows-apps-round6-2026-12-15.json.

### Libraries the app still holds open (WhatsApp)

WhatsApp's SoLoader unpacks libqpl.so, libwhatsappmerged.so and others into
the app's data and loads them with System.load while another of its threads
still has the file open (SoLoader's unpacker, and its ELF reader for
DT_NEEDED). The loader's first look at the file (`elf_file`,
art/windows/vm/loader_platform.cpp) opened it sharing read only: any handle
with write access made that open fail with ERROR_SHARING_VIOLATION (32), the
file was then taken for a PE module, and LoadLibraryExW failed the same way
("load PE module (error 32)"). A Linux loader reads a file whoever else has
it open. Now:

- `elf_file` and the ELF loader's `read_file` (art/windows/java/app_native.cpp)
  open the library sharing read, write and delete, as the guest's own opens
  do (`app_open`). Both copy the bytes into memory (the image is mapped from
  the copy), so a later write to the file changes nothing that was loaded,
  as with a private mapping on Linux.
- A header that cannot be read is reported as "read module header (error N)"
  and never falls through to LoadLibraryExW.

The path rules are unchanged: the path is still resolved through the app's
mounts first, and the access is GENERIC_READ.

### The run report at a native exit (Luanti)

Luanti (SDL) calls exit() at the end of its main after the user closed its
window; the original libc ends in exit_group, which ended the process before
the engine's child wrote its report, so every proof check failed. Now
exit_group (bionic_runtime.cpp) calls `AndroDosAppProcessExit`
(framework_probe.cpp) while a product run is in progress: it asks the host
(JNI, on the exiting thread, attached as a daemon if it is not a VM thread)
whether the app ran and was closed (`HostActivityLauncher.ranAndClosedAtExit`:
status 0, no failure, and the user closed the task or it ended,
`HostTask.closedOrEnded`) and which non-daemon threads are left
(`threadsLeft`), prints `ANDRODOS_APP_PROCESS_END=exit-group ...` and the JIT
report, and calls the engine's child back
(`AndroDosArtVmSetProcessExitReport`, engine/src/sandbox.cpp), which fills
the isolation canaries and writes the report once (an atomic flag shared with
the normal end) before the process ends. The engine's checks are unchanged.

## M3 round 5: native system properties, FUTEX_WAKE_OP (merged at 255fc2a)

Branch `ccr-c55602af-jrd5ji-apps5` (from main at 7eb7726).

- **System properties for native code.** The original libc maps
  `/dev/__properties__` (bionic `system_properties`, android-16.0.0_r1);
  AndroDos had none, so every native property read gave "" (WhatsApp's
  libfbbuild aborts on an empty `ro.build.version.sdk`). `bionic_runtime.cpp`
  now serves a regular file there: root's, 0444, mapped read-only and shared
  from a section the engine fills once, laid out as `prop_area::add` lays it
  out on a device (header, root node, dirty-backup area, then trie nodes and
  `prop_info` records; read-only serials). A regular file makes libc take its
  single-area form (`ContextsPreSplit`); `map_fd_ro`'s checks (owner, mode,
  size, magic, version) pass as on a device. The values are the Java side's
  table, now shared (`system_properties.hpp`): no fingerprint, security patch
  or Google property. Opening it for writing is EACCES; there is no property
  service.
- **FUTEX_WAKE_OP** (Qt's `QSemaphore`, OsmAnd's core): the kernel's
  operation and comparison encoding, then the two wakes.

## M3 round 4: NIO channels, FIFOs, a native Looper, ':' in guest names (merged at f78fc61)

Branch `ccr-c55602af-jrd5ji-apps4` (from main at cea1966). Results per app:
docs/APP-COMPATIBILITY.md ("M3 round 4"). Evidence: full gate with the matrix 49421392555 and compiler 49421395376 at b9238c4 (main 0837c89 merged), green on windows-2022 and windows-2025; F-Droid apps passing every pass on both hosts: 30 of 50 (49369399500) → 34 of 50.

### Loader memory (VLC, OsmAnd)

VLC's libvlc.so and OsmAnd's core library failed to load with "allocation
failed": the rewrite planner (`elf_rewrite.hpp`) kept every decoded
instruction (an `Item` of about 90 bytes) in one vector before planning, and
for a library of several million instructions the vector and its growth
copies passed the app process's 2 GiB commit limit (the job's
ProcessMemoryLimit); the `std::bad_alloc` reached the loader's catch-all.
The planner now walks the code twice, decoding the same instructions: the
first walk collects branch targets (deduplicated), the second plans the %fs
and syscall rewrites with a ring of the last eight instructions, all a
syscall's window needs. The plan is byte-identical (tests/bionic
x86-decode-check output compared on glibc's libc.so.6 and LLVM's 123 MB
libLLVM.so: peak memory 1548 MB before, 420 MB after, the image and file
copies included).

### libcore and sun.nio.ch (WhatsApp, Mindustry)

FileDispatcherImpl (read0, pread0, readv0, write0, pwrite0, writev0,
force0, truncate0, close0, preClose0, closeIntFD) and FileChannelImpl's
position0 and transferTo0 over the owned file table (owned_files.cpp);
IOUtil's makePipe, drain and configureBlocking, PollArrayWrapper (poll0,
interrupt), Net (sockets, bind, listen, connect, shutdown, local address,
int options, poll and the poll constants), SocketChannelImpl (checkConnect,
sendOutOfBandData), ServerSocketChannelImpl (accept0), DatagramChannelImpl
and DatagramDispatcher over the owned socket table (owned_sockets.cpp).
Results are the original's IOStatus values and exceptions (IOUtil.c's
convertReturnVal, Net.c's handleSocketError). A pipe is an in-process stream
pair of the socket table, read at one end and written at the other. Not
given: single sources in multicast groups, sendfile (transferTo0 answers
IOS_UNSUPPORTED, FileChannel copies through buffers), SO_REUSEADDR of streams
(Winsock's would let another socket take a bound port; Winsock already binds as
Linux does with it; datagram sockets get it).

Multicast (24 December 2026): groups are joined and left on the interface an app
names (`wlan0` is the PC's network, `AndroDosWindowsInterface`), and
IP_MULTICAST_ALL takes 0 only, which is how Windows always works. IP_MULTICAST_LOOP
counts at the sender on Linux and at the receiver on Windows; an app that sets
it on both sees no difference.

### FIFOs (Element)

mknodat makes FIFOs and regular files (device nodes: EPERM). Windows has no
FIFO file type and a named pipe is no file of a directory, so a FIFO is a
regular file of the guest directory holding a 16-byte marker: it exists
where Linux creates the FIFO, stat reports S_IFIFO of size 0, unlink removes
it, and every open of it in the process joins one in-process channel with a
pipe's semantics (64 KiB, reads wait for data and end at no writer, writes
fail with EPIPE at no reader, an open of one end waits for the other unless
O_NONBLOCK, O_RDWR never waits, O_WRONLY|O_NONBLOCK without a reader is
ENXIO, O_TRUNC is ignored). Its data never reaches the file. An app runs as
one process here, so every user of a FIFO is in it; two processes could not
share one (not needed by any app of the matrix).

### A native Looper and timerfd (Aves)

libandroid's ALooper (forThread, prepare, acquire, release, pollOnce,
pollAll, wake, addFd, removeFd) follows system/core Looper.cpp over the
system call layer's epoll and eventfd, so the app's descriptors are polled
as on Android. A thread with a Java MessageQueue has a native Looper bound
to it: ALooper_forThread gives it, and the queue's pollOnce
(framework_queue.cpp) has it as an event source: the system call layer sets
a Windows event on every readiness change, and the queue runs the Looper's
ready callbacks on its thread, as Android's MessageQueue polls the thread's
Looper. timerfd_create/settime/gettime count expirations from the clock and
wake waiters with a thread-pool timer at each deadline; mremap moves and
grows anonymous mappings (bionic's atexit table).

### Characters of guest names that Windows has another use for (Binary Eye, YouTube)

Rule (guest_system_path.hpp): `: * ? " < > |` anywhere in a component of a guest name, and a dot or
a space at its end, are stored as U+F000 plus the character, the private-use characters WSL and Cygwin
store them as, so none of a guest name ever reaches a Windows path: the name is one regular
file of the same guest directory, never an alternate data stream, a drive, a device, a pattern
or another file's name. Listings, canonical paths and /proc/self/fd links give the characters back.
Refused: a guest name containing a stand-in itself (the mapping stays
one-to-one), a component that starts like a drive ("C:", "c:x"), a device
name, also one followed by '.' or ':' ("nul.txt", "COM1:x"), a NUL, UNC and device
prefixes, and other spellings of a mount's name ("/System", "/data."). Until beta 13 only ':' was stored and the
others were refused: an app that names its files so (`<account>||.entitystore`) could not open them. Until beta 15
control characters were refused too; Chromium names a folder by the raw bytes of its profile's key (`actor_tabs_\n\x07Default…`) and ended there.
tests/guest_system_path_test.cpp checks the rule; the apps fixture (`file_names`) writes, lists, renames and reads such files.

### Also in this round

- **libvulkan.so**: Android's Vulkan loader on a device without a Vulkan
  driver (AndroDos has no Vulkan): instance version 1.3, no instance layers
  or extensions, vkCreateInstance answers VK_ERROR_INCOMPATIBLE_DRIVER,
  vkGetInstanceProcAddr gives the global commands only; an import of an
  instance or device command is the loud stub (never reached without an
  instance). Aves' libmpv.so links it.
- **liblog's __android_log_assert**: the message (or the failed condition)
  at the fatal priority, then the process ends as abort() ends it (134).
- **android.os.Debug's native heap figures** (getNativeHeapSize,
  getNativeHeapAllocatedSize, getNativeHeapFreeSize): the original libc.so's
  mallinfo (usmblks, uordblks, fordblks) when app code loaded it, else 0.
- **java.lang.UNIXProcess**: an app process here starts no other process
  and the guest holds no programs: exec fails as for a missing program
  (IOException "error=2, No such file or directory"; error=13 for a guest
  path that exists), logged as ANDRODOS_PROCESS.
- **The end-of-run frame report** is printed once, also when the app's
  native code ends the process (exit_group), if the app drew a frame.
- **Host**: the wifi service (Wi-Fi turned off, locks kept per binder) and
  the android.hardware.wifi feature; getDeviceConfigurationInfo
  (IActivityTaskManager on Android 16: the host configuration, OpenGL ES
  3.0); AudioSystem.listAudioPorts and listAudioPatches as without an audio
  policy service (NO_INIT, generation 0).
- **WebView provider**: AndroidX WebKit's glue
  (org.chromium.support_lib_glue.SupportLibReflectionUtil) with
  ALGORITHMIC_DARKENING; the provider's version name starts with 156, the
  minimum WebView2 (Chromium) version the engine enforces, which AndroidX
  reads as the WebView's Chromium major version (art/framework/WEBVIEW-HOST.md).

## Activities in native code (NativeActivity)

A game can be written wholly in native code: its APK has no classes.dex, its
activity is `android.app.NativeActivity`, and its library implements
`ANativeActivity_onCreate`, almost always through the NDK's
`native_app_glue`. `framework_native_activity.cpp` has the natives of
`NativeActivity` and `InputQueue` (after the original
`android_app_NativeActivity.cpp`, `android_view_InputQueue.cpp` and
`native/android`'s `input.cpp` and `sensor.cpp` at 99b01a65: the same callbacks
at the same points and on the same threads) and these functions of
libandroid.so, System V like every import:

| Functions | Implementation |
| --- | --- |
| `ANativeActivity_finish`, `_setWindowFormat`, `_setWindowFlags`, `_showSoftInput`, `_hideSoftInput` | Work for the main thread. The original writes it to a pipe of the main Looper; here a Windows event is a source of that thread's MessageQueue (`framework_queue.cpp`), one request for each poll, and an exception leaves `nativePollOnce`, as there. |
| `AInputQueue_*` | The queue between the original `InputQueue.java` and the app's thread. New events wake the app's `ALooper` through an eventfd of the app's system call layer; finished events go back over the main thread. A queue Java disposed answers as empty. |
| `AInputEvent_*`, `AKeyEvent_*`, `AMotionEvent_*` | A copy of the Java event, with the host's own MotionEvent model (`framework_motion.h`): raw and transformed axes, history, pointers. |
| `AConfiguration_*` | androidfw's `ResTable_config`, as in the original `configuration.cpp`, in the resource module (`art/framework/windows/ndk_configuration.cpp`); `_fromAssetManager` copies the configuration of the app's AssetManager. |
| `ASensor*` | A device without sensors, as Java's SensorManager says: empty lists, no default sensor, a queue that never has events. |

`ANativeActivity.env` and `.vm` are the System V JNIEnv and JavaVM the app's
JNI functions get; `clazz` is the activity. The library is opened as
`System.loadLibrary` opens it, one image for each file, and stays loaded. The
state `onSaveInstanceState` returns is freed with the `free` of the C library
the app uses. The window is an `ANativeWindow` over the activity's own Surface
(`Window.takeSurface`), so EGL and OpenGL ES draw into it as into a
SurfaceView's; `surfaceChanged` with the same Surface keeps the window
(`is_surface` in `ndk_windows.h`), so the app keeps its EGL surface.

`AChoreographer_*` came later ("The rest of the NDK's system libraries"
below). Not given: `AInputEvent_toJava` (not in the NDK's
libandroid at API 35). Fixture: `samples/art-native-activity`, built by
`scripts/native-activity-fixture.py` with the NDK's own `native_app_glue`, and
played by `scripts/native-activity-windows-tests.py`.

## Not in this step

AArch64 libraries on x64 (binary translation), Vulkan, seccomp, signals beyond
what ART needs.

## Real app: KeePassDroid (run 47758031360, 7 December 2026)

KeePassDroid 225 (F-Droid) is in the required real-app gate
(`art/framework/app-probes.lock.json`): its key derivation runs in
`libfinal-key.so` and `libargon2.so` (two worker threads ending through
`pthread_exit`) over the original `libm.so`; every library loads with no
stubbed import. It needed `pthread_exit`, thread-exit destructors and
`__vsprintf_chk` here, and documents (SAF), alarms and broadcasts in the
host (art/framework/ACTIVITY-HOST.md). Evidence:
`docs/validation/windows-keepassdroid-2026-12-07.json`. The audit of 23
F-Droid apps with x86_64 libraries ranks MetroVault (secp256k1, Compose,
AndroidKeyStore) and Silence (curve25519, telephony) next; Navit (about 60
functions plus libz) is the nearest navigation app.

## java.nio.file: the original provider over libcore's natives (round 8, merged at 8468500)

`sun.nio.fs.LinuxFileSystemProvider` (the original default provider) needs
`UnixNativeDispatcher`'s natives; without them its class failed to
initialize in every app and `DefaultFileSystemProvider` fell back to the
read-only `AndroDosFileSystemProvider` (no writes, no atomic move).
`art/windows/java/unix_dispatcher.cpp` now registers them (NATIVE_METHOD,
from `register_java_io_UnixFileSystem`), together with
`LinuxNativeDispatcher` and `UnixCopyFile.transfer`:

- Each path operation calls the libcore native an app reaches through
  `android.system.Os` (`Libcore.rawOs`): stat, lstat, open, access, mkdir,
  rename (replacing, as POSIX), remove (rmdir checks the directory first),
  unlink, chmod, chown, statvfs, getpwuid, strerror; directory streams,
  realpath and utimes go through `java.io.File` (list0, canonicalize0,
  setLastModifiedTime0). Names are the dispatcher's UTF-8 bytes decoded to
  the same String, so guest paths, mounts, the AppContainer's ACLs and
  every refusal are exactly libcore's; nothing is weakened.
- Descriptors are owned file IDs (owned_files.cpp): open0 returns the ID
  libcore's open made, close is FileDispatcherImpl.closeIntFD, fstat, read
  and write use a FileDescriptor of that ID. Directory streams are host IDs
  (at most 256 open), never pointers.
- An ErrnoException becomes `UnixException` with the same errno.
- getcwd is "/" (user.dir) until native code calls chdir. Capabilities are 0: no *at calls (so
  `SecureDirectoryStream` is not offered), no futimes, no birth time.
- Not offered, as a file system without them: hard and symbolic links
  (EPERM), readlink (EINVAL; ENOTSUP for a Windows link), the mount table
  (setmntent ENOENT: no FileStore), extended attributes (ENOTSUP), group
  lookups.

Evidence: gate with the matrix 49649968545 (no `UnixNativeDispatcher`
initialization failure in any app log; Read You's DataStore atomic move
works).

## What beta 5's reports asked for (22 December 2026)

- `/proc/self/maps`, `status`, `stat`, `statm`, `comm`, `cmdline` (also under
  the process's own number) and `/proc/cpuinfo`, `meminfo`, `uptime`, `version`
  are made from the process's own state (`guest_proc.cpp`), with guest paths
  only (Block Blast's library read `maps` and got nothing). Other processes
  are not shown.
- `libnativewindow.so` is a system library name (YouTube). A library the
  engine does not have is refused by name in the log.
- `getifaddrs` (`NetworkInterface`), the mapped buffers' natives, `pipe2` and
  the rest of libcore's calls found by comparing the natives the pinned Java
  sources declare with those the engine registers.

## After the owner's beta 7 test (22 December 2026)

- **Numbers of the C library**: `android.system.OsConstants` had glibc's numbers
  for 109 names (every `_SC_*`, `AI_*`, `EAI_*`, `NI_*`, `SIGRTMIN`), made on the
  Linux build machine. `art/windows/java/os-constants-bionic.inc` has Android's,
  from the same program built with the NDK. `sysconf` answers every name as
  bionic does (`linux_sysconf.h`); before, YouTube ended at one it asked for.
- **Incoming connections**: `ServerSocket.accept` always failed, because libcore
  asks the accepted socket for `SO_DOMAIN`; now answered, and `SO_PROTOCOL`.
  Without IPv6 in Windows a socket is an IPv4 one.
- **A socket closed while another thread reads it** ends that read first and gives
  its number back to Windows only then (`release_unreferenced`).
- **Where a native library failed**: before a fatal signal ends the process the
  log has `ANDRODOS_BIONIC_CALLER <library>+0x<offset>` for the callers, and the
  engine's crash lines name the app's library (`library=`).
Checks `sysconf` and `socket_close` of `samples/art-apps`.

## The rest of the NDK's system libraries

YouTube ended while it started: its `libcronet` calls `ATrace_beginSection`,
which was a loud stub. Its main library imports many more, and dlopen binds
every import at once. Now every function of the NDK's `libandroid.so`,
`libnativewindow.so`, `libjnigraphics.so`, `libmediandk.so`, `liblog.so` and
`libsync.so` at API 35 has an entry, except the three groups named at the end.
The measure is the original source: where a service or a device part does not
exist here, the answer is the one Android gives without it, not a made up success.
YouTube itself was not run with this.

| Family | Source | What it does here |
| --- | --- | --- |
| `ATrace_*` | `ndk_android.cpp` | Nobody records a trace: disabled, and nothing more |
| `AChoreographer_*` | `ndk_android.cpp` | 60 Hz ticks of `System.nanoTime`'s clock, on the asking thread's Looper; a frame timeline of one; the refresh rate callback once |
| `AThermal_*`, `APerformanceHint_*`, `AStorageManager_*`, `ASharedMemory_*`, font, sync and helper functions | `ndk_android.cpp`, `ndk_log.cpp` | No thermal pressure, no hint session, no OBB mount; shared memory is a memory file |
| `android_res_*`, `android_getaddrinfofornetwork`, `android_set*network` | `ndk_net.cpp` | DNS through Windows' resolver. The network `ConnectivityManager` reports (100) and "unspecified" are both the PC's; another is ENONET |
| `AHardwareBuffer_*`, `HardwareBuffer` | `ndk_buffer.cpp` | Buffers for the processor in a memory file, sendable over a Unix socket. Allocating one for the GPU, the compositor, a sensor or the video encoder is not supported and `isSupported` says so; the engine makes those of images and bitmaps, which the GPU samples (`art/framework/GPU-HOST.md`, "Hardware buffers") |
| `AFont*`, `ASystemFontIterator_*`, `AFontMatcher_*`, `AImageDecoder_*`, `AndroidBitmap_*` | `art/framework/windows/ndk_graphics.cpp` | The process's own minikin fonts and Skia codecs |
| `ASurfaceTexture_*`, `ANativeWindow_toSurface` | `surface_texture.cpp` | The queue of the Java `SurfaceTexture` |
| `AMediaFormat_*`, `AMediaCodec_*`, `AMediaExtractor_*`, `AMediaMuxer_*`, `AMediaDataSource_*`, every `AMEDIAFORMAT_KEY_*` | `mediacodec/jni/ndk_media.cpp` | The original NDK sources over the stack `android.media` uses, so the codecs are the same. Descriptors are the app's native ones. A codec that does not exist is null |
| `AImageReader_*`, `AImage_*` | `ndk_image_reader.cpp` | A compositor queue whose frames come to the app, as `android.media.ImageReader`; RGBA, RGBX, RGB 888 and 565, YUV 420, JPEG and PRIVATE. `AImage_getHardwareBuffer` is over the picture's own pixels, and the GPU samples it when the reader was made for that; a reader whose pictures the GPU draws into is not supported |
| `ASurfaceControl_*`, `ASurfaceTransaction_*` | `ndk_surface_control.cpp` | See below |

- **Surface controls.** The compositor has no layers under a window that an app
  could give buffers to. `ASurfaceControl_createFromWindow` gives null, a
  transaction is applied at once, and its callbacks come with statistics that
  name no control. An import binds, so the library loads, but `dlsym` finds none
  of these functions: Chromium and Flutter take their presence for a compositor
  with layers, and draw into the window itself without them.
- **DRM.** No scheme is supported: `AMediaDrm_createByUUID` and
  `AMediaCrypto_new` give null, `AMediaDrm_isCryptoSchemeSupported` false.
- **URLs.** `AMediaExtractor_setDataSource` takes http URLs only on Android too
  (a file goes by its descriptor); here the HTTP service has no native binder,
  so it answers AMEDIA_ERROR_UNSUPPORTED, as `MediaExtractor` does for a URL.
- **Data imports** (`AMEDIAFORMAT_KEY_*`) bind to the module's own variables.

Not given: `AHardwareBuffer_getNativeHandle` and the parcel functions of
`AHardwareBuffer` and `ANativeWindow` (they need `libbinder_ndk.so`), and what
is not in the NDK at API 35 (`AMediaCodecStore_*`, `AMediaCodecInfo_*`,
`AInputReceiver_*`, `ADisplayLuts_*`). Gaps of those given: a network that Java
binds the process to is not what `android_getprocnetwork` reads, DNS queries of
type HTTPS (65) fail with SERVFAIL, and `AMediaMuxer_append` gives null.

`libaaudio.so`, `libcamera2ndk.so`, `libbinder_ndk.so` and `libneuralnetworks.so`
are absent: `dlopen` says so, and a library linked with one loads with loud
stubs for what it imports from it.

Checks `ndk_*` of `samples/art-apps` (`jni/ndk*.c`, `ndk_layers.cpp`), which
`scripts/apps-windows-tests.py` requires: every family is called, a WAV file is
decoded through a descriptor and through the app's own data source, and a VP8
frame goes into a WebM file, out of it and through the decoder into an image
reader. WhatsApp's 87 native libraries import nothing the engine lacks but
weak hooks of their own.

## A library in address space the app reserved (24 December 2026)

Chromium's own linker (`libchromium_android_linker.so`, in Chrome and browsers made from it) reserves
address space with `mmap(PROT_NONE)`, loads its library there with `android_dlopen_ext` and
`ANDROID_DLEXT_RESERVED_ADDRESS`, and reads the ELF header at that address. The flags had no effect, so it
read reserved memory and the app ended with SIGSEGV (Chrome, report #28). The loader now takes the pages
of the app's reservation (`take_place`, app_native.cpp); `..._HINT` goes elsewhere when the library does
not fit. RELRO sharing between processes has no effect, and a library is still opened by name, not by
`library_fd` (logged). Fixture: `samples/native/reserved_address.h`, x86-64 and arm64. Passes on both servers (full gate [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)).

**Seals.** `memfd_create` with `MFD_ALLOW_SEALING`, `F_ADD_SEALS` and `F_GET_SEALS` work, and `ASharedMemory`'s files have a sealed size,
as on newer Android (Chromium's shared memory reads them; without them it ended itself, report #35). Not as on Linux: `F_SEAL_WRITE` does not
refuse while a writable mapping is there. Check `ndk_seals` (`samples/native/seals.h`), which passes on Linux and on both Windows servers ([51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)).

Chrome's processes: [BROWSERS.md](../framework/BROWSERS.md).

## As on a device: beta 11 (23 December 2026)

What the owner's PC showed with beta 9, each fixed for every app and checked by the app patterns gate
(`samples/art-apps/AsAndroid.java`, `scripts/apps-windows-tests.py`, the `as_android_*` lines):

- **A native method in a library that the app's library needs.** `System.loadLibrary("outer")` where
  `libouter.so` only needs `libinner.so`, which has the `Java_...` functions: dlsym looks through a
  library's dependencies, and so does the runtime. `AndroDosAppElfSymbol` now does (in the loader's
  own order, system libraries left out). YouTube ended here (libelements.so, libgoogle3.so).
- **Time zone.** The runtime carries Android's own data (`art/framework/tzdata-inputs.lock.json`,
  system/timezone, IANA 2025b) at `/apex/com.android.tzdata`, and `persist.sys.timezone` is Windows'
  zone by Windows' own ICU (icu.dll) with the user's country (`device_time_zone.cpp`), so Java, ICU and bionic
  agree. Before, every app was in GMT and knew no other zone. The gate runs with Windows set to
  Israel Standard Time.
- **`/proc/self/maps`** names the runtime's module `/apex/com.android.art/lib64/libart.so` and the
  loader's `/apex/com.android.runtime/bin/linker64`: apps look for both by these endings.

## Java threads in libc (25 December 2026)

`ndk_java_threads` (x86-64) and `java_threads` (arm64) pass on both servers (full gate [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)).
AstroWings4 itself is for its user to try.

A thread that Java started runs ELF code as soon as it calls a native method.
On Android such a thread is one of libc's own (ART starts it with
`pthread_create`); here ART starts a Windows thread, and `ensure_thread` gives
it bionic's thread structures at its first native call. Two things were missing,
and Unity's garbage collector (IL2CPP; AstroWings4, report 39) needs both:

- **libc did not know the thread.** `pthread_kill`, `pthread_getattr_np`,
  `pthread_getcpuclockid` and others look their argument up in libc's list
  and end the process when it is not there (from target SDK 26 on). The
  collector stops every thread that it knows with `pthread_kill`, and Unity's
  main thread is one that Java started. The glue now puts the thread in the
  list (`androdos_bionic_attach_thread`), with libc's own function.
- **Nothing ran at its end:** no `thread_local` destructors, no destructors of
  `pthread_key_create`, and its block was never freed. The collector forgets a
  thread in such a destructor. ART now calls a hook when a Java thread is over
  (`windows::RunThreadEndHook` at the end of `Thread::CreateCallback`), and
  `androdos_bionic_end_thread` does what `pthread_exit` does for a detached
  thread, in the same order.

- **Signals did not know the thread before its first system call.** On arm64,
  attaching makes none, so a thread that only computed got no signal and
  `pthread_kill` answered ENOSYS (ARM gate of 51674712225, both servers:
  `java_threads`). `ensure_thread` makes the thread known to senders now.

libc keeps these functions to itself. Its symbol table names them (Android
ships `libc.so` with it, and so do we), and the loader reads them there
(`kThreadFunctions` in `app_native.cpp`); a `libc.so` without one of them is
refused with its name. libc itself is not changed.

Also corrected: a thread's entry for signals from others was found through a
`thread_local`, whose storage may be gone when the thread ends; it is found
through its FLS slot.

Checks: `ndk_java_threads` (x86_64) and `java_threads` (arm64), both
`samples/native/java_threads.h`: six Java threads stopped 60 times as the
collector does it, then ended, with every destructor counted.

What remains: a Java thread that waits in Java code takes a signal only when it
comes back to native code ("Signals to another thread"); a thread that neither
Java nor libc started (one of the engine's) stays in the list after its end, and
`pthread_kill` then answers ESRCH, as for Android's main thread.
