# Windows resource and foundational graphics qualification

The complete combined run passed on Windows 2022 and Windows 2025:
[47232016022](https://github.com/4pdara/androdos/actions/runs/47232016022),
source 810b76dd1aac0b1957ca0d555744c15e8fbb4190 in PR #15.
Exact per-host report, engine, APK and native-provider hashes are recorded in
[the evidence JSON](validation/windows-framework-resources-2026-12-04.json).

Actually executed inside the independent engine's Windows x64 AppContainer:

- Original ART ran Java from officially v2-verified signed fixtures, including
  computed results, arrays, exceptions, allocation/GC and VM shutdown.
- Original resource JNI parsed the binary launcher Manifest and read the
  app's actual generated R.string ID, system text and app text.
- Original Resources selected English and Hebrew, set actual RTL configuration,
  formatted an integer string, applied the Manifest theme and resolved its
  background attribute to a color value.
- Original Skia checked CPU pixels, clipping, translation, alpha, a complete
  PNG encode/decode roundtrip and malformed-image rejection.
- APK Java used original Matrix/RectF through 42 checked JNI descriptors for
  dynamic transforms, inverse/array/rectangle operations and negative controls.
- Windows-backed metadata, owned read-only files and mapped views, directory
  lists, high-address zlib/raw-DEFLATE and source Java digests versus Windows CNG
  passed their actual acceptance. Directory checks included Unicode names,
  an empty directory, ordinary-file/missing-path rejection and a real denied ACL.
- Parent-verified AppContainer SID, host/peer read denial, absent unlisted
  handle, ordinary-token refusal and changed input-pin rejection passed.

The long package-name failure was corrected by preserving the actual requested
UTF length rather than a string growth callback's allocation limit. Boundary
lengths and Unicode roundtrips now pass. Java and native ICU share identical
pinned data through read-only runtime/module layouts. Build metadata describes
the hosted Framework API (36 / 36.0 / REL), not device certification. The
fixture uses Android's legacy `values-iw` qualifier and requests he-IL in Java.

This pass constructs an Activity; it does not attach or launch it. All reports
retain lifecycle_called=false, ui_verified=false, ordinary_apk_supported=false
and google_services_supported=false. Bitmap/Canvas JNI, a real Activity window,
input, persistent application storage, general permissions/network compatibility,
ARM library translation, installer and Google integration remain incomplete.
The optional 81-unit HWUI build is cross-compiled preparation, without a linked
renderer or Windows execution evidence.

The engine uses source-built original ART/native components and seven original
source-built boot jars. The uninstrumented Framework class-library candidate's
complete binary-to-source correspondence remains unestablished; distribution
requires a qualified source rebuild. No external Android engine or test runner
was loaded. No release was published and the archived alpha was preserved.
