# AndroDos independent engine: native foundation

This directory is our own implementation. It does not launch, download or
link against Gesher, Win.apk or Andruna. It is an initial native execution
foundation, not an APK runtime yet.

The selected architecture is to connect AOSP's ART and Android framework to
Windows through our native compatibility layer. The manager remains C#;
the first native modules are C++20 and a small x86-64 ABI bridge. No Android
system image, Linux VM or WSL instance is booted. ART itself is not connected
in this milestone.

## Implemented boundary

- Bounded ELF64 little-endian ET_DYN parser, x86-64 and AArch64 headers.
- Windows image mapping, symbol lookup for an explicit test entry,
  symbol-free RELATIVE relocations, executable/read/write page protection.
- The x86-64 System V to Windows callback bridge preserves the Windows
  nonvolatile registers. ARM64 tests use an integer/pointer-only ABI subset,
  with the guest built to reserve x18 for Windows.
- Per-run AppContainer profiles, restricted file DACLs and low labels,
  no network capabilities, an explicit inherited-handle list and an
  environment allowlist.
- Suspended child creation, parent-side token SID verification, assignment
  to a kill-on-close job with one-process and memory limits, then resume.
- Timeouts, guest crashes and invalid guest input are errors. There is no
  unrestricted guest-execution fallback.

The test fixture is compiled for an Android ELF target, without bionic or
other dependencies. It uses our small **test ABI**, not JNI or Android
syscalls. Its callback performs real Windows file I/O inside the restricted
child. The loader does not yet support dependencies, TLS, constructors,
general symbol relocations, Linux syscalls, JNI, ART, Android services,
Activities, graphics or APK launch. Unsupported features fail explicitly.

## Running

Build on a Windows developer machine with CMake and MSVC:

```powershell
cmake -S engine -B build-engine -A x64
cmake --build build-engine --config Release
ctest --test-dir build-engine -C Release --output-on-failure
build-engine/Release/AndroDos.Engine.exe doctor
build-engine/Release/AndroDos.Engine.exe inspect-elf probe-x64.so
build-engine/Release/AndroDos.Engine.exe self-test probe-x64.so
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
writable-executable segments, unsupported dependencies, a missing entry,
out-of-bounds and unsupported relocations, a crashing ELF and an infinite-loop ELF. A successful controller `doctor`
afterwards is distinct from success of those guests.

## Next engine milestones

1. Extend the loader and Linux ABI only against bounded, versioned bionic
   and ART requirements. Add TLS, dependencies, symbol resolution and
   syscalls with real guest tests.
2. Pin AOSP sources and produce our own builds. Run ART Java code inside
   this boundary, including file and peer-denial controls.
3. Start a real APK through the framework lifecycle and prove onCreate and
   onResume, then a visible Android frame and input.
4. Add brokered files, network, WebView, devices and broader compatibility
   scenarios while preserving the same OS boundary.

The existing external-engine application manager is a separate legacy
path. These native results must never label APKs launched by that path as
sandboxed, or be treated as a safety certification for banking apps.

Primary platform references:
- https://learn.microsoft.com/en-us/windows/win32/secauthz/appcontainer-isolation
- https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-updateprocthreadattribute
- https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects
