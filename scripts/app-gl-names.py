"""The EGL and OpenGL ES entry points of the original headers, for the app GL layer.

art/framework/windows/app_gl.h keeps one slot per function the original
EGL and GLES headers (frameworks/native/opengl/include, the HWUI profile's
pinned copy) declare. This reads their prototypes and writes, into OUTPUT:

  app_gl_names.inc   ANDRODOS_APP_GL(name) for every function, in header order
  app_gl_rename.inc  #define name ::androdos_app_gl.name (app_gl_rename.h)
  app_gl_extensions.inc
                     ANDRODOS_APP_GL_EXTENSION("GL_name",k_fn,...,kCount) for every GL
                     extension the GLES extension headers declare, with the
                     functions declared in its block (app_gl.cpp offers apps an
                     extension only when it has every one of them)

  app-gl-names.py INCLUDE_ROOT OUTPUT
"""
import json, re, sys
from pathlib import Path

HEADERS = ['EGL/egl.h', 'EGL/eglext.h', 'GLES/gl.h', 'GLES/glext.h', 'GLES2/gl2.h', 'GLES2/gl2ext.h',
           'GLES3/gl3.h', 'GLES3/gl31.h', 'GLES3/gl32.h']
EXTENSION_HEADERS = ['GLES/glext.h', 'GLES2/gl2ext.h']
EXTENSION = re.compile(r'^#ifndef (GL_\w+)\s*\n#define \1 1\b(.*?)^#endif /\* \1 \*/', re.M | re.S)
PROTOTYPE = re.compile(r'^\s*(?:EGLAPI|GL_API|GL_APICALL)\b[^;(]*?\b((?:egl|gl)[A-Z]\w*)\s*\(', re.M)


def names(root):
    seen, out = set(), []
    for header in HEADERS:
        text = (Path(root) / header).read_text()
        for name in PROTOTYPE.findall(text):
            if name not in seen:
                seen.add(name)
                out.append(name)
    if not any(n == 'eglGetDisplay' for n in out) or not any(n == 'glDrawElements' for n in out):
        raise ValueError('The EGL and GLES headers declare none of the expected functions')
    return out


def extensions(root, known):
    """Each GL extension of the extension headers, with its functions (both headers' blocks)."""
    out = {}
    for header in EXTENSION_HEADERS:
        for name, block in EXTENSION.findall((Path(root) / header).read_text()):
            functions = out.setdefault(name, [])
            functions += [f for f in PROTOTYPE.findall(block) if f not in functions]
    if 'GL_KHR_debug' not in out or 'glDebugMessageControlKHR' not in out['GL_KHR_debug']:
        raise ValueError('The GLES extension headers declare none of the expected extensions')
    for name, functions in out.items():
        missing = [f for f in functions if f not in known]
        if missing:
            raise ValueError('%s: functions without a slot: %s' % (name, missing))
    return out


def generate(root, output):
    found = names(root)
    output = Path(output)
    output.mkdir(parents=True, exist_ok=True)
    (output / 'app_gl_names.inc').write_text(''.join('ANDRODOS_APP_GL(%s)\n' % n for n in found))
    (output / 'app_gl_rename.inc').write_text(''.join('#define %s ::androdos_app_gl.%s\n' % (n, n) for n in found))
    (output / 'app_gl_extensions.inc').write_text(''.join(
        'ANDRODOS_APP_GL_EXTENSION("%s",%s)\n' % (e, ''.join('k_%s,' % f for f in fs) + 'kCount')
        for e, fs in extensions(root, set(found)).items()))
    return found


if __name__ == '__main__':
    found = generate(sys.argv[1], sys.argv[2])
    print(json.dumps({'functions': len(found), 'egl': sum(n.startswith('egl') for n in found), 'gl': sum(n.startswith('gl') for n in found)}))
