# Framework bring-up on Windows x64

> **Note (6 December 2026):** this document describes the Framework candidate
> and the constructor stage. Since then the Activity lifecycle (A1,
> [ACTIVITY-HOST.md](ACTIVITY-HOST.md)), windows and input (A2,
> [WINDOW-HOST.md](WINDOW-HOST.md)), persistence and Markor have passed on
> Windows. The source-correspondence requirement below still holds. Current
> state: [README](../../README.en.md).

The original ART/libcore Java gate passed on Windows 2022 and 2025 in
[47115983654](https://github.com/4pdara/androdos/actions/runs/47115983654).
That gate runs Java from a signed APK inside the independent engine's
AppContainer. It does not launch an Android Activity or render its UI.

`inputs.lock.json` pins an **uninstrumented implementation candidate**, not
Android SDK stubs. The importer excludes native binaries, test runners,
shadows, build properties and duplicates of the seven source-built boot jars.
It records each retained class's origin, converts with the pinned D8 and checks
the complete resulting type set against the boot class path. No Robolectric
runner, host native library or external Android VM is executed.

Three exact class hashes contain reviewed reflective **absence checks** for
`org.robolectric.Robolectric`: the original AOSP MessageQueue and two protobuf
copies. Their bytecode catches the missing class and uses the non-test path.
The lock records these literals and reviews. No runner classes or hard class
references are permitted; changed bytes, extra literals and other callers are
rejected. This distinction preserves real upstream code without adding a test
runtime or silently permitting arbitrary runner references.

The binary's exact correspondence to the reference AOSP commit has not been
established. A source rebuild, security review and license qualification are
required before distribution. The candidate is bootstrap research input.

Build on Linux with the Java tools and boot jars described in
`art/windows/java/README.md`:

```sh
python3 scripts/framework-dex-tests.py
python3 scripts/framework-dex-build.py --java-build artifacts/windows-vm-java --cache artifacts/framework-input-cache --output artifacts/windows-framework --java /usr/lib/jvm/java-21-openjdk-amd64/bin/java
```

The manual `art-dex-windows.yml` input `framework_probe=true` builds the complete
native runtime, retains the original Java/isolation regressions and runs
`framework-windows-tests.py` on both actual Windows hosts. The constructor
component resolves the real Framework Activity, resolves its subclass in the
signed APK and attempts ordinary construction in AppContainer. It explicitly
keeps `lifecycle_called`, `ui_verified` and `ordinary_apk_supported` false.
It must not invoke `onCreate` on an unattached Activity to claim UI support.

The hosted native bootstrap supplies immutable API/ABI properties and Windows
clock domains through the checked SysV JNI bridges. Unknown properties use the
caller's default; writes throw SecurityException. No Android fingerprint,
security-patch date or Google identity is invented. The component checks real
JNI property reads, write denial and advancing monotonic time before creating
the main Looper. MessageQueue keeps scheduling in the original Java code and
uses bounded, owned Windows events for native poll/wake. IDs never expose raw
handles or pointers. Descriptor event polling explicitly remains unsupported.
Compilation of these services alone does not qualify their execution.

The next required behavior is a properly attached Activity with real Framework
resources, lifecycle, event loop, drawing and Windows input integration. File
persistence, permissions, network, general APK authentication and installation,
representative apps and stability remain independent product gates. ARM-only
native code currently has no translator on x64. Google services need both
engineering and an authorized distribution/integration route.
