# AndroDos native APK security and execution review

Reviewed on 2026-12-01 by a separate security-review agent. The primary implementation agent integrated the fixes; the reviewer independently fetched the committed source and CI logs.

Actual native-only APK execution passed on Windows x64 and ARM64. No open P1 issue was identified within the compiled, approved development-fixture scope. This is a source and evidence review, not general APK compatibility certification or a penetration-test certification.

## Reviewed revisions and evidence

- Runtime: [45b05cdd337bf55557ba8d79a0acef5b5042da2c](https://github.com/4pdara/androdos/commit/45b05cdd337bf55557ba8d79a0acef5b5042da2c).
- Legacy regression: [91a60d931c6eb19a8bd6327614a6627cca549d50](https://github.com/4pdara/androdos/commit/91a60d931c6eb19a8bd6327614a6627cca549d50).
- Follow-up source: [bb2ad05b90fa3535d489c7fce597642542ec3df3](https://github.com/4pdara/androdos/commit/bb2ad05b90fa3535d489c7fce597642542ec3df3): capability metadata, package evidence filtering and accurate test labels.

[Native APK run 46739985501](https://github.com/4pdara/androdos/actions/runs/46739985501) passed all five jobs. The reviewer independently fetched [x64 execution logs](https://github.com/4pdara/androdos/actions/runs/46739985501/job/142975231450) and [ARM64 execution logs](https://github.com/4pdara/androdos/actions/runs/46739985501/job/142975231418).

| Check | Result |
|---|---|
| Portable actual-NDK and parser-only version metadata | 44 checks per ABI, with sanitizers |
| ZIP/binary Android manifest | 22 cases per Windows architecture |
| Real signed APK execution | A and B passed on both architectures |
| Authentication negatives | Five rejected before engine invocation per architecture |
| Native runtime negatives | Six rejected for expected reasons per architecture |
| Rendering | Every captured RGB pixel matched its selected APK program |

BMP SHA-256 matched across architectures: A `e85e09fff0225355c3fb003bb38d977823c594187973bef91f12859c33e1715b`, B `b516ab796c1ce3b48c2cfe23edc0499c499212f70807371c5c4014d736f49525`.

[Legacy run 46738623073](https://github.com/4pdara/androdos/actions/runs/46738623073) passed 50 cases on Windows 2022 x64, Windows 2025 x64 and Windows ARM64. The later runtime-revision [regression run 46739985612](https://github.com/4pdara/androdos/actions/runs/46739985612) also passed all three Windows jobs.

## Findings addressed

Priorities refer to the original issue's impact on acceptance or containment.

| Priority | Finding | Resolution |
|---|---|---|
| P1 | Launcher could treat exit zero plus arbitrary JSON as execution proof | Required protocol, containment, architecture, cleanup, callback counters and full captured RGB validation in NativeApkDemo/Program.cs |
| P1 | Waiting for exit before pipe draining could block; output drains could lack a common deadline | Concurrent bounded native report drain, plus one launcher deadline covering process exit and both output readers |
| P2 | An import relocation could add an arbitrary offset to an approved adapter | Native host import addends must be zero; tested on both CPUs |
| P2 | Only the artifact leaf was checked for reparse points | Workspace, data directory and frame are checked before parent access |
| P2 | Native API failures were absent from acceptance evidence | All exposed adapters count failures; engine and launcher reject nonzero api_errors |
| P2 | Invalid ZIP tests could pass because of an unrelated missing-library failure | Complete valid baseline first, then single mutations with reason-specific rejection |
| P2 | Python -O could remove integrity and acceptance assertions | Source snapshot, legacy smoke and APK acceptance scripts fail explicitly under optimized Python |

Native negatives cover missing expected provider, unknown import, unknown dependency, nonzero import addend, invalid callback address and a recorded API failure after real painting.

## Boundaries reviewed

The controller does not execute guest ELF code. Code runs in a separate capability-free AppContainer child. Reviewed source includes parent/child SID checks, restricted handle inheritance, an environment allowlist, suspended creation before job assignment, one-process enforcement, a 256 MiB process limit, finite execution time and kill-on-job-close.

Loader bounds, executable/write separation, RELRO and initializer checks remain. Callback addresses must belong to guest executable segments before invocation. The finite import resolver requires an exact approved name and the exact expected DT_NEEDED provider; either both version fields are empty or both match the supported pair. Unknown and partial combinations fail.

Official llvm-readelf output shows all six actual NDK imports are unversioned. Separate parser-only provider stubs test valid GNU version metadata and corruption rejection. They are not part of the signed APK, compiled trust entries or successful execution path.

## APK/build integrity

Official aapt2, NDK, zipalign and apksigner build and verify the two v2-signed fixtures. Runtime acceptance requires an exact APK digest compiled into the launcher. The launcher then checks manifest/library hashes, ZIP bounds, actual decompression, CRC, names, overlap and binary-manifest semantics.

The staged library has a fixed generated filename and verified hash; a read-sharing handle stays open through engine exit. Final output is copied by the parent after guest death, outside guest-writable directories. CI actions are pinned by commit, contents permission is read-only, checkout credentials are not persisted and same-run artifacts supply trusted build inputs.

This is a fixed-fixture allowlist, not a general APK signature verifier.

## Limits and follow-up

AppContainer is the privilege boundary. Guest native code shares the restricted child's address space. Import/callback/pointer checks are correctness guards, not an in-process memory sandbox.

Only two native-only NativeActivity development APKs and a short rendering lifecycle are verified. Java/Kotlin/DEX, ART/JNI, assets, general Android services, full input/lifecycle and arbitrary APKs remain unsupported.

The reviewer inspected source and independently read CI evidence. No separate local penetration test, exhaustive sandbox-escape campaign or independent network-denial test was performed. A hostile-junction cleanup regression remains useful before broadening to arbitrary applications; no current escape was demonstrated within the fixed-fixture path.


## Final-source execution addendum

The primary agent also verified [run 46740454915](https://github.com/4pdara/androdos/actions/runs/46740454915) for revision `bb2ad05b90fa3535d489c7fce597642542ec3df3`: all five native APK jobs passed, including both signed APK programs, all pixel checks, 22 package cases and 11 authentication/native rejection cases per architecture. The distributable bundles now exclude raw malformed APK/ELF control files from the validation directory.

The separate reviewer independently re-fetched final execution jobs 142976846851 and 142976847032 and confirmed all five jobs passed. This supersedes any earlier pending status.

The primary agent verified final-revision legacy run [46740454902](https://github.com/4pdara/androdos/actions/runs/46740454902): all three Windows jobs passed, with 50 cases each. The final documentation commit changes no executable source.
