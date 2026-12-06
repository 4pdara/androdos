# Signed APK Java inside the Windows engine AppContainer

Qualified on 3 December 2026 in [run 47115983654](https://github.com/4pdara/androdos/actions/runs/47115983654),
source `5bab1d0cd6948b02674540521cb9d34cf54beaf0`. Both Windows Server 2022
(build 20348) and Server 2025 (build 26100) x64 completed the full gate.
This is actual execution through original AOSP ART in the independent engine,
with no external Android engine (emulator, VM or third-party runtime).

| Evidence | Result on each Windows host |
| --- | --- |
| Original ART VM | Created inside the engine worker's AppContainer; real JNI VM list checked |
| Signed APK methods | `Bootstrap.answer()` returned 42; four varying `add()` cases passed |
| Java arrays/exception | Arrays hash loop and NumberFormatException passed |
| Frozen JNI regressions | Both abstract-class allocation cases rejected with InstantiationException |
| Heap and GC | 33,554,432 bytes allocated through JNI; real semispace collections completed |
| VM shutdown | DestroyJavaVM returned successfully and the JNI VM list became empty |
| Windows libcore | 568 constants, processor count, exact file size, read/write checks, missing/empty paths, canonicalization and Java stderr passed |
| Isolation | Parent verified the worker SID; host/peer reads returned access denied; unlisted handle stayed hidden |
| Negative controls | Ordinary-token worker and DLL entry refused VM startup; changed APK digest rejected |
| Existing regression gates | 17 standalone DEX cases, 59 engine/AppContainer cases, native ABI/TLS/fault/wait/memory/loader/unwind and allocator controls passed |

The [machine-readable record](validation/windows-art-java-2026-12-03.json)
contains per-host engine/report hashes, APK/certificate hashes and actual result
fields. Download `art-dex-results-windows-2022` and
`art-dex-results-windows-2025` from the run for original reports/logs; the
`art-dex-windows-build` artifact contains the source-built runtime and provenance.
Build reports continue to say `art_vm_created=false` and `java_executed=false`:
only the separate Windows execution reports prove those capabilities.

The native build compiled the complete 244-unit Windows interpreter profile,
593 hosted Java/ICU/support units and seven genuine boot jars. Important fixes
preserve ART's dlmalloc arena contract, select its existing D8 String layout,
map original ICU data read-only with Unicode APIs, and query file metadata and
canonical paths through admitted handles. winpthreads' cleared-key destructor
case is accepted only with an already-cleared native PE TLS attachment; original
nonnull missing-detach checks remain. Each native pthread probe observed one
null callback after clearing the key, while the retained-value control also passed.

To reproduce after merging:

```bash
gh workflow run art-dex-windows.yml --ref main
```

Or run the Windows gate against the downloaded build artifact and a locally
built x64 engine:

```powershell
python scripts/art-vm-windows-tests.py --engine build-engine/Release/AndroDos.Engine.exe --native-build artifacts/windows-java-native --fixtures artifacts/windows-dex-fixtures --output artifacts/windows-java-results
```

The APK was signed and verified by official Android tools during fixture
creation; the engine snapshots and pins those exact bytes. This is not a general
runtime APK signature verifier. The runtime is staged read-only and exposes a
limited trusted-fixture test command, not a general application launcher.

Ordinary Android Activity/framework UI, Google services, general Android
identity/filesystem/network compatibility, arbitrary native JNI libraries and
Windows ARM64 ART Java remain unqualified. Managed runtime daemon startup,
collection and shutdown passed; this is not a complete app-thread scheduling or
stress matrix. Runtime diagnostics still warn about unsupported thread-name/CPU
telemetry. Physical Windows 11 hardware, installers and release stability remain
separate gates in [RELEASE-X64.md](RELEASE-X64.md).
