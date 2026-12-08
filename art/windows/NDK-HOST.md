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
4. **Thread pointer.** NDK code reads the stack-protector canary at
   `%fs:0x28` (bionic's TLS slot). Windows x64 has no settable FS base, so the
   loader rewrites each such instruction in the library's executable
   segments, before they become executable, to the same instruction on a
   RIP-relative canary next to the image (same length, NOP padded). Other
   FS-relative absolute accesses (bionic's thread pointer at `%fs:0`) are
   counted and reported in the load log (`fs_other`); they are not rewritten
   yet (the original-bionic research measured their forms). ELF TLS
   (PT_TLS) is refused for now. With the original libc.so (below), every
   `%fs` access of every library is rewritten to a TEB slot through `%gs`.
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

Branch `ccr-c55602af-jrd5ji-research-fsbase`, run 47718794297, Windows 2022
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

## Not in this step

AArch64 libraries on x64 (binary translation), `libandroid` window/input
(NativeActivity in ART apps), Vulkan/GLES (A5), seccomp, signals beyond what
ART needs.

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
