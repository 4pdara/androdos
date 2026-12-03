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

The resource provider now builds three original JNI units (ApkAssets,
AssetManager, StringBlock), three Windows host/check units and the original
disabled host tracing adapter, in addition to the 63 dependency units. All 74
native descriptors were compared with the pinned candidate; nativeIsUpToDate
is its sole CriticalNative and uses the checked no-JNIEnv calling convention.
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
constructing the public AssetManager. Inspect run 47197128520 for its result;
dispatch/build alone is not evidence. Android lifecycle/UI remain false.

`samples/art-resource` is a separate ordinary widget/click fixture with genuine
English/Hebrew APK resources. `framework-apk-fixture.py` compiles it with official
SDK tools and requires official v2 signature verification. Its fixture-only CI
mode reports build/signature results, with execution/UI/input flags false. It
is not yet connected to the Windows resource acceptance.

The patches add a missing string header, preserve unsigned-byte locale packing
with valid constexpr casts, and complete the map iterator's decrement/order/
offset operations required by the MinGW standard library. They preserve the
original source snapshots. Security review and runtime/parser controls are
still required before production use.

Next: link the original resource provider, read real Framework/APK resource
tables on Windows with Unicode paths and malformed-input controls, then port
the actual AssetManager/ApkAssets JNI tables through checked SysV bridges.
Framework resources, graphics, fonts, window policy, Activity attachment and
input must work together before reporting an Android UI result.
