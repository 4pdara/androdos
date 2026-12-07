"""Check a built ANGLE on Windows: an EGL display on D3D11 WARP, a pbuffer, a clear and a readback.

Outside the AppContainer; the engine's own check runs inside it. Records the
EGL and GL identity strings (the renderer names the D3D adapter, e.g. WARP).
"""
import argparse, ctypes, json, sys
from pathlib import Path

EGL_NONE = 0x3038
EGL_PLATFORM_ANGLE_ANGLE = 0x3202
EGL_PLATFORM_ANGLE_TYPE_ANGLE = 0x3203
EGL_PLATFORM_ANGLE_TYPE_D3D11_ANGLE = 0x3208
EGL_PLATFORM_ANGLE_DEVICE_TYPE_ANGLE = 0x3209
EGL_PLATFORM_ANGLE_DEVICE_TYPE_D3D_WARP_ANGLE = 0x320B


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
    egl.eglTerminate.argtypes = [vp]
    egl.eglTerminate(display)
    Path(args.output).write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps(result, indent=2))
    sys.exit(0 if green and result['warp'] else 1)


if __name__ == '__main__':
    main()
