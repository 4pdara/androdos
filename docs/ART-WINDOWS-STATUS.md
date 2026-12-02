# ART: first native Windows platform-service component

2 December 2026. PR #1 (standard ELF64 RELR) was merged into `main` as
`be96d83d00adee4ca7bfa3c730850ed1a9d9b9ad` after all eleven checks passed.

The next component is [`art/windows/palette`](../art/windows/palette): the
unchanged AOSP APEX palette client is compiled as native Windows code and
loads an explicit Windows implementation of five platform methods. Its four
source/header blobs match the pinned ART commit and are hash-checked by CMake.
This does not compile the host `palette_fake.cc` implementation.

## Actual operations

- Real GetThreadPriority/SetThreadPriority calls for this process's threads,
  explicit Java-to-Windows priority mapping and errno on failure.
- QueryPerformanceCounter timing with bounded thread-local nesting and atomic
  totals. This is a local timing recorder, not Android atrace or an ETW provider.
- The original client's lazy singleton, method lookup and NOT_SUPPORTED fallback
  are exercised. Unsupported methods do not overwrite output arguments.
- A private loader maps the exact original backend name to a trusted adjacent
  Windows DLL. CWD/PATH do not supply a missing backend; the original fatal path
  terminates with exact exit 86. Foreign-process thread IDs are rejected.

Local Windows x64 validation passed: 185 main-process assertions, eight
concurrent first callers, 73 real timed spans, real kernel verification of all
ten Java priority requests, missing-backend/CWD-PATH decoy and a separate
foreign-process thread control. MSVC 19.44 builds with /W4 /WX; the single
upstream function-pointer cast warning is scoped to the unchanged AOSP source.
CI additionally runs the same build and process tests on Windows 2022/2025 x64
and Windows 11 ARM64. Consult the workflow checks for results on a given commit.

## Remaining boundary

The independent engine now includes a finite bridge from Android-target ELF
to the original palette client in the AppContainer child. The new three-worker
fixture and acceptance gates are described in [ART-PALETTE-ENGINE.md](ART-PALETTE-ENGINE.md).
This does not create ART or execute Java. JNI, full bionic,
thread/stack/signal integration, memory mapping, the broader runtime dependency
closure and ordinary Android Activity lifecycle still require implementation.

The [Linux ART reference VM](ART-VM-STATUS.md) remains a separate working
baseline. Two trusted native-only APKs still run through the Windows engine;
this component does not extend that APK acceptance policy.

## x64 release priority and memory prerequisite

The first independent-engine release targets Windows x64; ARM64 product
qualification follows after x64 works. See [the release gates](RELEASE-X64.md).
The bounded Windows resource port now also supports [low-4GiB allocations](ART-LOW4G.md),
with full-range validation, shared allocation budgets and AppContainer tests.
This is not the original ART MemMap implementation or a working Windows VM.

## Original ART memory-map class on Windows x64

The [original MemMap component](ART-MEMMAP-WINDOWS.md) now builds the pinned
ART class with three explicit Windows adaptations and a real native storage
provider. It covers anonymous and private file mappings, low addresses,
ownership/partial release, permissions and original reservation transfer.
Its acceptance suite includes 64 MiB memory, RW-to-RX code publication,
private-file writes that preserve the source, 64-bit file offsets and exact
OS faults. A finite ELF adapter runs those original class operations inside
the engine's existing AppContainer. Consult its exact-commit CI evidence.

This remains a prerequisite: it does not initialize libart or execute
DEX/Java/JNI, implement full mmap/atomic replacement or create an Activity.
The finite native test adapter is not the future public Android memory ABI.
