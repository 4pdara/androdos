# Selected AOSP once/guard component port

This directory contains AndroDos port interfaces, not a complete bionic or ART
checkout. `scripts/build-engine-aosp.py` compiles these exact source files from
the bionic commit pinned in `../aosp-sources.lock.json`:

- `libc/bionic/pthread_once.cpp`
- `libc/bionic/__cxa_guard.cpp`

The two upstream files are downloaded, hash-verified and compiled without edits.
The resulting `libandrodos_aosp_once.so` is our selected-component build for an
Android ELF target. It contains those algorithms and our `futex_port.cpp`.
It is not an upstream Android `libc.so`, `libstdc++.so` or `libart.so` build.

## Explicit port interfaces

- `compat/pthread.h` declares only the once ABI. The builder verifies the actual
  upstream `pthread_once_t` and `PTHREAD_ONCE_INIT` definitions against the pins.
- `compat/endian.h` supplies LE constants; these two source files do not use an
  endian API. The loader accepts only little-endian ELF.
- `compat/private/bionic_futex.h` deliberately replaces the Linux-private header.
  `futex_port.cpp` implements only process-private untimed waits and wake-one or
  wake-all. Shared waits, clock selection, absolute deadlines and other wake
  counts return unsupported. Wake returns status, not a Linux waiter count;
  the two selected algorithms ignore that count.
- Clang's freestanding atomic definitions generate the actual CPU atomics.
  No C++ standard library or Android sysroot is linked into this experiment.

The library's only unresolved imports must be `androdos_sync_wait` and
`androdos_sync_wake`. Their Windows adapters accept managed RW memory and RW
ELF data outside GNU_RELRO. Image lifetime extends until all workers are joined.
They do not accept arbitrary host addresses or read-only/RELRO data.

## Reproducible evidence

The fixture build records:

1. An unadapted compile attempt with its real diagnostics. That test has no
   complete Android sysroot; a failure is toolchain/setup evidence, not a bionic
   source defect or a claim that the full project cannot build.
2. Adapted compiler/link commands, Clang version and object/library hashes.
3. The probe object's actual `__cxa_guard_acquire` / `__cxa_guard_release` imports,
   proving the compiler emitted calls for a function-local C++ static.
4. Exact upstream source bytes, the three component object files and notices in
   the `aosp` artifact folder. Windows artifacts include that folder too.

The Windows probe creates workers that contend on the actual upstream guard
and once implementations, checks visibility of initialized data, abort/retry,
and per-worker TLS. It also deliberately crashes or hangs an initializer in
separate negative fixtures. This does not implement C++ exception unwinding,
thread cancellation, fork, the complete futex ABI, pthread runtime or ART.

See the source lock, build report and Windows JSON evidence referenced from the
project's AOSP validation document. Run the source audit and the existing
fixture builder before `python3 scripts/build-engine-aosp.py`.
