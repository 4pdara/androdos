# AndroDos independent engine: native ELF execution and guest resource ABI

This directory is our own implementation. It does not launch, download or
link against any external Android engine (emulator, VM or third-party runtime). It is a bounded native execution
foundation with a verified native-only NativeActivity APK fixture path.

The selected architecture is to connect AOSP's ART and Android framework to
Windows through our native compatibility layer. The manager remains C#;
the first native modules are C++20 and a small x86-64 ABI bridge. No Android
system image, Linux VM or WSL instance is booted. ART itself was not connected
in this milestone (Updated 7 December: ART and the Android Framework now run in
the engine's `run-app` mode; see the main README and docs/CODEX-HANDOFF.md).

## Native-only APK execution

Two APKs built and v2-signed with official Android SDK/NDK tools now run through
our own NativeActivity entry, finite native-window/log adapters and AppContainer
child on Windows x64 and ARM64. The actual window is read back and every RGB
pixel is checked against the selected APK program. No external compatibility
engine is used.

The APK launcher accepts only compiled-in hashes for these two development
fixtures. ART, JNI, Java/Kotlin/DEX, assets, general Android services and arbitrary
APKs are unsupported. The finite demo window lives for about 1.5 seconds; it is
not the existing desktop library manager or a public beta.

[Execution evidence and runnable bundles](../docs/NATIVE-APK-VALIDATION.md) ·
[Independent security review](../docs/NATIVE-APK-SECURITY-REVIEW.md)

The original probe ABI below remains distinct from this standard NDK path.
Native mode accepts only the finite providers/API names and validated optional
GNU versions; probe mode retains its earlier fail-closed version policy.

## Implemented boundary

- Bounded ELF64 little-endian ET_DYN parser, x86-64 and AArch64 headers.
- Windows image mapping, a bounded 32-module dependency graph, breadth-first
  symbol lookup and eager RELA/PLT binding. Supports RELATIVE, ABS64,
  GLOB_DAT and JUMP_SLOT for x86-64/AArch64, undefined weak references,
  default interposition and local protected/hidden definitions.
- Standard ELF64 RELR (DT_RELR/DT_RELRSZ/DT_RELRENT): address entries and
  consecutive 63-word bitmaps, decoded before RELA. Implicit addends are read
  from the original image, including zero-filled BSS. RELR and RELA share
  overlap detection and the 65,536-relocation per-module budget. This is a
  loader prerequisite; ART/Java execution on Windows was still unsupported then (it runs now).
- Dependency-first DT_INIT and no-argument DT_INIT_ARRAY execution, after
  validating every initializer and every relocation in the complete graph.
- Executable/read/write page protection and read-only GNU_RELRO after binding.
  Dependencies come only from the selected file's directory, using strict
  basenames and matching SONAMEs. No environment or Windows DLL lookup.
- The x86-64 System V to Windows callback bridge preserves the Windows
  nonvolatile registers. ARM64 tests use an integer/pointer-only ABI subset,
  with the guest built to reserve x18 for Windows.
- Per-run AppContainer profiles, restricted file DACLs and low labels,
  no network capabilities (since A7, `run-app --internet` grants `internetClient` to an app that requests INTERNET), an explicit inherited-handle list and an
  environment allowlist.
- `run-app` runs from one read-only copy of the runtime for all apps of a data folder, checked
  whole at every start, and logs where the start's time went: [SHARED-RUNTIME.md](SHARED-RUNTIME.md).
- Suspended child creation, parent-side token SID verification, assignment
  to a kill-on-close job with one-process and memory limits, then resume.
- Timeouts, guest crashes and invalid guest input are errors. There is no
  unrestricted guest-execution fallback.

Baseline probes are compiled for an Android ELF target without a bionic
runtime; the selected-component experiment below adds five upstream bionic
source files. The probes use our small **test ABI**, not JNI or Android syscalls. Its callback performs real Windows file I/O inside the restricted
child. The loader does not yet support static TLS, symbol versions, finalizers, cyclic
dependencies, APS2/legacy Android RELR, Linux syscalls, JNI, ART, Android services,
Activities, graphics or APK launch in probe mode. The NativeActivity fixture path is described above. Unsupported dynamic features and relocation types fail explicitly.

## Native ELF TLS milestone

The loader supports bounded PT_TLS templates and STT_TLS symbols. x64 probes
use General Dynamic DTPMOD64/DTPOFF64 with our __tls_get_addr ABI bridge;
ARM64 probes use TLSDESC and a register-preserving resolver. Each attached
Windows thread owns independent aligned initialized and zero-filled blocks.
Templates are copied after relocations so initialized pointers remain valid.
The engine does not replace the Windows thread pointer; ARM64 guest code
reserves x18. No TLS exception is unwound through guest code.

Limits: 256 KiB per TLS module, 1 MiB of templates per graph, eight attached
contexts, and 16,384 ARM64 descriptors. The current graph is fixed. Initial
Exec / Local Exec layouts, bionic TCB slots, full guest pthread runtime, late dlopen,
C++ TLS destructors, emulated TLS and undefined weak TLS are unsupported.
Direct static TLS instruction sequences are outside the supported ABI.

`probe-tls.so` and `libandrodos_tls.so` exercise real compiler-generated TLS
across the main thread and three concurrent Windows worker threads. The
ARM64 canary checks x1-x17, v0-v31 and NZCV across a descriptor call. Invalid
module/offset lookups terminate only the restricted child. Portable storage
tests also exercise eight-context limits and 1,000 attach/detach cycles.

Source review is pinned in `aosp-sources.lock.json`. CI verifies twenty-four source
file hashes with `scripts/audit-engine-aosp.py`. The selected-component build
described below compiles five upstream sources; full ART/bionic are not built. Native TLS fixtures use an Android API 35 target without libc.
See [AOSP requirements](../docs/AOSP-BRINGUP.md) and
[verified TLS results](../docs/ENGINE-TLS-VALIDATION.md).

## Guest-initiated resources

The experimental `resource.h` ABI now lets ELF code allocate/protect/free
anonymous Windows memory, create and join workers, and wait/wake on a managed
32-bit word. The host attaches each worker to its resource and TLS contexts
before reporting create success. Worker IDs are opaque counters, not HANDLEs.
The explicit export registry is not a Windows DLL symbol search.

ELF preparation validates all relocations and initializer targets first.
`Image::initialize()` runs only after the host binds the resource runtime, so
constructors can call the resource ABI. Teardown joins workers before freeing
managed memory and before unloading ELF images. A blocked teardown is bounded
by the controller's job/15-second child deadline; no TerminateThread is used.

Memory is tracked by allocation and page protections. W+X is rejected. Wait
leases and live managed-code entry leases block protect/unmap of their region.
RW -> RX changes flush the instruction cache. The guest tests actually execute
a tiny same-architecture function returning 19, including in a spawned worker.
Other fixtures attempt RO/freed writes and leave a worker hanging; they must
fail, while the test controller continues to its next invocation.

Limits: 4 KiB pages, 4 MiB per allocation, 16 MiB and 16 allocations per arena,
seven live workers and sixteen unreaped IDs, public waits/joins up to 5 seconds.
These probe limits are not production Android budgets. Partial unmap, mapped
files, full guest pthread runtime/cancellation and Linux syscall dispatch
remain unimplemented. `androdos_wait` permits spurious wakeups, and wake returns
status rather than a waiter count. Native code shares a process address space;
AppContainer remains the OS boundary.

[Verified resource results](../docs/ENGINE-RESOURCES-VALIDATION.md) record
39 integration cases per Windows platform, including worker-side file denial,
TLS separation, constructor-created workers and automatic resource cleanup.

## Compiled AOSP synchronization components

Five unchanged pinned bionic sources (`pthread_once.cpp`, `__cxa_guard.cpp`,
`pthread_mutex.cpp`, `pthread_cond.cpp` and `pthread_key.cpp`) are compiled with our explicit port
into `libandrodos_aosp_sync.so`. Original LP64 types are copied from pinned
headers. Checked wrappers expose private, non-PI mutex/condition operations;
renamed implementation entries are hidden. The minimal owner/errno TLS record
is not a full bionic TCB. [The port contract](aosp/README.md) describes supported
storage, realtime/monotonic deadlines, target-SDK fatal policy and exclusions.

Guard/once probes exercise compiler-generated local static initialization,
contention, abort/retry and TLS. Mutex/condition probes exercise counters,
ownership errors, recursive locks, timed waits, signal/broadcast and relocking.
Separate children must fail on destroyed-mutex use and held-mutex teardown.
The library imports only the explicit resource/clock/storage callbacks plus
x64's TLS resolver. There is no standard library or Linux syscall dispatch.

Source bytes, compiler version, commands, baseline diagnostics and nine
component/port object hashes per architecture are packaged in the artifacts.
All 50 integration cases passed on each of the three Windows platforms.
[Verified synchronization results](../docs/ENGINE-SYNC-VALIDATION.md) extend
[the earlier once/guard evidence](../docs/ENGINE-AOSP-VALIDATION.md). Full
bionic, ART, APK lifecycle, robust/PI/shared mutexes, cancellation, fork and
C++ exception unwinding remain unsupported.

## Thread keys and normal-exit cleanup

The original AOSP key algorithm now runs with per-thread key storage and its
four-round destructor policy. Our limited pthread_create/join/self/equal port
uses resource workers with default joinable behavior. Non-null attributes and
detach are rejected. Before worker done is published, an executable validated
port hook runs key destructors while TLS and resources remain bound. The main
thread is cleaned after workers and before managed memory/TLS teardown.

[Thread lifecycle validation](../docs/ENGINE-THREADS-VALIDATION.md) covers key
capacity, deletion/reuse across threads, destructor rearming, default joinable
workers, limits and crashing/hanging cleanup. This is not the Linux pthread
create/exit implementation, a full bionic TCB, pthread_exit/cancel or C++ TLS
destructors. ART is still absent; the separate native-only APK path is described above.

## Running

Build on a Windows developer machine with CMake 3.26+ and MSVC:

```powershell
cmake -S engine -B build-engine -A x64
cmake --build build-engine --config Release
# Download/extract CI's engine-elf-fixtures to artifacts/engine-fixtures first.
ctest --test-dir build-engine -C Release --output-on-failure
build-engine/Release/AndroDos.Engine.exe doctor
build-engine/Release/AndroDos.Engine.exe inspect-elf artifacts/engine-fixtures/probe-x64.so
build-engine/Release/AndroDos.Engine.exe self-test artifacts/engine-fixtures/probe-x64.so
```

Use `-A ARM64` and the ARM64 fixture on Windows ARM64. CI builds the
freestanding fixtures on Ubuntu with `scripts/build-engine-fixtures.py`,
records their hashes and compiler commands, and runs them on Windows 2022,
Windows 2025 and native Windows 11 ARM64. No guest stage from another
compatibility engine is used.

`self-test` creates only synthetic files in a temporary workspace. A native
positive control proves that the host and peer files exist and can be read
by the ordinary user. The ELF then writes and reads its own file in an
AppContainer, attempts both forbidden reads and must receive access denied.
The test also checks that an intentionally inheritable but unlisted file
handle and a synthetic secret environment variable do not reach the child.
The native positive control intentionally receives those two synthetic
inputs first, proving that the detectors actually observe them when present.
Profiles and the successful test workspace are removed.

The Windows integration suite also tests malformed headers, wrong machine,
writable-executable segments, unsafe or missing dependencies, a missing entry,
out-of-bounds and unsupported relocations, a crashing ELF and an infinite-loop ELF. A successful controller `doctor`
afterwards is distinct from success of those guests.

The linked fixture has three real shared objects, with a transitive dependency,
imports of functions and data, an ABS64 addend, an unresolved weak symbol,
default symbol interposition, a protected definition and four initializer calls.
Its expected result is 297. The smoke suite also changes the weak import to a
strong import, removes a dependency, corrupts initializer pointers and tries to
write into RELRO. These must fail; merely starting a process is not success.

Memory limits are 32 MiB per file, 64 MiB total source files, 64 MiB per image,
128 MiB total ELF images, 65,536 symbols/relocations per module and 4,096 total
initializer calls. Copied symbol names are limited to 1 MiB per module and
4 MiB per graph, with graph-wide caps of 131,072 symbols and 262,144 relocations.
The child job additionally limits process memory to 256 MiB.
These are test-runtime limits, not a production Android compatibility contract.

## Next engine milestones

1. Extend the loader and Linux ABI only against bounded, versioned bionic
   and ART requirements. Connect the resource implementation to a verified bionic/POSIX contract, add static TLS and syscalls with real guest tests; extend the bounded linker
   against the pinned build rather than claiming a complete ELF implementation.
2. Extend the pinned selected-component builds toward ART bring-up. Run ART Java code inside
   this boundary, including file and peer-denial controls.
3. Extend the now-verified native-only APK path to Java/framework lifecycle,
   full onCreate/onResume behavior, visible Android views and real input.
4. Add brokered files, network, WebView, devices and broader compatibility
   scenarios while preserving the same OS boundary.

The existing external-engine application manager is a separate legacy
path. These native results must never label APKs launched by that path as
sandboxed, or be treated as a safety certification for banking apps.

Primary platform references:
- https://learn.microsoft.com/en-us/windows/win32/secauthz/appcontainer-isolation
- https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-updateprocthreadattribute
- https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects

ELF ABI references:
- https://gabi.xinuos.com/elf/08-dynamic.html
- https://github.com/ARM-software/abi-aa/blob/main/aaelf64/aaelf64.rst
