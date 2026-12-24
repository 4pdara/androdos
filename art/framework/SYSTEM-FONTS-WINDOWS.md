# Read-only system files and original SystemFonts on Windows

Qualified on Windows Server 2022 and 2025 in run 47562073049 at 32ec9a7
(`docs/validation/windows-system-fonts-2026-12-05.json`). Cross-compilation and
portable lexical controls alone are not execution evidence.

The trusted diagnostic captures the staged runtime directory before Java
application code. Hosted libcore maps the single guest `/system` namespace to
that directory's `system` subdirectory. Existing handle-based volume checks in
canonicalization remain required; existing paths outside this mount keep their
previous behavior. Windows AppContainer ACLs enforce access. This is not a full
guest filesystem, per-app storage or a product APK installer.

The parent stages a fixed list of bounded files (named in
`engine/src/sandbox.cpp`), without copying an arbitrary tree: `etc/fonts.xml`,
`etc/font_fallback.xml`, the pinned font binaries and their OFL notices. Data is extracted from the officially signed font fixture after its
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
`art/windows/java/OWNED-FILES.md`); with them the full gate passed.

Security review (5 December 2026) hardening, qualified on Windows 2022 and 2025
in run 47564966973 at 1a3c5e0 (the full SystemFonts gate passed again):
- The Typeface SkData file loader now accepts only paths inside the `/system`
  mount. Drive, UNC, device, stream and relative names are refused before any
  open, instead of being passed to the host file API.
- Guest paths whose first component is a Windows alias of `system` (any other
  case, trailing dots/spaces) and mount paths with components ending in a dot
  or space, wildcard/control characters are rejected with
  IllegalArgumentException instead of resolving to a different host directory.
- The Windows test script removes the staged `runtime/system` directory after
  each run, so later engine runs never mount leftover unverified files.
Both items once left open are closed (run 47689106264 at 9b6a68f): ART's
native `CanonicalPath` translates guest names through the same mounts and
returns `/system` names in guest form, and canonicalizing a missing `/system`
file resolves its nearest existing directory by handle (long names), so an 8.3
spelling of the runtime directory no longer leaks a host path. The product run
requires both canonical names from inside the app on every run.

## Halfwidth and Fullwidth Forms (December 2026)

The owner's app labels a button "＋  בחירת קובץ ספר" with U+FF0B FULLWIDTH
PLUS SIGN; neither Roboto nor Noto Sans Hebrew has it, so it drew as the
missing-glyph box. Until 24 December 2026 a subset of Noto Sans SC, made in
CI, had only that block; the whole font has it now (below).

The system font check draws U+FF0B with the default typeface through the
fallback (`FontProbe.drawFullwidth`, no antialiasing) and requires
`Paint.hasGlyph` for it and other forms, a one-em advance, and ink shaped as
a plus: bars through the middle of its bounds and four empty corners, where
a box has ink (`fonts_check.cpp`, ANDRODOS_FRAMEWORK_GRAPHICS=system-font-fallback-fullwidth-plus-sign).

## Emoji, symbols, Arabic, serif and monospace (22 December 2026)

In beta 5 emoji and many symbols were missing-glyph boxes (Match Three), and
every weight of `sans-serif` but two looked the same. The profile now has:

| Family | File | Covers |
| --- | --- | --- |
| `sans-serif`, weights 100-900, `sans-serif-condensed` | Roboto (variable) | the aliases `sans-serif-thin/light/medium/black` name its weights |
| `serif` | Noto Serif (variable) | Latin, Greek, Cyrillic |
| `monospace` | Roboto Mono (variable) | code |
| `und-Arab` | Noto Sans Arabic (variable) | Arabic script |
| `und-Zsym` | Noto Sans Symbols, Symbols 2 | symbols, arrows, game pieces |
| `und-Zmth` | Noto Sans Math | mathematics |
| `und-Zsye` | Noto Color Emoji v2.051 (10.7 MB) | colour emoji |

All are pinned by size and SHA-256 in `font-data.lock.json` (google/fonts at
the pinned commit; the emoji font from googlefonts/noto-emoji v2.051) under
the SIL Open Font License 1.1, each with its notice beside it. A staged file
is at most 24 MB.

## The world's scripts (24 December 2026)

The owner's bank app offers Amharic ("אמהרית" in its own letters) in its
list of languages, and drew it as NO GLYPH boxes: the profile had no font for
Ethiopic, nor for any script but Latin, Greek, Cyrillic, Hebrew and Arabic.
It now has 30 more, unmodified, in Android's order:

- Ethiopic, Thai, Armenian, Georgian, Devanagari, Gujarati, Gurmukhi, Tamil,
  Malayalam, Bengali, Telugu, Kannada, Oriya, Sinhala, Khmer, Lao, Myanmar,
  Thaana, Canadian Aboriginal, Cherokee, Mongolian, Syriac, Tifinagh, NKo,
  Adlam, Javanese and Yi (Noto Sans), Tibetan (Noto Serif), each with the
  weights 400 and 700 where the font has them.
- Noto Sans SC (17.8 MB): Chinese, simplified and traditional, Japanese kana,
  bopomofo and the fullwidth forms. Noto Sans KR (10.4 MB): Korean.

Together 41.7 MB, once for the PC: the apps share the runtime. The system
font check asks for a glyph for every letter of 49 languages' own names
(`FontProbe.LANGUAGES`).

Still not as Android: characters that Japanese and traditional Chinese draw
otherwise have the simplified Chinese form (Android has a font for each); no
serif CJK font; and the scripts of small or former languages (Cham, Balinese,
Lisu, Vai, runes, cuneiform and about 90 more) are still missing-glyph boxes.
