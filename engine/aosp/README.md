# Selected AOSP synchronization component port

This is AndroDos port code, not a complete bionic/ART checkout. The builder
hash-verifies and compiles four unchanged implementation files from the bionic
commit in `../aosp-sources.lock.json`:

- `libc/bionic/pthread_once.cpp`
- `libc/bionic/__cxa_guard.cpp`
- `libc/bionic/pthread_mutex.cpp`
- `libc/bionic/pthread_cond.cpp`

`libandrodos_aosp_sync.so` combines their algorithms with our port. This is not
an upstream full libc, libstdc++ or ART build. Compilation targets Android
LP64 API 35, without a linked standard library, exceptions or RTTI.

## Explicit port interfaces

- The builder copies original pinned `bits/pthread_types.h`, `bits/timespec.h`,
  `bionic_constants.h` and `bionic_time_conversions.h` into a generated include
  directory. `compat/pthread.h` declares the selected public functions and constants.
- The mutex/condition implementation entries are renamed by explicit compiler
  defines, then hidden with an anonymous export script. `pthread_port.cpp`
  exposes checked wrappers. Upstream algorithm source bytes are unchanged;
  this is a configured port, not an unmodified full Android binary.
- Mutex/condition storage must be in managed RW memory or writable ELF data
  outside GNU_RELRO. Stack/TLS objects are currently unsupported. Attribute and
  timespec arguments may be on the stack. Process-shared and priority-inheritance
  modes are rejected, including pre-encoded states that could bypass setters.
- `futex_port.cpp` implements private wait, wake-one/all and absolute deadlines
  for CLOCK_REALTIME and CLOCK_MONOTONIC. Expired/invalid/overflowing deadlines
  return errors. Windows timeout chunks are rechecked against the selected
  clock; wall-clock chunks are at most 20 ms. Tests do not change the system clock.
  Wake returns status rather than Linux's waiter count; these algorithms ignore it.
- `libc_port.cpp` supplies minimal per-worker errno/owner identity, clock_gettime
  and memset. Owner IDs come from our resource runtime, not Linux kernel TIDs.
  This TLS record is not a bionic TCB. The target-SDK policy is fixed to 35;
  use of a destroyed mutex reaches upstream's fatal path and terminates the child.
- Windows realtime uses GetSystemTimePreciseAsFileTime with Unix epoch conversion;
  monotonic time uses QueryPerformanceCounter. The latter is not a promise of
  Linux boot-time epoch. Both return bounded signed 64-bit nanoseconds.
- Tracing is disabled. PI futex helpers reject use, and unexpected trace-format
  execution traps. LP32 allocation paths are not supported. Build-only empty
  headers do not supply general mmap, unistd, stdlib or bionic TLS services.

The exact unresolved library imports are checked: `androdos_clock_ns`,
`androdos_sync_storage`, `androdos_sync_wait`, `androdos_sync_wake`,
`androdos_thread_self`, and on x64 `__tls_get_addr`. No hidden renamed upstream
entry may appear in the dynamic export table. Imports are resolved by our explicit
registry, not a Windows DLL search. Clang generates CPU atomics directly.

## Reproducible evidence

The fixture artifact includes exact upstream source bytes, seven component/port
objects per architecture, compiler version, commands, source/object/library hashes,
unadapted compilation diagnostics and notices. The baseline compile lacks a
complete Android sysroot; its failure is setup evidence, not a bionic source bug.
The C++ probe object is checked for compiler-generated guard imports.
Windows artifacts also include the complete `aosp` evidence folder.

The old guard/once probes remain. New probes exercise contended mutex counters,
recursive/errorcheck ownership, signal/broadcast, condition relocking, monotonic
and realtime deadlines, TLS errno, mode rejection and managed-memory objects.
Separate children exercise fatal destroyed-mutex use and a held-mutex teardown
that must be stopped by the controller's deadline.

No full pthread_create/TCB, Linux syscall dispatch, robust/process-shared/PI
mutexes, cancellation, fork, static TLS, C++ exception unwinding, ART or APK
lifecycle is implemented. Native code still shares a process address space;
AppContainer is the OS boundary, not the pointer validation wrappers.

Run the source audit and fixture builder before `scripts/build-engine-aosp.py`.
See [the synchronization validation](../../docs/ENGINE-SYNC-VALIDATION.md).
