# Original Java font builders and text preparation

This optional profile adds 48 typed original JNI entries for Typeface,
fonts.Font, Font.Builder, FontFileUtil and FontFamily/Builder, bringing the
combined image/Canvas audit to 327 entries. It compiles the original Typeface,
FontUtils, fonts/Font and fonts/FontFamily source units. The private patch adds
the missing cstring declaration and gives getSupportedAxes its actual jintArray
return type; font parsing, shaping and raster algorithms remain original.

font-data.lock.json pins unmodified Roboto and Noto Sans Hebrew variable font
bytes at google/fonts commit ea38d571f5afd617cab890d5e86377c75ced3e99. Their
SIL Open Font License 1.1 notices and metadata are retained inside the signed
APK assets. This small Latin/Hebrew profile is not a complete Android system
font set. It does not grant or implement Google services.

The signed FontProbe builds original font/family objects from direct buffers.
The platform JNI invokes original Typeface.initSystemDefaultTypefaces and
setSystemFontMap with the actual families, just as platform startup supplies a
font map. It does not write fake metrics, replace class initializers or invoke
Ravenwood/test-runner hooks. The probe checks glyph coverage, missing-glyph
rejection, advances, scaling and Hebrew RTL measurements, draws actual text
through Canvas/Paint and encodes PNG. A separate native Skia decoder verifies
colored text pixels in the expected regions and intact white margins.

The complete provider linked locally in
artifacts/framework-font-resource-jni-v1/report.json. Its 327-entry managed
descriptor/annotation audit and four corrupt-table controls pass. FontProbe
compiles locally; the data/license fetch passes. Actual Windows qualification passed on both Windows 2022 and 2025 in
https://github.com/4pdara/androdos/actions/runs/47246112478
with native inputs from a777fc7 and the independently source-matched signed
fixture at 1b6aa59. See docs/validation/windows-java-fonts-2026-12-04.json.
Original measurement rounding is checked as ceil(raw advances); proportional
scaling explicitly requests original linear metrics. Default hinted metrics
and Hebrew RTL checks remain separate. No Framework algorithm was changed.

Run art-dex-windows.yml with font_probe and all prerequisite Framework,
resource, graphics, HWUI, Canvas and image flags true. Windows reports must
set java_fonts_verified=true while keeping Activity/UI and ordinary APK false.
The next boundary remains real system font configuration and guest /system
filesystem mounts, followed by View/Activity/window/input integration. Fonts
provided by this signed fixture do not establish those system paths.
