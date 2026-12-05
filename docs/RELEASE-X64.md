# First independent-engine release: Windows x64

Decision: 2 December 2026. Windows 11 x64 on Intel/AMD is the first release
target. Windows ARM64 packaging, hardware qualification and compatibility are
a subsequent phase, after the x64 acceptance gates pass. Existing ARM64
source support and automated regression jobs can remain, but do not establish
release readiness or add ARM64 to the first release promise.

The requested target date is 9 December 2026. It is an aggressive goal, not an
assertion that the missing runtime and external Google approvals can be
completed in that time. An unmet mandatory gate means no public release.

**5 December review:** the 9 December date is not reachable for ordinary apps on
the current path. See [STRATEGY-REVIEW-2026-12-05.md](STRATEGY-REVIEW-2026-12-05.md)
for the recommended VM-based product path, pending the owner's decision.

## Milestones and observable acceptance

| Gate | Target | Acceptance | Current state |
| --- | --- | --- | --- |
| M0: release scope | 2 December | Named apps and versions, exact Google scenarios, physical x64 reference hardware, distribution rights | x64-first decision agreed; app list, hardware and Google path not yet recorded |
| M1: Windows ART | 3-4 December | Real ART creates a VM inside the engine's AppContainer and executes Java from the trusted APK; JNI, Java exception, thread and GC tests pass | Trusted signed-APK gate passed on Windows 2022/2025 x64 on 3 December; [evidence](ART-JAVA-WINDOWS-VALIDATION.md). General app-thread/stability qualification remains separate |
| M2: ordinary APK | 4-5 December, after M1 | A Java/Kotlin Activity draws, handles input, and retains its data after closing and restarting through the independent engine | Missing; signed Java Bitmap/Canvas/Paint raster, PNG and software image-decoder checks pass on both Windows hosts; ordinary Activity lifecycle, window/input and persistent app state remain missing |
| M3: required services | 5-6 December | Storage, permissions, network/HTTPS, Hebrew input, WebView/media and lifecycle pass the chosen applications' actual workflows | Not accepted |
| M4: Google | Investigate immediately; integration target 7 December | Agreed account sign-in/out, persistence, push, Maps and Play install/update scenarios pass as applicable; an eligible distribution/licensing path is documented | Missing; platform compatibility and external approval unresolved |
| M5: compatibility and stability | 6-8 December | Every named application completes its workflows on reference x64 hardware, including restart/recovery and diagnostics | App matrix not yet selected |
| M6: release candidate | 8 December | Clean-machine installer, signing, upgrade/rollback, uninstall/data choice and full isolation verification pass | Independent-engine release candidate does not exist |
| M7: distribution | 9 December | All required gates above pass with exact artifact hashes and recorded evidence | Blocked by M0-M6 |

If M1 has no real Windows Java execution by 4 December, revise the forecast
immediately. Additional platform-service probes do not satisfy M1.

Proposed stability thresholds to freeze with the app/hardware matrix: twenty
consecutive launches without a crash, two hours of each app's primary workflows,
input-to-visible-response within 100 ms under a defined workload, and no loss of
saved data after app closure, Windows restart or upgrade. These are targets;
they have not been measured or met.

## Google and guest CPU architecture

Google services remain a requirement, not a completed feature. Google Mobile
Services is separate from AOSP and requires a Google license and compatibility
requirements. Do not bundle Google's binaries on an assumed entitlement. A
replacement implementation would require a separate product decision and must
not be described as official Google support. Play Integrity acceptance is an
additional application-dependent condition, not implied by sign-in working.

Sources: [Google GMS](https://www.android.com/gms/),
[Android compatibility](https://source.android.com/docs/compatibility/overview),
[Play Integrity verdicts](https://developer.android.com/google/play/integrity/verdicts).

The x64 host milestone also requires defining the Android APK's native ISA.
An x64 engine build does not execute an ARM-only Android native library.
ARM-to-x64 translation, if required by the chosen apps, remains explicit work;
deferring Windows ARM64 support does not remove that requirement.

## Next implementation boundary

The trusted signed-APK Windows ART gate is complete; see
[the Windows execution evidence](ART-JAVA-WINDOWS-VALIDATION.md). Signed Java Bitmap/Canvas raster now also passes; see
[JAVA-CANVAS-WINDOWS-VALIDATION.md](JAVA-CANVAS-WINDOWS-VALIDATION.md).
The next engine boundary is an ordinary Java/Kotlin Activity: framework class/API support,
lifecycle, drawing/input, persistent storage and the required OS/JNI services.
General app compatibility, Google services, physical x64 reference hardware,
installer/signing and stability are still mandatory before distribution.
