# Original CPU graphics preparation

This component prepares the original Skia CPU rasterizer and its original
FreeType, HarfBuzz, image codecs and XML dependencies for Windows x64. It is
not an Android Canvas JNI port, Activity lifecycle, displayed UI or input.
Build reports still record `java_executed=false` and `ui_verified=false`;
execution evidence is recorded separately by the Windows acceptance.

`graphics-inputs.lock.json` pins sixteen bounded source trees and twenty-eight
individual source/build/license files. `framework-native-sources.py --profile
graphics` verifies all 5,225 extracted files without materializing archive
links. Source extraction limits remain unchanged. Original snapshots are
never edited. Sources include Skia bcb0f77c44783b1800ba37641ba7ecab04f05e07,
FreeType d968d2541f7158e18ab22680bfa08a538019bf6a, and HarfBuzz
e489c416b6f8d2a9a2e0e85b781d1e4a0c431401. Exact remaining origins and license
files are in the lock. These sources are independent of the Framework binary
candidate's unresolved complete source correspondence.

The builders select original Android.bp source lists and record every source,
command, object and archive hash. Locally, 559 Skia units, 88 font units and
180 codec units compiled, and the optional resource provider linked with the
actual raster check. This is cross-compilation/link evidence only.

Skia uses its original optimize-size CPU mode and explicit upstream skcms
baseline switches, without uncompiled AVX dispatcher targets. JPEG uses its
original jsimd_none.c scalar backend. The two-file private JPEG configuration
patch disables SIMD and avoids a 32-bit unsigned-long ctz assumption on LLP64;
no codec implementation is replaced. A future optimized profile needs its
own CPU-feature and codec acceptance.

Build after the existing qualified core and original resource preparation:

```sh
python3 scripts/framework-native-sources.py --profile graphics --cache artifacts/framework-graphics-cache --output artifacts/windows-framework-graphics-sources
python3 scripts/framework-skia-windows-build.py --sources artifacts/windows-framework-graphics-sources --resource-sources artifacts/windows-framework-native-sources --resources artifacts/windows-framework-resources --core-build artifacts/windows-vm --output artifacts/windows-framework-skia --jobs 3
python3 scripts/framework-fonts-windows-build.py --sources artifacts/windows-framework-graphics-sources --resource-sources artifacts/windows-framework-native-sources --resources artifacts/windows-framework-resources --core-build artifacts/windows-vm --output artifacts/windows-framework-fonts --jobs 3
python3 scripts/framework-codecs-windows-build.py --sources artifacts/windows-framework-graphics-sources --core-build artifacts/windows-vm --output artifacts/windows-framework-codecs --jobs 3
```

Pass those three output directories as `--skia`, `--fonts`, `--codecs` and the
verified snapshot as `--graphics-sources` to the resource JNI builder.
All four are required together. It verifies the current
builders, same core/source provenance and archive bytes before linking.

Manual `art-dex-windows.yml` input `graphics_probe=true` also requires
`framework_probe=true` and `resource_probe=true`. Provider registration rejects
an ordinary Windows token before accessing JNI or drawing. In the actual
AppContainer worker, the native check draws to owned pixels, checks exact
rectangle/clip/translation/alpha results, PNG-encodes and decodes all 1,024
pixels, and rejects an invalid image. Windows acceptance must require its
marker. This native raster check passed on both Windows hosts in
[47220769602](https://github.com/4pdara/androdos/actions/runs/47220769602)
at d8eba23. That complete run failed later at app resource-name lookup.
The existing manifest/resource, isolation and Java checks remain mandatory.

The geometry continuation passed its actual signed-Java component on both
Windows hosts in run 47223711498 at cfc7f51 (the full run later failed at
resource-name lookup): original Graphics.cpp geometry helpers and original
android_graphics_Matrix.cpp, 42 checked JNI descriptors (6 fast, 34 critical,
2 normal). The private source patch selects only the geometry registration
and helper closure; unimplemented Bitmap/Canvas bindings are not advertised.
It preserves the original Matrix/RectF computations and array adapters. It
also corrects the original mapRect parameter from jobjectArray to jobject,
matching its declared RectF descriptor; strict JNI checking found that error.

The signed fixture's GeometryProbe exercises actual managed Matrix construction,
dynamic scale/translation, point and RectF mapping, inverse/copy/value operations,
singular inversion and bad array bounds. Its marker is required in graphics
mode. Official SDK compilation, APK v2 signing/verification and actual ART execution
passed in that run. See `docs/validation/windows-java-geometry-2026-12-03.json`.
Font shaping, codecs other than PNG, Bitmap/Canvas JNI, window presentation,
lifecycle and input remain unqualified.
