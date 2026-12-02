# Windows x64 ART runtime port

`runtime-layout.patch` applies to the verified ART sources at
`ed6c006bd06ae060bd9698fd2cb25c4865512ec3`. It selects ART's 64-bit monitor pool
on Windows x64, preserves all 32 bits of Windows thread IDs in managed class
and mutex owner storage, and uses the original ART portability header for
memory protection constants in two GC accounting headers.

Apply it to the private source copy produced by the Windows DEX build
procedure in `docs/ART-DEX-WINDOWS.md`. Keep the verified snapshot for
comparison. The DEX provider itself does not need this patch.

```sh
repo=$(pwd)
build="$repo/artifacts/windows-dex"
port="$repo/art/windows/vm/runtime-layout.patch"
GIT_CEILING_DIRECTORIES="$build" git -C "$build/source" apply --check "$port"
GIT_CEILING_DIRECTORIES="$build" git -C "$build/source" apply "$port"
```

Clang 18 and the MinGW x64 headers compiled the patched original
`monitor_pool.cc` to COFF. A separate compile exercised the monitor pool
creation and the class initialization thread-ID accessor. Compilation of the
full runtime still requires Windows fault handling, native thread and stack
operations, the remaining memory APIs and dependencies, and the Windows
calling convention for ART assembly entry points. This stage has no linked
VM or Java execution result.

## Reproduce compilation and native thread checks

The builder verifies and builds the DEX foundation in a fresh directory, applies
this patch to its private source copy, and records each runtime compilation and
its diagnostics in `report.json`. It requires the DEX build prerequisites and
the `patch` command. Select the monitor pool to validate the current subset.
Omit `--sources` to attempt the 237 original runtime sources, including platform
and assembly sources, and collect the remaining port failures. Failed source
compilation gives a nonzero exit status.

```sh
python3 scripts/art-vm-windows-build.py \
  --snapshot artifacts/windows-art-snapshot \
  --fixtures artifacts/windows-dex-fixtures \
  --output artifacts/windows-vm \
  --sources monitor_pool.cc
```

The selected build also compiles the original ART `Thread` CPU-time methods
against `GetThreadTimes` and links `thread-probe.exe`. The original `thread.cc`
patch obtains the current stack's reserved bounds through `VirtualQuery` and
`GetCurrentThreadStackLimits`. Implicit ART stack protection is rejected during
Windows stack initialization because it requires further integration with the
moving Windows guard. The native probe exercises stack growth and preserves the
OS guard, and checks CPU accounting on eight winpthreads workers. Run it on
Windows. The DEX Windows workflow runs this probe before its existing DEX and
AppContainer checks.

Fault payloads are forward-declared in Windows runtime headers. Implementing
fault delivery and interpreting those payloads remains part of the VM port.

ART monitor inflation transfers lock ownership to a suspended thread. The
Windows port keeps the original atomic mutex implementation and supplies its
private waits through `WaitOnAddress`, `WakeByAddressSingle` and
`WakeByAddressAll`. Condition signaling increments the original sequence and
wakes the selected waiters while the guard remains held. They reacquire the
original ART guard after waking. Relative deadlines are rounded up to Windows
milliseconds and long waits retain their deadline across timeout chunks.

The selected CI compilation includes `base/mutex.cc`, `monitor.cc`,
`monitor_pool.cc` and `interpreter/interpreter.cc`, followed by the Windows
thread and wait implementations. The builder also applies the existing frozen
JNI and runtime-image security backports with their source and result hashes.
The native probe covers value mismatch, timeout, and single/all wake operations.

The JNI and heap compilation targets retain the existing security backports.
Windows heap reset uses the original `MemMap::MadviseDontNeedAndZero` path,
which clears the mapping through ART's existing Windows implementation.
The AOSP assembly-definition generator runs with the Windows target compiler
and emits the native layout constants before compilation.
