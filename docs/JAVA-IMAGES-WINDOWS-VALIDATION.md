# Original Java image decoders inside Windows AppContainer

Actual qualification passed on Windows Server 2022 and 2025 x64 in
[47239701403](https://github.com/4pdara/androdos/actions/runs/47239701403).
PR #17 merged as `b58b1ba`. The signed APK runs through original ART in the
independent engine's AppContainer, without an external Android engine or test
runner. [The machine-readable record](validation/windows-java-images-2026-12-04.json)
contains per-host report, engine, APK, Framework and provider-build hashes.

| Executed Java behavior | Evidence on each Windows host |
| --- | --- |
| BitmapFactory metadata | Original bounds-only decode returns width/height 32 and MIME image/png |
| BitmapFactory pixels | Original software decode preserves all 1024 pixels from the PNG actually drawn and encoded through Java Canvas |
| Sampling | Original sample-size-two decode returns a 16 by 16 bitmap |
| ImageDecoder | Original software decode from both heap and direct ByteBuffers preserves all 1024 pixels |
| Invalid data | Malformed images, short nine-patch bytes and invalid array bounds follow the original rejection paths |
| Retained acceptance | Actual signed Java/GC, Canvas/PNG, Matrix, resources/RTL/theme, engine CTest and AppContainer/DEX smoke controls pass |
| Isolation | Parent verifies worker SID, host/peer reads are denied, unlisted handles remain hidden and ordinary-token entry refuses VM startup |

Twenty original image JNI entries extend the checked Canvas profile to 279
entries. The complete descriptor/native-annotation audit passes against the
pinned managed classes. Original BitmapFactory, ImageDecoder, NinePatch,
NinePatchPeeker and ByteBufferStreamAdaptor are compiled and linked; no cache
global or decoder is replaced by an invented success implementation.

The native artifact and officially signed fixture came from
[build 47238143236](https://github.com/4pdara/androdos/actions/runs/47238143236)
at `6d4621aef52dcaa83ce2039d0c5ea8e7760bd0b3`. Its artifact was available while
the Linux build job was still unclosed. Qualification uses the source-matched
replay at `0f4236ad91aa3483c4c87e67ea8164d14fcbd2d1`, which adds only workflow
changes. Admission rejects changes to native/Framework build inputs, ABI
headers or signed fixture sources; hosted Markdown documentation is excluded.
Runtime and fixture hashes are checked
again on Windows. The replay reruns the gates listed above. It does not claim
that the original full build run, or every separate native platform probe,
completed in this replay. Earlier full native-platform qualification remains
documented in the Java/Canvas validation records.

Reproduce the qualified replay while its build artifact is retained:

```sh
gh workflow run art-java-windows-replay.yml --ref codex/framework-windows -f build_run=47238143236 -f framework_probe=true -f resource_probe=true
```

A fresh complete build remains available through art-dex-windows.yml with
framework_probe, resource_probe, graphics_probe, hwui_probe, canvas_probe and
image_probe all true. Changed build or fixture inputs require a fresh artifact.

Windows reports set java_images_verified and java_canvas_verified true.
Activity lifecycle, a presented window/input, ordinary APK and Google support
remain false. These PNG tests do not qualify hardware/file-descriptor/animated
decoding, other formats or nine-patch rendering. Fonts/text, guest filesystem
mounts, View dependencies, general permissions/network/persistence, APK
installation/authentication and ARM-only library translation remain product
work. The pinned Framework candidate still requires complete source-build
correspondence and distribution qualification. No release has been published.
