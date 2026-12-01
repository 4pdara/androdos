# ART foundation linking

This stage moves beyond individual object compilation. It reconstructs a
specified production-source dependency graph for libartbase on a Linux build
host, and strictly links the actual Android APEX palette client for x64/ARM64.

It does not build libart, create a Java VM, execute an APK or implement the
Windows Android system layer. Linux is only the build/reference host.

## Source and link contracts

- All source files are checked against the verified source snapshot before use.
- The libartbase source list includes all 30 common/Linux production files in
  the pinned Android.bp, plus enum operators from the original generator and
  the previously generated original ART flags.
- libbase, liblog and libziparchive use explicit source lists from their pinned
  Android.bp files. fmt's production format.cc and tinyxml2 are built too.
- libbase's POSIX feature macro exposes strerror_r after its original source
  intentionally undefines _GNU_SOURCE; the original libbase source remains unchanged.
- Every shared-library and smoke-test target uses --no-undefined. Dynamic ELF
  imports still refer to actual linked runtime dependencies; these imports must
  eventually be provided by the Windows compatibility layer.
- One explicit host-only MemoryRegion header correction converts the scoped
  PointerSize enum to size_t for the aligned-access template. Its original bytes
  are preserved with original/compiled SHA-256 values. A separate compiled source
  copy is patched; the verified snapshot remains untouched, and source_modified is true
  for this profile. No source correction is applied to Android palette.
- ART library targets disable exceptions and RTTI, following Soong's default
  exception policy and art_defaults' explicit RTTI policy.
- ELF reports preserve SHA-256, machine, SONAME, needed libraries, symbols,
  symbol versions and relocation types. An existing build cache is rejected.
- The genuine Android APEX palette client is used on the host as well. No
  palette_fake implementation is used. Its dynamically requested
  libartpalette-system.so backend is not supplied or exercised.
- Source lists and flags are an explicit reconstruction, not all Soong behavior.
  ART flags remain in the previously documented test configuration.

## Checks

The Linux executable dynamically links the real foundation libraries. It checks
compiler-filter parsing, MemoryRegion load/store, MemMap allocation, read-only
protection, reset and release, file I/O, a real file mapping, deflated ZIP
extraction, and malformed ZIP rejection.

Android libraries are cross-compiled, not run on Linux. The separate Windows
x64/ARM64 job builds the existing AndroDos.Engine and passes the same-run,
hash-verified Android libartpalette.so to its inspect-elf command.
That command validates ELF structure without loading or executing guest code;
its success does not prove symbol resolution, relocations, TLS or Android
services work under Windows.

## Reproduce

Use fresh output directories. For a Linux host build, install the real
libcap-dev, zlib1g-dev, libgtest-dev, libc++-18-dev and libc++abi-18-dev packages. GoogleTest supplies only the
production FRIEND_TEST header; its test runtime is not linked. Host code uses
libc++, matching AOSP's C++ library family. Their versions
are recorded in CI. A real Android NDK is required for Android output.

```sh
python3 scripts/art-source-snapshot.py --output artifacts/art-source-snapshot
python3 scripts/art-generate-flags.py --snapshot artifacts/art-source-snapshot
python3 scripts/art-link-foundation.py --snapshot artifacts/art-source-snapshot --output artifacts/art-foundation-host --profile host-foundation --arch x64
python3 scripts/art-link-foundation.py --snapshot artifacts/art-source-snapshot --output artifacts/art-palette-x64 --profile android-palette --arch x64
python3 scripts/art-link-foundation.py --snapshot artifacts/art-source-snapshot --output artifacts/art-palette-arm64 --profile android-palette --arch arm64
```

The workflow keeps complete compiler/linker logs, original generator output,
CMake configuration, source inventories and linked binaries. Tools and system
host libraries come from the runner images and are not all hash-pinned.

The next production gate remains the complete libart graph and its real
dependencies, followed by VM bootstrap and integration with AndroDos on Windows.

## Production DEX and profile stage

The optional `host-dex` profile additionally links all 17 common libdexfile
sources plus external/dex_file_ext.cc, both libprofile sources and the original
five-header DEX enum generator output. The verified upstream source remains
unchanged apart from the already documented Linux MemoryRegion header cast.

It uses javac, d8, aapt2, zipalign and apksigner to produce real DEX and a signed
Java APK. The actual loader verifies raw DEX, APK and multidex; tests inspect
class/method/bytecode metadata and round-trip profile method identity and flags.
This is not interpretation or Java execution.

The unchanged APEX palette client loads an explicitly separate AndroDos Linux
host backend implementing timed, bounded TraceEnabled/Begin/End only. Other APIs
retain the client's NOT_SUPPORTED behavior. The contract test covers balanced
spans, invalid arguments, nesting limits, unsupported APIs and a missing backend.
This port is not Android system palette or a Windows implementation. No upstream
palette_fake.cc is used. host-foundation and android-palette retain their former
backend-free profiles.

All failures set the overall status to blocked and exit nonzero, including a
DEX acceptance failure after a successful foundation smoke test.

[Verified DEX results and reproduction](../../docs/ART-DEX-STATUS.md).
