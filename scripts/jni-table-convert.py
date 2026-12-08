"""Rewrite the JNINativeMethod tables of original JNI sources through MAKE_JNI_NATIVE_METHOD.

On Windows every native must be registered through the nativehelper macros
(art/framework/ACTIVITY-HOST.md): they check each descriptor against the C++
function type at compile time and adapt ART's System V calls to the Win64
convention. This tool converts `{"name", "signature", (void *)function}`
entries of `static const JNINativeMethod name[] = {...};` tables (string
concatenation and line breaks allowed) and adds the macro header include; it
prints a unified diff, which is how the committed windows-*-jni.patch files of
the media host were made. It changes nothing else.

  jni-table-convert.py ORIGINAL_DIR FILE... > patch
"""
import difflib, re, sys
from pathlib import Path

STRING = r'"(?:[^"\\]|\\.)*"'
ENTRY = re.compile(r'\{\s*(' + STRING + r')\s*,\s*((?:' + STRING + r'\s*)+),\s*\(\s*void\s*\*\s*\)\s*&?\s*([A-Za-z_][A-Za-z0-9_:<>]*)\s*,?\s*\}', re.S)
TABLE = re.compile(r'(static\s+(?:const\s+)?JNINativeMethod\s+\w+\s*\[\s*\]\s*=\s*\{)(.*?)(\n\s*\};)', re.S)


def convert(text):
    count = 0
    def table(match):
        nonlocal count
        body = match.group(2)
        def entry(e):
            nonlocal count
            count += 1
            signature = ''.join(re.findall(STRING, e.group(2)))
            signature = '"' + signature.replace('""', '') .strip('"') + '"'
            return 'MAKE_JNI_NATIVE_METHOD(%s, %s, %s)' % (e.group(1), signature, e.group(3))
        converted = ENTRY.sub(entry, body)
        return match.group(1) + converted + match.group(3)
    text = TABLE.sub(table, text)
    if count and '<nativehelper/jni_macros.h>' not in text:
        anchor = re.search(r'^#include [<"]nativehelper/JNIHelp.h[>"]\n|^#include [<"]jni.h[>"]\n|^#include "jni.h"\n', text, re.M)
        if not anchor:
            anchor = re.search(r'^#include .*\n', text, re.M)
        text = text[:anchor.end()] + '#include <nativehelper/jni_macros.h>\n' + text[anchor.end():]
    return text, count


def main():
    root = Path(sys.argv[1])
    total = 0
    for name in sys.argv[2:]:
        original = (root / name).read_text()
        text, count = convert(original)
        total += count
        sys.stdout.writelines(difflib.unified_diff(original.splitlines(True), text.splitlines(True), 'a/' + name, 'b/' + name))
        print('%s: %d natives' % (name, count), file=sys.stderr)
    print('total: %d natives' % total, file=sys.stderr)


if __name__ == '__main__':
    main()
