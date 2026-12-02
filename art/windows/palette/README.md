# Original ART palette client on native Windows

This is a bounded platform-service component for the ART Windows port, built
as native Windows code. The original AOSP APEX palette client and three public
headers are unchanged from ART commit `ed6c006bd06ae060bd9698fd2cb25c4865512ec3`
(Android 16 r1). All four Git blob IDs match that upstream commit; SHA-256
checks in CMake reject changes to the vendored input. The source was read
through its GrapheneOS Git mirror at the exact AOSP commit, not a GrapheneOS
branch. Original copyright headers and the Apache 2.0 license are retained.

The client still performs its original lazy singleton initialization, dynamic
method binding, fatal failure when the backend is unavailable, and
NOT_SUPPORTED fallback for missing methods. No `palette_fake.cc` is compiled.

## Implemented Windows services

The adjacent `AndroDos.ArtPalette.System.dll` supplies:

- `PaletteSchedSetPriority` / `PaletteSchedGetPriority`: actual Windows kernel
  thread priority operations for the current process's threads. Foreign-process
  threads are rejected. Failed operations propagate `CHECK_ERRNO` and preserve
  output arguments. The client and DLL use a shared dynamic CRT for errno.
- `PaletteTraceEnabled` / `PaletteTraceBegin` / `PaletteTraceEnd`: local timed
  spans using QueryPerformanceCounter, a 64-deep thread-local stack, bounded
  names and atomic totals. These are local timing records, not Android atrace
  or a system ETW provider.

Java priorities are advisory and Windows has fewer ordinary priority levels.
GetPriority reads the real kernel value and returns the canonical value below;
it never caches and echoes the requested Java level.

| Requested Java priority | Windows relative priority | Returned canonical Java priority |
| --- | --- | --- |
| 1–2 | LOWEST (-2) | 1 |
| 3–4 | BELOW_NORMAL (-1) | 3 |
| 5 | NORMAL (0) | 5 |
| 6–7 | ABOVE_NORMAL (+1) | 6 |
| 8–10 | HIGHEST (+2) | 8 |

All other palette methods remain absent from the backend and return the
original client's `PALETTE_STATUS_NOT_SUPPORTED`. Ashmem, JNI reporting, task
profiles, debug-store and compilation notification behavior are not fabricated.
The small compatibility headers provide linkage macros, an opaque JNIEnv
signature type, one copy-control macro and a private dynamic-loading facade;
they are not general implementations of JNI, bionic, liblog or POSIX dlopen.

## Loading contract

The private facade accepts only the exact original palette library request and
flags. It resolves a full provider path beside the compiled client and uses
`LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32`. CWD, PATH and
user-added DLL search folders do not select the provider. The NODELETE request
retains the provider for process lifetime. An adjacent trusted build output is
required; this is not a signature verifier for untrusted DLL files. Android's
fatal log assertion maps to deterministic process termination (exit 86).

## Build and acceptance

```powershell
cmake -S art/windows/palette -B artifacts/palette-build -A x64
cmake --build artifacts/palette-build --config Release
ctest --test-dir artifacts/palette-build -C Release --output-on-failure
./scripts/art-palette-windows-tests.ps1 -Probe artifacts/palette-build/Release/androdos-art-palette-probe.exe -Output artifacts/palette-results
```

The probe races eight first callers through the original singleton, times 73
spans, verifies all ten requested priorities independently through Win32, changes
another live thread's actual priority, tests malformed arguments and confirms
unsupported methods preserve outputs. The process harness also tests a real
decoy provider in CWD/PATH, exact fatal exit when the adjacent backend is missing,
and denial of another process's thread. Reports default to failure and retain
exit codes, stdout/stderr and hashes of the exact executable and provider.

The workflow runs these checks on Windows Server 2022/2025 x64 and Windows 11
ARM64. Results must be read from the workflow for the tested commit.

## Current boundary

This is not an ART VM and it does not execute Java. The native client can now
be reached from the engine's Android ELF resource ABI through a finite,
pointer-free integer bridge. The engine stages both trusted Windows DLLs for
the AppContainer child; only the child loads them. The guest can address only
its calling thread and fixed numeric span labels. RuntimeBinding unwinds open
spans and restores actual priority before worker completion. The native-window
bridge and general Android/JNI palette ABI remain separate.

[`ART-PALETTE-ENGINE.md`](../../../docs/ART-PALETTE-ENGINE.md) describes the
cross-CRT boundary, staged components and real isolation acceptance fixture.
Engine `doctor` advertises `art_palette_bridge` while `art` and `jni` stay false.
