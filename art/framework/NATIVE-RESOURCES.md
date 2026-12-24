# Windows resource qualification

The complete resource/geometry/Java acceptance passed on Windows 2022 and 2025
in [47232016022](https://github.com/4pdara/androdos/actions/runs/47232016022)
at 810b76d. Read `docs/FRAMEWORK-RESOURCES-WINDOWS-VALIDATION.md` and its evidence
JSON. There are 63 dependency units and 12 provider units (75 total), or 16
provider units / 79 total with the optional CPU raster and original Matrix JNI.
Lifecycle, Java Bitmap/Canvas, a displayed Activity and input remain unqualified.

The following build notes include historical failures, superseded by that pass.

# Original Framework resource dependencies

This is preparation for real AssetManager/Resources JNI, not an implementation
of Activity UI. `native-inputs.lock.json` pins complete AOSP resource, PNG,
incremental-map helper and Framework header trees. Source archives retain
licenses. Canonical tree hashes are authoritative because Gitiles archive
timestamps can vary; transport hashes are recorded too. Links are recorded and
never materialized.

```sh
python3 scripts/framework-native-source-tests.py
python3 scripts/framework-native-sources.py --cache artifacts/framework-native-inputs --output artifacts/framework-native-sources
python3 scripts/framework-resources-windows-build.py --sources artifacts/framework-native-sources --snapshot artifacts/windows-art-snapshot --core-build artifacts/windows-vm --output artifacts/framework-resources-windows --jobs 3
```

The builder verifies the source manifest and original ART snapshot, copies only
private patch views, and compiles 35 original resource/path units, 12 libutils
units, the original map helper and 15 scalar PNG units into a static archive.
The Windows compiler/sysroot and compatibility flags come from the complete
ART build report. All 63 compiled locally; no native DLL, JNI registration or
Windows resource execution is qualified by that result. Runtime flags stay
false. The static archive alone is not a managed resource implementation; the
optional JNI continuation below connects it to the Activity component probe.

## Active JNI bring-up

PR #14 was merged as `15eddd8`; its constructor/service gate passed actual
Windows qualification. PR #15 continues on `codex/framework-windows` so the
source-checked compiler/core/boot caches remain usable. Reusing this branch does
not mean the new resource work is already merged or qualified.

The resource provider now builds four original JNI units (ApkAssets,
AssetManager, StringBlock, XmlBlock), four Windows host/check units and the original
disabled host tracing adapter, in addition to the 63 dependency units. The first 74
native descriptors were compared with the pinned candidate; ApkAssets nativeIsUpToDate
and 16 XmlBlock descriptors use checked CriticalNative bridges; XmlBlock has
one FastNative and five ordinary native descriptors.
The original Android FileDescriptor retains its integer descriptor layout.
Desktop-JDK handle fields are not introduced; unported descriptor-return/load
paths throw UnsupportedOperationException. General owned libcore FD support is
still missing.

```sh
python3 scripts/framework-jni-windows-build.py --resources artifacts/framework-resources-windows --sources artifacts/framework-native-sources --core-build artifacts/windows-vm --core-link artifacts/windows-vm-runtime --java-native artifacts/windows-java-native --output artifacts/framework-resource-jni --jobs 3
gh workflow run art-dex-windows.yml --ref codex/framework-windows -f framework_probe=true -f resource_probe=true
```

Local and CI builds/linking passed. Windows run 47195232209 verified provider
registration and actual Framework/APK loading, then failed at the public
setApkAssets call because the system asset set had not been initialized. It did
not verify a resource string or UI. The current correction uses the original
createSystemAssetsInZygoteLocked entry with the packaged Framework path before
constructing the public AssetManager. Run 47197128520 then reached the genuine OverlayConfig path and failed because
managed Trace.nativeIsTagEnabled was not registered. The new critical-native
bridge queries the original disabled trace-host backend. Tracing is not enabled
and no Ravenwood/test-runner method replaces the original managed path.
Runs 47199319116 (Trace) and 47199524696 (APK-defined resource ID/string) are
in progress; inspect their actual Windows results. Android lifecycle/UI remain false.

`samples/art-resource` is a separate ordinary widget/click fixture with genuine
English/Hebrew APK resources. `framework-apk-fixture.py` compiles it with official
SDK tools and requires official v2 signature verification. Its fixture-only CI
mode reports build/signature results, with execution/UI/input flags false. It
is now required by resource-mode Windows acceptance. It must execute the APK
method returning generated R.string.greeting, match the actual resource table
identifier, and read the exact English resource text. The following XmlBlock
continuation additionally requires balanced binary-XML parsing to END_DOCUMENT
and the actual package, Activity, MAIN action and LAUNCHER category. These are
component checks, not Activity launch or UI proof.

The patches add a missing string header, preserve unsigned-byte locale packing
with valid constexpr casts, and complete the map iterator's decrement/order/
offset operations required by the MinGW standard library. They preserve the
original source snapshots. Security review and runtime/parser controls are
still required before production use.

Next: qualify actual resource and binary-XML execution on Windows, broaden
Unicode/malformed-resource controls, and construct original Resources/Theme
objects before Activity attachment.
Framework resources, graphics, fonts, window policy, Activity attachment and
input must work together before reporting an Android UI result.

## Every native method, audited (beta 11)

An app ends with `UnsatisfiedLinkError` at a public API whose native method nobody
registered: Bank Hapoalim did, at `android.text.AndroidCharacter.getMirror`.
`scripts/framework-natives-audit.py` compares every `native` method of the runtime
image's jars with what the compiled sources register (`JNINativeMethod` tables,
`MAKE_JNI_*`, `Java_*` exports) and fails when one is missing without a reason in
`natives-allowed.json`, when a reason is out of date, and when a registration function
is compiled but never called. It reads sources, so it cannot show that a registration
succeeds or that an answer is right: `native_*` in `samples/art-apps/Natives.java` do,
for the ones apps are likeliest to call (`scripts/apps-windows-tests.py`).

- Original JNI added: `AndroidCharacter`, `CharsetUtils`, `ObbScanner`, `ArrayUtils`,
  `YuvImage` (no JPEG/R), `RuntimeXfermode`, `Mesh`, `MeshSpecification`,
  `PaintFlagsDrawFilter`, `ByteBufferStreamAdaptor`, `MediaMetadataRetriever` (MEDIA-HOST.md).
- A feature that is not here answers as a device without it (`windows/absent_features.cpp`,
  `ADR_ANSWER` and `ADR_THROW` of `art/windows/java/absent_natives.h`): `MediaDrm` throws
  `UnsupportedSchemeException`, `ImageWriter` and `MediaSync`
  `UnsupportedOperationException`. `HardwareBufferRenderer` gives `ERROR_UNKNOWN` for
  every frame. `android.renderscript` works, on the processor:
  [RENDERSCRIPT-HOST.md](RENDERSCRIPT-HOST.md).
- `art/windows/java/framework_parcel.h`: `MotionEvent`, `KeyCharacterMap`, `Surface`,
  `HardwareBuffer` and `InputTransferToken` in a `Parcel`. A surface or a buffer in one is
  valid in this process only, and the newest eight are kept alive.
- `art/windows/java/framework_libcore.cpp`: `System.console()` is null, `Preferences` have
  their lock files, `WatchService` and asynchronous socket channels throw `IOException`.
