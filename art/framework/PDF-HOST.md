# PDF documents (android.graphics.pdf)

`PdfRenderer`, `PdfRendererPreV` and the hidden `PdfEditor` work over PDFium,
as on a device. `PdfDocument`, which writes PDFs, is Skia's and older
(ACTIVITY-HOST.md).

## What is built

- **Java.** The classes of the MediaProvider module are in `framework.jar`
  already; nothing is added.
- **PDFium and its JNI.** `scripts/pdf-windows-build.py` builds one library,
  `libpdfclient.so` (a Windows DLL of about 6.6 MB beside the engine), from
  the sources pinned in `art/framework/pdf-inputs.lock.json`:
  `platform/external/pdfium` at `61aafefc3df2bda22588c7764d1177018f0af4e4` and
  `platform/packages/providers/MediaProvider`
  `pdf/framework/libs/pdfClient` at `d3bb9ac8e6daab448635eaa30e85e2e8d8cbad8e`,
  both `android-16.0.0_r1`. No original file is changed. The units come from
  the original `Android.bp` files: 477 of PDFium and 22 of libpdfclient, and
  hwui's `PdfEditor.cpp` and `PdfUtils.cpp` from the graphics snapshot.
- FreeType, libpng, libjpeg-turbo and Skia's matrix are the archives the
  resource provider links, ICU is `AndroDosIcu.dll`, zlib the toolchain's.
- Cost: a 9 MB download (cached) and about 2.5 minutes of compiling on four
  cores without a compiler cache.

`System.loadLibrary("pdfclient")` loads it when an app first opens a PDF; an
app that never does pays nothing. `PdfEditor` loads no library itself, so the
VM's stand-in for its `nativeOpen` does (`framework_services.cpp`).

## No JavaScript, no XFA

AOSP builds PDFium without V8 and without XFA, and so does this build
(`fxjs/*stub.cpp`); it is not a setting. A document's scripts are data that
nothing runs.

## Host code (`art/framework/windows/pdf`)

- `pdfium_host.h`: PDFium compiles as for Android (its own rasterizer and
  fonts; no GDI, no printing), with Windows' 16-bit `wchar_t`. AOSP leaves
  `code_point_view.cpp`, which that needs, out; `code_points.cpp` is ours.
- `pdf_jni.cpp`, `pdf_editor.cpp`: the natives, registered. A device has two
  copies of PDFium, each with its lock; here there is one of each.
- `guest_files.h`, `pdf_host.cpp`: the descriptors Java gives are libcore's
  (`owned_files.cpp`). Only disk files, below 2 GB.
- `font_folder.cpp`: text whose font the document does not carry is drawn with
  the runtime's `system/fonts`. PDFium opens no other file by path.

## Untrusted documents

PDFium reads the document in the app's own process, inside its AppContainer,
as on a device before Android's PDF viewer: a hostile document can at most do
what the app itself can. PDFium's heap is bounded to 1 GB for all documents of
an app together. An image that does not fit is left out; if PDFium cannot go on
without memory it ends the app's process, as on a device.

PDFium is security critical: when AOSP updates `external/pdfium`, move the pin
(both the commit and the tree hash).

## Licences

`libpdfclient.so` ships with `PDFIUM-NOTICE.txt`, which the build writes:
PDFium (BSD-3-Clause and Apache-2.0), Anti-Grain Geometry 2.3 (its permissive
notice), Little CMS 2.15 (MIT), OpenJPEG 2.5.0 (BSD-2-Clause), Abseil
(Apache-2.0), fast_float 6.1.4 (MIT). The product's own list
(`packaging/third-party-notices.lock.json`) has the same components: when a pin
moves, move it there too and run `scripts/third-party-notices.py --fetch --pin`.

## Checks

The app patterns fixture (`samples/art-apps/Pdfs.java`,
`scripts/apps-windows-tests.py`): `pdf_edit`, `pdf_render` (a document the app
wrote, whole and zoomed, by its pixels), `pdf_text` (a font from the device,
text, search, a link, and a script that does nothing), `pdf_password` (a locked document: refused
without its password and with a wrong one, shown with it), `pdf_large` (an image
of 1.6 thousand million points), `pdf_refused` (no PDF, an empty file, a
document cut short, a pipe) and `pdf_save`.

Not checked: AES-encrypted documents, form filling, annotations.
