# Signed Java raster through original HWUI inside Windows AppContainer

The complete gate passed on Windows Server 2022 and 2025 x64 in
[47236231440](https://github.com/4pdara/androdos/actions/runs/47236231440),
source `7bcf0b1125e56bdc6c440652b5a9f69e5c60964c`. The independent engine
creates the original ART VM inside its AppContainer and runs actual Java from
the officially signed resource APK. No external Android engine or test runner
is loaded. [Per-host reports and hashes](validation/windows-java-canvas-2026-12-04.json)
record the exact qualified inputs and isolation results.

| Executed behavior | Required evidence on each host |
| --- | --- |
| Managed drawing | Original Bitmap, Canvas and Paint draw rectangles with varying colors supplied through JNI |
| Raster state | Original save/restore, translation, clipping and alpha blending produce exact pixels |
| Bitmap operations | Independent mutable copy, pixel writes and bulk pixel reads match expected content |
| Direct buffers | Bitmap-to-direct-ByteBuffer-to-Bitmap copy preserves every pixel |
| Negative controls | Out-of-bounds pixel access and access after recycle throw the original Java exceptions |
| Java PNG output | Original Bitmap.compress writes a PNG through the real Java ByteArrayOutputStream |
| Independent image check | Original native Skia decodes the returned PNG and compares all 1024 pixels with the geometric model |
| Isolation and shutdown | AppContainer SID verified by parent, host/peer reads denied, unlisted handle hidden, ordinary-token entry rejected, VM destroyed |
| Retained regressions | Signed Java/GC, original resources/RTL/theme, Matrix/RectF, native CPU raster and the existing engine/ELF gates pass |

The source adapters bind 259 checked native entries across Bitmap, Canvas,
BaseCanvas, BaseRecordingCanvas, Paint, ColorSpace.Rgb.Native and Gainmap.
The JDK disassembler independently compares every descriptor and native
annotation with the pinned managed classes; C++ signature checking then
constructs the correct ART SysV bridges, including critical methods without
JNI environment/class parameters. BaseRecordingCanvas has its own fast table.
Four corrupt-table controls reject changed annotations, changed descriptors,
duplicate methods and untyped function pointers. A retained legacy Paint text
overload delegates to the original implementation; text rendering is not
qualified by these raster results.

Build reports still say java_executed=false and ui_verified=false. Cross-building
and linking alone do not prove runtime behavior. The separate actual Windows
reports set java_canvas_verified=true and native_hwui_raster_verified=true;
they keep lifecycle_called, ui_verified and ordinary_apk_supported false.

Reproduce the complete gate, including retained acceptance:

```sh
gh workflow run art-dex-windows.yml --ref codex/framework-windows -f framework_probe=true -f resource_probe=true -f graphics_probe=true -f hwui_probe=true -f canvas_probe=true
```

This is Java raster drawing into a bitmap, not a presented Android Activity.
Original host ADisplay geometry is synthetic. Proper Activity attachment and
lifecycle, text/fonts and other View dependencies, a real window and input,
general file/network/permission services and arbitrary APK support remain
separate work. Google services and ARM-only native library translation are
not implemented. The pinned Framework binary candidate still needs complete
source-build correspondence, security and license qualification before
distribution; no release has been published.
