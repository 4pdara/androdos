# Read-only system files and original SystemFonts on Windows

This extension is pending actual Windows qualification. Cross-compilation and
portable lexical controls are not execution evidence.

The trusted diagnostic captures the staged runtime directory before Java
application code. Hosted libcore maps the single guest `/system` namespace to
that directory's `system` subdirectory. Existing handle-based volume checks in
canonicalization remain required; existing paths outside this mount keep their
previous behavior. Windows AppContainer ACLs enforce access. This is not a full
guest filesystem, per-app storage or a product APK installer.

The parent stages six fixed bounded files, without copying an arbitrary tree:
`etc/fonts.xml`, `etc/font_fallback.xml`, two pinned font binaries and their OFL
notices. Data is extracted from the officially signed font fixture after its
manifest, asset sizes and hashes are checked. XML is the authored minimal profile
in `system/fonts.xml`, not a substitute managed parser or a complete Android font
collection. All staged directories/files grant read access only to the tested
AppContainer SID. Host and peer access controls remain exercised.

The optional `system_font_probe` workflow mode requires all existing font,
image, Canvas, HWUI, graphics, resources and Framework modes. Original
`Typeface.loadPreinstalledSystemFontMap`, `SystemFonts` and `FontListParser`
parse real guest XML and read/map real font files. A narrowly scoped private
native patch translates filenames for the original Typeface SkData file loader;
font algorithms and typed JNI tables remain original. No initializer is skipped.

Qualification must verify a map alias present only in that XML, Latin/Hebrew
metrics and decoded text pixels, Java stream/NIO/metadata/listing/canonical paths,
namespace/traversal controls, native Windows write/create denial, and VM shutdown
on both Windows x64 hosts. It must reject XML initialization recovery errors.
This still does not establish TextView, Activity lifecycle, windows, input,
ordinary APK support, Google services, clean-machine compatibility or deployment.

First full attempt: run 47251037411 at 80680fd built the native bundle and
passed all earlier Framework, resource, graphics, image and text stages on both
hosts. The original SystemFonts then reached `/system/etc/fonts.xml` and failed
because `FileInputStream.available0()` had no Windows native. The owned-file
service now implements the original FileInputStream natives (see
`art/windows/java/OWNED-FILES.md`). No SystemFonts success is claimed yet.
