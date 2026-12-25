# Original managed CPU image decoding on Windows

This extension adds original BitmapFactory, ImageDecoder and NinePatch JNI,
plus the original NinePatchPeeker and ByteBufferStreamAdaptor implementation.
It reuses the source-built Skia/codecs, HWUI, resource and checked Canvas
closure. The twenty additional native entries are independently audited against
the pinned managed descriptors/annotations, for 279 entries in the combined
profile. No decoder or cache global is replaced with a success stub.

The signed ImageProbe consumes the PNG actually produced by Java Canvas. It
checks original BitmapFactory bounds/MIME metadata, full decoding and every
pixel, sample-size decoding, original ImageDecoder from both heap and direct
ByteBuffers with explicit software allocation, and rejection of malformed
images, short nine-patch chunks and invalid array bounds. All 1024 decoded
pixels are checked in each full decode. Existing Canvas/native PNG comparison
and all prior Windows gates remain required.

The checked provider compiled and linked locally at
artifacts/framework-images-resource-jni-v1/report.json. Its complete managed
ABI audit and four corrupt-table controls passed. This is not actual Windows
image-decoder execution. Actual qualification passed on Windows 2022 and 2025 in
https://github.com/4pdara/androdos/actions/runs/47239701403
using the source-matched build artifact at 6d4621a. Read
docs/JAVA-IMAGES-WINDOWS-VALIDATION.md and the per-host hash record.
PR #17 is merged as b58b1ba.

The manual workflow input `image_probe=true` additionally requires
`canvas_probe`, `hwui_probe`, `graphics_probe`, `resource_probe` and
`framework_probe`. A passing Windows report must set java_images_verified=true.
UI/lifecycle/ordinary APK flags remain false. Hardware decoding, file-descriptor
decoding, arbitrary formats/animations, nine-patch rendering and general
drawable/resource image integration are not qualified by these PNG tests.
Original POSIX descriptor consumers still need Windows owned-handle adaptation;
registering their methods is not evidence that those paths work.

**File descriptors (24 December 2026; passes on both servers, [51698852495](https://github.com/4pdara/androdos/actions/runs/51698852495)).** Compiled
for Windows, Android's own source refuses `ImageDecoder` of a file, of a content
address and of an `AssetFileDescriptor`, and `BitmapFactory.decodeFileDescriptor`
("Not supported on Windows"), and `BitmapRegionDecoder` of a descriptor asked the C
runtime about libcore's number. Metrolist showed no picture for it: Coil 3 decodes
from its cache files. `AndroDosGuestFileData` (windows/images_check.cpp) reads the
file behind the number, from its position and no more than its declared length, and
puts the position back; it reads instead of mapping, because a mapped file cannot be
deleted on Windows. The check is `picture_files` (samples/art-apps/Pictures.java).
