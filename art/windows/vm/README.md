# Windows x64 ART runtime port

`scripts/art-vm-windows-build.py` builds the verified DEX foundation in a fresh
directory, applies `runtime-layout.patch`, `runtime-platform.patch` and `runtime-thread.patch` to its private source
copy, applies
the existing frozen JNI/runtime-image security backports, then applies
`runtime-link.patch`, and runs the original
AOSP assembly-layout generator with the Windows target compiler. The source
revision is `ed6c006bd06ae060bd9698fd2cb25c4865512ec3`.

Build the subset used by CI with the DEX build prerequisites and `patch`
and LLD 18 installed. The compiler, sysroot and GoogleTest header arguments match those
of `scripts/art-dex-windows-build.py`. `--elf-header` defaults to the installed
`/usr/include/elf.h`. The builder copies this file-format metadata header alone
into a private include directory, checks that its only include is `stdint.h`,
and records its hash. Integer types come from the Windows sysroot. The host
Unix include directory is never added to the cross compiler's include paths.

```sh
python3 scripts/art-vm-windows-build.py \
  --snapshot artifacts/windows-art-snapshot \
  --fixtures artifacts/windows-dex-fixtures \
  --output artifacts/windows-vm \
  --sources monitor_pool.cc base/mutex.cc monitor.cc \
    interpreter/interpreter.cc interpreter/interpreter_switch_impl0.cc \
    jni/jni_internal.cc gc/heap.cc fault_handler.cc arch/x86/fault_handler_x86.cc \
    thread.cc thread_list.cc
```

The expanded CI selection compiles 35 original runtime translation units, eight Windows platform
units and the Windows replacement for the foundation memory-barrier object. `report.json` retains each command, source/object
hash, failure, security backport and generated layout header. Omit `--sources`
to attempt all 237 sources in the runtime profile and collect the remaining
port failures. Failed compilation gives a nonzero exit status.

Run the resulting `thread-probe.exe` on Windows. It exercises stack growth,
preservation of the OS guard page, thread CPU accounting across eight workers,
wait value mismatch, relative and absolute realtime deadlines, and single/all
wake operations. Absolute waits recheck the wall clock across bounded native
timeout chunks. It also exercises native thread enumeration, CPU/priority
snapshots, invalid-ID output preservation, and the existing five-level Windows
policy for Java priorities 1 through 10. Tests compare the resulting priorities
with Windows kernel queries and restore them afterward. The exception-stack check requests and queries Windows' native stack guarantee
and verifies that the moving guard remains intact. The lower stack bound
advertised to ART excludes that guarantee and the terminal OS guard page,
before ART adds its own overflow-throw reserve. The OS owns this monotonic
reserve across ART detach/reattach and releases it when the OS thread exits.
System clock changes are not applied by the probe. Native/managed stack-overflow
recovery is not exercised. The DEX
Windows workflow runs this probe before its DEX and AppContainer acceptance.

## Platform changes

The patch selects the 64-bit monitor pool on Windows LLP64 and preserves all
32 bits of Windows thread IDs in managed class and mutex owner storage. The
original `Thread` CPU-time methods use `GetThreadTimes`. The `thread.cc` patch
obtains the current stack reservation through `VirtualQuery` and
`GetCurrentThreadStackLimits`.

ART monitor inflation transfers lock ownership to a suspended thread. Windows
keeps ART's atomic mutex algorithm and supplies its private waits through
`WaitOnAddress`, `WakeByAddressSingle` and `WakeByAddressAll`. Condition signaling
increments the original sequence and wakes the selected waiters while the guard
remains held. They reacquire the original guard after waking. Relative deadlines
are rounded up to milliseconds and preserved across long timeout chunks.

Memory protection uses the existing Windows MemMap backend. Heap reset uses
the original `MemMap::MadviseDontNeedAndZero` implementation, which clears the
mapping on Windows. Process scheduling jitter uses the Windows process ID as
its stable seed.

## Native fault delivery and thread identity

`fault-probe.exe` exercises real access violations from protected pages, native
Windows PC/SP extraction through ART's `FaultManager` interface, nested fault
chaining, eight simultaneous callbacks, and handler removal while a callback is
active. Run it on Windows. The adapter registers `EXCEPTION_ACCESS_VIOLATION`
with Vectored Exception Handling and supplies a record containing the original
Windows exception code, access kind and fault address. ART retains its generated
code range and thread-state filtering. Unclaimed exceptions continue through
the Windows handler chain.

The per-thread recursion guard uses native PE TLS. The executable is linked
with LLD. GNU ld 2.41 adds erroneous `HIGHLOW` base relocations to Clang's
section-relative TLS instruction offsets; ASLR then corrupts the offset on
Windows. The builder rejects these relocations and retains high-entropy ASLR
and NX. Its report records the linker version and image check. `Thread::Current` on Windows
uses native PE TLS, initialized during ART startup and assigned or
cleared at attach/detach. Both C++ and COFF assembly lookups are allocation-free
on unattached threads.
Windows startup state is atomic. The Windows CPU initializer preserves GS as
the OS TEB and initializes ART's self field. The containing image is pinned for
the process lifetime, following ART's existing `RTLD_NODELETE` lifetime contract,
and owns the native PE TLS storage. The probe verifies thread isolation,
unattached lookup, TEB identity and preservation of the caller's last-error value.

Removal disables new callback dispatch, unregisters the vectored handler and
waits for active callbacks before ART deletes handler data. A callback receives
`ERROR_BUSY` if it attempts to install or remove delivery itself. Process-wide
code-range publication uses `FlushProcessWriteBuffers`; supported operations
are recorded by the original `membarrier` interface.

## Remaining runtime work

Implicit ART stack protection is rejected during Windows stack initialization
while integration with the moving OS guard remains incomplete. Full thread
bootstrap execution, ELF/unwinder and native-library loading dependencies, remaining
memory operations and ART assembly calling conventions still require work.
Managed null, stack-overflow and suspension recovery await the VM and assembly
port. There is no linked Windows ART VM or Java execution result at this stage.

The original thread and thread-list sources now compile, including their native
TLS attach/detach bindings. Compilation does not execute those bindings or
resolve their remaining unwinder/runtime dependencies. Implicit ART stack
protection returns an explicit unsupported result on Windows and is rejected
at stack initialization. Windows scheduler dumps report native priorities and
100 ns CPU ticks rather than querying Linux procfs.

## VM link integration in progress

The `codex/art-windows-vm-link` branch adds owned runtime mmap/munmap/mprotect/
madvise operations using the existing MemMap ledger. Anonymous discard uses
Windows decommit/recommit and restores the original protection runs; it does
not claim that MEM_RESET guarantees zero. Foreign allocations, holes, executable
discard and unsupported file discard are rejected. The public DEX DLL ABI is
unchanged.

The hosted library adapter handles PE modules only, with references shared
across local/global handles, per-thread diagnostics and real NODELETE retention.
Bare names resolve beside the VM image, and Windows dependencies search that
module directory and System32. Relative paths and CWD/PATH fallback are rejected.
This does not load Android ELF JNI libraries or implement their ABI bridge.

Manual CI also builds `abi-probe.exe`. It compares C++ and COFF-assembly PE TLS
reads during forced shared-core context switches and native access violations,
and exercises six integer/two floating-point SysV arguments across a Windows
API call. It preserves Windows' GS/TEB ownership. This exercises a transition
mechanism, not ART quick-entrypoint assembly or a VM launch.

An earlier FS-base experiment was rejected after both Windows 2022 and 2025
reported 16,008 FS isolation errors across 15,995 successful thread switches,
with zero ABI-call errors and eight recovered hardware faults. Evidence:
https://github.com/4pdara/androdos/actions/runs/46992105413 . FS is not an ART
thread register in the Windows implementation.

Native Windows qualification passed on both Windows 2022 and 2025 at
`6baaf2409f486251d8dc8ce758be4867654f596b`:
https://github.com/4pdara/androdos/actions/runs/46993599971 . Each host verified
15,995 successful shared-core switches, eight ABI-probe faults, 24 memory checks
and 1,065 loader checks including 1,024 concurrent loads. Existing fault/thread,
DEX and engine/AppContainer checks also passed. This qualification precedes the
expanded original-source patch and native stack probe; those need their own
qualification at the final source SHA.

`runtime-link.patch` connects original memory/allocator, class-linker, JavaVM,
thread-pool and runtime sources to these platform services. It applies only
after the exact-hash security backports, including the JNI fix, have completed.
Its input and output hashes are recorded separately. Windows thread pools use
OS-owned guarded stacks instead of mappings supplied to pthread_attr_setstack.
The Windows native stack adapter captures real current-thread PE frames; it
explicitly reports remote-thread, supplied-context and managed-frame unwinding
as unavailable. The standalone stack probe checks these boundaries.

The current source selection remains a compilation closure, not a Windows VM
link manifest. The diagnostic compiler flags still select CMC, which is not a
launchable Windows GC profile: its userfaultfd collector is Linux-specific and
Windows fault-manager startup rejects it. A first Windows interpreter VM needs
a consistent SS/MS profile across all objects, explicit rejection of unsupported
collector/JIT/zygote options, the full original dependency closure, generated
operators, ported quick/JNI assembly and a Windows launch target. None of these
platform probes satisfies VM or Java acceptance.

## Interpreter profile and expanded TLS assembly

The Windows VM builder now defaults to `--collector SS`, forwarding that choice
to its private DEX foundation and disabling generational GC consistently. The
standalone DEX builder retains its own CMC default. `--collector CMC` on the VM
builder remains diagnostic; Windows cannot launch its userfaultfd collector.
SS compilation is not evidence that a collector has run.

`port_assembly.py` consumes COFF assembly expanded by LLVM MC 18. It replaces
original ART GS field accesses with native PE TLS accesses through the standard
Windows TEB TLS vector, preserving FS/GS ownership, scratch registers, source
RSP and comparison flags. Unsupported operations and CFA expressions are
rejected. Temporary CFI changes restore the original state. The native field
fixture covers RSP/RBP CFA modes, 32/64-bit destinations, scratch-register loads
and stores, source RSP and memory push. Its storage is a layout fixture, not an
ART Thread object. The ABI fixture also checks a 16-byte structure return via a
compiler-generated SysV-to-Windows adapter.

These expanded fixtures are cross-built but await Windows qualification at the
new source SHA. They do not execute ART quick entrypoints, create a VM or run
Java. Porting the full original entrypoints and core native libraries remains
in progress.
