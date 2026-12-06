# ART source-build experiments

> **Note (6 December 2026):** the paragraphs below describe the first Linux
> bring-up stage. The `art` directory now also holds the Windows runtime:
> [`windows`](windows) (the ART port, libcore, Framework JNI and Win32 windows)
> and [`framework`](framework) (the Framework on Windows and its local system
> services). Together with the engine they run APKs on Windows inside an
> AppContainer. Current state: [README](../README.en.md).

This directory is a separate ART bring-up experiment. It does not change the
native engine or provide a Java/APK runtime.

A subsequent [production DEX/profile stage](../docs/ART-DEX-STATUS.md) strictly
links libdexfile and libprofile and exercises their original APIs against real
SDK-built DEX/APK files. It remains a Linux reference stage, without a Java VM
or Windows ART execution.

The lock verifies the full ART archive at Android 16 r1 before selecting its
production tree (test and benchmark directories omitted), plus real dependency
subtrees. Fourteen canonical archive hashes cover 3,741 materialized source
files. A separate lock adds 66 xsdc/APEX/Commons CLI files, each verified against
both a Git blob ID and SHA-256. Gitiles transport compression metadata is not
assumed reproducible.

Three original generators are used:
- `asm_defines.cc` -> target assembly -> original `make_header.py`, producing
  target-specific layout definitions from actual C++ structures.
- The SHA-256-pinned upstream `aconfig` tool and original ART declarations.
  This experiment explicitly uses **test mode**, without release flag values.
- Original `xsdc` Java sources (Android 16 r1), built with the original Apache
  Commons CLI 1.2 dependency, generate `com_android_apex.h` and its actual parser
  and enum implementations from `ApexInfoList.xsd`. The package, writer, tinyxml
  and root options follow `apex-info-list-tinyxml` in the pinned APEX Android.bp.
  The input lock pins every source file's size and Git blob object ID before use.
  Both generated C++ implementations are compiled separately for each target and
  their results participate in the diagnostic gate. Native host builds also link
  them with the pinned tinyxml2 implementation and run metadata, optional-field,
  writer round-trip, malformed XML and wrong-root checks. Android cross builds
  compile the implementations without attempting host execution. This tests the
  non-validating upstream parser, not full XSD validation. No APEX service is supplied.

The compiler profiles are Linux host x64, Android ELF x64/API 35 with a genuine
NDK, and Windows Native x64/ARM64 with ClangCL. Windows Native is an exploratory
PE route; it neither changes the selected ELF architecture nor tests ART loading
in the existing engine.

The driver compiles twelve genuine translation units individually. It completes
unambiguous missing **ART-owned** header paths using the verified source manifest,
retaining every attempt and include-path adjustment. It supplies no empty
headers, fake implementations or replacement success results.

Two explicit host-only adaptations support modern glibc: runtime const
signal-stack initialization and a size_t cast for PTHREAD_STACK_MIN. Original
and compiled source hashes are retained. Android source files are not patched.

The CMake experiment selects a documented CMC/TLAB/generational/8 KiB stack-gap
profile. It does not reproduce all Soong flags or build the complete module.
A compiled object is distinct from libart linking, VM bootstrap and Java/APK
execution. Failed source compilation makes the experimental workflow red.

On a Linux build host:

```sh
python scripts/art-source-snapshot.py --output artifacts/art-source-snapshot
python scripts/art-generate-flags.py --snapshot artifacts/art-source-snapshot
python scripts/art-generate-apex.py --snapshot artifacts/art-source-snapshot
python scripts/art-build-probe.py --snapshot artifacts/art-source-snapshot --output artifacts/art-host --arch x64
python scripts/art-build-probe.py --snapshot artifacts/art-source-snapshot --output artifacts/art-android --arch x64 --android
```

For Windows, download that source snapshot (including generated flags), then run
the probe with x64 or arm64. Logs and compact reports remain available through
GitHub Actions. Toolchain versions are recorded, not all pinned.

[Results, limitations and next gates](../docs/ART-BRINGUP-STATUS.md).
