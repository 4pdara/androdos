# ART DEX/profile host security review

Reviewed commit [ff8c76820728e4b05adc193d702253d4c40d5f6c](https://github.com/4pdara/androdos/commit/ff8c76820728e4b05adc193d702253d4c40d5f6c) by a separate read-only security-review agent.

The reviewer independently fetched final [CI job 143017588453](https://github.com/4pdara/androdos/actions/runs/46752060454/job/143017588453). It completed successfully with status `host-dex-and-profile-linked-and-tested`. No unresolved P1 issue was identified within this Linux build-host milestone.

## Verified results

| Input | DEX files | Classes | Methods | Actual timed ART spans |
|---|---:|---:|---:|---:|
| Raw DEX | 1 | 2 | 5 | 5 |
| Signed Java APK | 1 | 2 | 5 | 6 |
| Multidex JAR | 2 | 3 | 7 | 8 |

All inputs passed DEX/checksum verification, target-method bytecode inspection and profile serialization/reload.

The final run also passed nine malformed-input/changed-program rejection cases, three profile round-trip and truncated-profile controls, palette tests with 64 balanced spans, four invalid calls, an unsupported API and missing-backend rejection, and strict linking of all eight shared libraries.

## Findings resolved

### P1: acceptance failures could produce a green job

The original driver retained foundation-success status after DEX acceptance failed. Initial run 46749782057 therefore reported success despite a fatal missing backend. That run is invalid acceptance evidence.

Commit ee9f562 makes the exception handler set status=blocked and return nonzero. The reviewer independently verified this dynamically in [run 46750760885](https://github.com/4pdara/androdos/actions/runs/46750760885): an incorrect diagnostic expectation produced a blocked report and exit code 1.

### P2: rejection reasons could match fixture filenames

Names such as bad-checksum.dex could satisfy substring checks without proving the intended diagnostic. Final scripts/art-dex-tests.py removes the full path and basename before matching. Final CI passed with this stronger check.

### Provenance: custom host palette backend

Reports identify an AndroDos Linux-host port and distinguish palette_host_backend_supplied=true from palette_system_backend_supplied=false. This port is separate from the verified original source snapshot.

## Source and test integrity

The workflow verifies pinned upstream source, records the documented Linux host header correction, uses the original enum generator and keeps strict undefined-symbol checks. Production libdexfile/libprofile sources remain unchanged.

The custom palette backend implements bounded timed tracing through the unchanged AOSP dynamic-loading client. DEX tests require balanced, nonzero-duration spans produced by actual ART library calls.

Changed-program tests repair DEX SHA-1 and Adler32 before expecting content rejection. Profile tests verify reloaded method identity and hotness and reject a truncated profile.

The supplied snapshot manifest is not an independent authentication root for arbitrary standalone inputs. This workflow freshly produces it from hash-locked canonical archive trees. Fixture APK signature provenance is official apksigner verification at build time followed by identity checks; libdexfile does not enforce APK signatures or perform general APK installation.

## Scope

This verifies AOSP libdexfile/libprofile APIs on Linux. It does not establish Java execution, ART VM creation, Activity execution, Windows execution or an Android production palette backend.

The reviewer inspected source and independently retrieved CI evidence. This was not a penetration test or certification for arbitrary hostile APK processing.
