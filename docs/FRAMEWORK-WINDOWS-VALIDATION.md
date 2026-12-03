# Windows Framework constructor qualification

[47183260893](https://github.com/4pdara/androdos/actions/runs/47183260893)
passed completely on Windows Server 2022 and 2025 x64 for source
`6920bff9f0413b5a15d9de26c56bd382dd440582` on 3 December 2026.
The independent engine's AppContainer created original ART with the Framework
candidate, verified absent test-runner classes, immutable property reads/write
denial and advancing Windows clocks through JNI, prepared the original main
Looper, and checked real native queue timeout/wake and rejection paths.

It resolved the actual Framework Activity, resolved its subclass in the
officially signed fixture APK, constructed that subclass and destroyed the VM.
The parent independently verified the AppContainer SID; host/peer file access
remained denied and the unlisted handle remained absent. The original signed
Java/array/exception/GC and existing native/DEX/isolation regressions passed too.
Both Java PrintStreams reached the diagnostic drain without corrupting the
separate binary report.

This is **not an Activity launch or UI qualification**. `lifecycle_called`,
`ui_verified`, `ordinary_apk_supported` and `google_services_supported` remain
false in the actual Windows reports. Real attachment/context, resources,
lifecycle, rendering, input, persistent application data, permissions and
networking still need integration and qualification. Continue through these
barriers; this component is not the product completion gate.

The hash-pinned Framework candidate's full correspondence to an exact AOSP
source build remains unqualified; it is not ready for distribution. See
`art/framework/README.md` and the machine-readable evidence record in
`docs/validation/windows-framework-constructor-2026-12-03.json`.
