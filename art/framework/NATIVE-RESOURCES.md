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
false. These sources are not wired into the Activity probe yet.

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
