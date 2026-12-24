"""Check a built ANGLE on Windows: an EGL display on D3D11 WARP, a pbuffer, a clear and a readback,
then contexts of one display that are current on several threads at once, as apps have them.

Outside the AppContainer; the engine's own check runs inside it. Records the
EGL and GL identity strings (the renderer names the D3D adapter, e.g. WARP).
"""
import argparse, ctypes, json, sys, threading
from pathlib import Path

EGL_NONE = 0x3038
EGL_PLATFORM_ANGLE_ANGLE = 0x3202
EGL_PLATFORM_ANGLE_TYPE_ANGLE = 0x3203
EGL_PLATFORM_ANGLE_TYPE_D3D11_ANGLE = 0x3208
EGL_PLATFORM_ANGLE_DEVICE_TYPE_ANGLE = 0x3209
EGL_PLATFORM_ANGLE_DEVICE_TYPE_D3D_WARP_ANGLE = 0x320B

VERTEX = b"""#version 300 es
in vec2 at;void main(){gl_Position=vec4(at,0.0,1.0);}"""
FRAGMENT = b"""#version 300 es
precision mediump float;uniform vec4 colour;out vec4 shown;void main(){shown=colour;}"""


class Painter(threading.Thread):
    """One thread with a context of its own that paints a texture of its own; it does what it is told, step by step."""

    def __init__(self, egl, gles, display, config, share, number):
        super().__init__(daemon=True)
        self.egl, self.gles, self.display, self.config, self.share, self.number = egl, gles, display, config, share, number
        self.asked, self.done, self.task, self.error, self.context = threading.Semaphore(0), threading.Semaphore(0), None, None, None
        self.start()

    def run(self):
        while True:
            self.asked.acquire()
            if self.task is None:
                return
            try:
                self.result = self.task()
            except BaseException as error:
                self.error = error
            self.done.release()

    def begin(self, task):
        self.task = task
        self.asked.release()

    def wait(self):
        self.done.acquire()
        if self.error:
            raise self.error
        return self.result

    def do(self, task):
        self.begin(task)
        return self.wait()

    def prepare(self):
        egl, gles, size = self.egl, self.gles, 32 + 8 * self.number  # another size for each: another viewport and target
        self.size = size
        self.context = egl.eglCreateContext(self.display, self.config, self.share, (ctypes.c_int32 * 3)(0x3098, 3, EGL_NONE))
        surface = egl.eglCreatePbufferSurface(self.display, self.config, (ctypes.c_int32 * 5)(0x3057, 16, 0x3056, 16, EGL_NONE))
        assert self.context and surface and egl.eglMakeCurrent(self.display, surface, surface, self.context), 'a context of a thread'
        program = gles.glCreateProgram()
        for kind, source in ((0x8B31, VERTEX), (0x8B30, FRAGMENT)):
            shader = gles.glCreateShader(kind)
            gles.glShaderSource(shader, 1, (ctypes.c_char_p * 1)(source), None)
            gles.glCompileShader(shader)
            gles.glAttachShader(program, shader)
        gles.glLinkProgram(program)
        gles.glUseProgram(program)
        self.colour = gles.glGetUniformLocation(program, b'colour')
        name = (ctypes.c_uint32 * 1)()
        gles.glGenBuffers(1, name)
        gles.glBindBuffer(0x8892, name[0])
        corners = (ctypes.c_float * 8)(-1, -1, 1, -1, -1, 1, 1, 1)
        gles.glBufferData(0x8892, ctypes.sizeof(corners), corners, 0x88E4)
        at = gles.glGetAttribLocation(program, b'at')
        gles.glEnableVertexAttribArray(at)
        gles.glVertexAttribPointer(at, 2, 0x1406, 0, 0, None)
        self.target()
        gles.glViewport(0, 0, size, size)

    def target(self):
        gles, texture, self.framebuffer = self.gles, (ctypes.c_uint32 * 1)(), (ctypes.c_uint32 * 1)()
        gles.glGenTextures(1, texture)
        gles.glBindTexture(0x0DE1, texture[0])
        gles.glTexStorage2D(0x0DE1, 1, 0x8058, self.size, self.size)
        gles.glGenFramebuffers(1, self.framebuffer)
        gles.glBindFramebuffer(0x8D40, self.framebuffer[0])
        gles.glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, texture[0], 0)
        assert gles.glCheckFramebufferStatus(0x8D40) == 0x8CD5, 'a framebuffer of a thread'

    def paint(self, shade):
        """Nothing but a uniform and a draw: everything else is this context's state from before."""
        self.gles.glUniform4f(self.colour, shade, 1.0 - shade, 1.0 if self.number % 2 else 0.0, 1.0)
        self.gles.glDrawArrays(5, 0, 4)

    def check(self, shade):
        pixels = (ctypes.c_uint8 * (self.size * self.size * 4))()
        self.gles.glReadPixels(0, 0, self.size, self.size, 0x1908, 0x1401, pixels)
        wanted = (round(shade * 255), round((1.0 - shade) * 255), 255 if self.number % 2 else 0, 255)
        for i in range(0, len(pixels), 4):
            if any(abs(a - b) > 1 for a, b in zip(pixels[i:i + 4], wanted)):
                return f'thread {self.number}: pixel {i // 4} is {tuple(pixels[i:i + 4])}, not {wanted}'
        return f'thread {self.number}: GL error 0x{error:x}' if (error := self.gles.glGetError()) else ''

    def leave(self):
        """The context stays bound to no framebuffer of its own; the one it drew into is gone."""
        self.gles.glDeleteFramebuffers(1, self.framebuffer)

    def busy(self, rounds):
        for i in range(rounds):
            shade = 1.0 if (i + self.number) % 2 else 0.0
            self.paint(shade)
            if i % 20 == 0:
                if wrong := self.check(shade):
                    return f'round {i}, ' + wrong
            if i % 50 == 49:
                self.leave()
                self.target()
        return ''


def threads(egl, gles, display, config):
    """Two contexts that share objects (a renderer and its loader) and one that shares nothing, on a thread each."""
    first = Painter(egl, gles, display, config, None, 1)
    first.do(first.prepare)
    second = Painter(egl, gles, display, config, first.context, 2)
    alone = Painter(egl, gles, display, config, None, 3)
    everyone = [first, second, alone]
    for one in everyone[1:]:
        one.do(one.prepare)
    wrong = []

    def expect(step, found):
        print('contexts on threads:', step, found or 'ok', flush=True)
        wrong.extend([step + ': ' + found] if found else [])

    # In turns, so that each draw follows one of another context.
    for shade in (0.0, 1.0, 0.0):
        for one in everyone:
            one.do(lambda: one.paint(shade))
    for one in everyone:
        expect('drawn in turns', one.do(lambda: one.check(0.0)))
    # A context deletes the framebuffer it drew into last; the next draw is another context's.
    for gone in everyone:
        gone.do(lambda: gone.paint(1.0))
        gone.do(gone.leave)
        for one in everyone:
            if one is not gone:
                one.do(lambda: one.paint(1.0))
                expect('after a framebuffer of another context was deleted', one.do(lambda: one.check(1.0)))
        gone.do(gone.target)
    # All of them at once.
    for one in everyone:
        one.begin(lambda one=one: one.busy(600))
    for one in everyone:
        expect('at once', one.wait())
    for one in everyone:
        one.do(lambda: egl.eglMakeCurrent(display, None, None, None))
        one.begin(None)
    return wrong


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--angle', required=True)
    parser.add_argument('--output', required=True)
    args = parser.parse_args()
    require = lambda value, message: (_ for _ in ()).throw(RuntimeError(message)) if not value else None
    directory = Path(args.angle).resolve()
    egl = ctypes.CDLL(str(directory / 'libEGL.dll'))
    gles = ctypes.CDLL(str(directory / 'libGLESv2.dll'))
    vp, i32, u32 = ctypes.c_void_p, ctypes.c_int32, ctypes.c_uint32
    egl.eglGetProcAddress.restype = vp; egl.eglGetProcAddress.argtypes = [ctypes.c_char_p]
    get_display = ctypes.CFUNCTYPE(vp, u32, vp, ctypes.POINTER(i32))(egl.eglGetProcAddress(b'eglGetPlatformDisplayEXT'))
    attributes = (i32 * 5)(EGL_PLATFORM_ANGLE_TYPE_ANGLE, EGL_PLATFORM_ANGLE_TYPE_D3D11_ANGLE,
                           EGL_PLATFORM_ANGLE_DEVICE_TYPE_ANGLE, EGL_PLATFORM_ANGLE_DEVICE_TYPE_D3D_WARP_ANGLE, EGL_NONE)
    display = get_display(EGL_PLATFORM_ANGLE_ANGLE, None, attributes)
    require(display, 'No EGL display')
    major, minor = i32(), i32()
    egl.eglInitialize.argtypes = [vp, ctypes.POINTER(i32), ctypes.POINTER(i32)]
    require(egl.eglInitialize(display, ctypes.byref(major), ctypes.byref(minor)), 'eglInitialize failed')
    egl.eglQueryString.restype = ctypes.c_char_p; egl.eglQueryString.argtypes = [vp, i32]
    config_attributes = (i32 * 13)(0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3021, 8, 0x3033, 0x0001, 0x3040, 0x0040, EGL_NONE)
    config, count = vp(), i32()
    egl.eglChooseConfig.argtypes = [vp, ctypes.POINTER(i32), ctypes.POINTER(vp), i32, ctypes.POINTER(i32)]
    require(egl.eglChooseConfig(display, config_attributes, ctypes.byref(config), 1, ctypes.byref(count)) and count.value == 1, 'No ES3 RGBA8 pbuffer config')
    egl.eglCreatePbufferSurface.restype = vp; egl.eglCreatePbufferSurface.argtypes = [vp, vp, ctypes.POINTER(i32)]
    surface = egl.eglCreatePbufferSurface(display, config, (i32 * 5)(0x3057, 64, 0x3056, 64, EGL_NONE))
    require(surface, 'No pbuffer')
    egl.eglCreateContext.restype = vp; egl.eglCreateContext.argtypes = [vp, vp, vp, ctypes.POINTER(i32)]
    context = egl.eglCreateContext(display, config, None, (i32 * 3)(0x3098, 3, EGL_NONE))
    require(context, 'No ES3 context')
    egl.eglMakeCurrent.argtypes = [vp, vp, vp, vp]
    require(egl.eglMakeCurrent(display, surface, surface, context), 'eglMakeCurrent failed')
    gles.glGetString.restype = ctypes.c_char_p; gles.glGetString.argtypes = [u32]
    gles.glClearColor.argtypes = [ctypes.c_float] * 4
    gles.glClearColor(0.0, 1.0, 0.0, 1.0)
    gles.glClear(0x4000)
    pixels = (ctypes.c_uint8 * (64 * 64 * 4))()
    gles.glReadPixels.argtypes = [i32, i32, i32, i32, u32, u32, vp]
    gles.glReadPixels(0, 0, 64, 64, 0x1908, 0x1401, pixels)
    green = all(tuple(pixels[i:i + 4]) == (0, 255, 0, 255) for i in range(0, len(pixels), 4))
    result = {'egl_version': f'{major.value}.{minor.value}', 'EGL_VENDOR': egl.eglQueryString(display, 0x3053).decode(),
              'EGL_VERSION': egl.eglQueryString(display, 0x3054).decode(), 'GL_VENDOR': gles.glGetString(0x1F00).decode(),
              'GL_RENDERER': gles.glGetString(0x1F01).decode(), 'GL_VERSION': gles.glGetString(0x1F02).decode(),
              'pbuffer_clear_verified': green, 'appcontainer': False}
    result['warp'] = 'Microsoft Basic Render Driver' in result['GL_RENDERER']
    egl.eglMakeCurrent(display, None, None, None)
    gles.glUniform4f.argtypes = [i32] + [ctypes.c_float] * 4
    gles.glBufferData.argtypes = [u32, ctypes.c_ssize_t, vp, u32]
    gles.glVertexAttribPointer.argtypes = [u32, i32, u32, ctypes.c_uint8, i32, vp]
    gles.glShaderSource.argtypes = [u32, i32, vp, vp]
    Path(args.output).write_text(json.dumps(result | {'contexts_on_threads': 'crashed'}, indent=2) + '\n')
    result['contexts_on_threads'] = threads(egl, gles, display, config) or 'ok'
    egl.eglTerminate.argtypes = [vp]
    egl.eglTerminate(display)
    Path(args.output).write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps(result, indent=2))
    sys.exit(0 if green and result['warp'] and result['contexts_on_threads'] == 'ok' else 1)


if __name__ == '__main__':
    main()
