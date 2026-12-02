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
