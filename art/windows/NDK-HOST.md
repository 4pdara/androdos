# A4: app native libraries (NDK) on Windows

Status: design, 6 December 2026. First acceptance (docs/RELEASE-X64.md): an
NDK library that uses pthreads, mmap and files runs from a Java APK through
`System.loadLibrary`, inside the app's AppContainer, on Windows 2022 and 2025.

## Why it comes now

By the owner's priority (banks, WhatsApp, Waze, Chrome), every target app
ships native libraries (`lib/<abi>/*.so`): crypto, media, maps, Chromium.
None of them runs without A4. WebView and media (rest of A7) are native too.

## What an app library is

An Android ELF64 shared object built by the NDK against bionic
(`libc.so`, `libm.so`, `libdl.so`, `liblog.so`, `libandroid.so`, ...),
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
   libraries, and `__android_log_print`. An import with no implementation
   fails the load with its name (no silent stub).
3. **JNI table.** ART's `JNIEnv`/`JavaVM` functions are Windows-ABI. An ELF
   library gets SysV tables: one adapter per JNI function; the variadic
   `Call*Method`/`NewObject` adapters read their arguments with the SysV
   variadic ABI and call the `A` forms with `jvalue` arrays built from the
   method's shorty. ART already calls native methods with the SysV ABI
   (the `MAKE_JNI_*` bridge exists for Windows-ABI natives), so `Java_*`
   functions of an ELF library are called directly.
4. **Thread pointer.** NDK code reads the stack-protector canary at
   `%fs:0x28` (bionic's TLS slot). Windows x64 has no settable FS base, so the
   loader rewrites each such instruction in the library's executable
   segments, before they become executable, to the same instruction on a
   RIP-relative canary next to the image (same length, NOP padded). Other
   FS-relative accesses fail the load. ELF TLS keeps the engine's
   General Dynamic / TLSDESC support.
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

## Not in this step

AArch64 libraries on x64 (binary translation), `libandroid` window/input
(NativeActivity in ART apps), Vulkan/GLES (A5), seccomp, signals beyond what
ART needs.
