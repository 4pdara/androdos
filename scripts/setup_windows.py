"""The windows of Setup and what the taskbar has for them (scripts/update-windows-tests.py). Windows asks a window for its
icon (WM_GETICON); one that does not answer in time gets the icon of its class, and without one the icon of any program:
a user saw that while Setup updated AndroDos."""
import ctypes, hashlib, threading, time
from ctypes import wintypes as wt
from pathlib import Path

user, kernel, gdi = ctypes.WinDLL('user32'), ctypes.WinDLL('kernel32'), ctypes.WinDLL('gdi32')
ENUM = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
user.SendMessageTimeoutW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM, wt.UINT, wt.UINT, ctypes.POINTER(ctypes.c_size_t)]
user.GetClassLongPtrW.restype = ctypes.c_size_t
user.GetClassLongPtrW.argtypes = [wt.HWND, ctypes.c_int]
user.GetWindowLongPtrW.restype = ctypes.c_ssize_t
user.GetWindowLongPtrW.argtypes = [wt.HWND, ctypes.c_int]
user.GetWindow.restype = wt.HWND
user.GetWindow.argtypes = [wt.HWND, wt.UINT]
user.FindWindowW.restype = wt.HWND
user.DrawIconEx.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_void_p, ctypes.c_int, ctypes.c_int, wt.UINT, ctypes.c_void_p, wt.UINT]
user.GetDC.restype = wt.HDC
user.ReleaseDC.argtypes = [wt.HWND, wt.HDC]
user.LoadIconW.restype = ctypes.c_void_p
user.LoadIconW.argtypes = [wt.HINSTANCE, ctypes.c_void_p]
for f in (gdi.CreateCompatibleDC, gdi.CreateCompatibleBitmap, gdi.SelectObject):
    f.restype = ctypes.c_void_p
gdi.CreateCompatibleDC.argtypes = [ctypes.c_void_p]
gdi.CreateCompatibleBitmap.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
gdi.SelectObject.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
gdi.GetPixel.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
gdi.DeleteObject.argtypes = gdi.DeleteDC.argtypes = [ctypes.c_void_p]
kernel.OpenProcess.restype = wt.HANDLE
kernel.QueryFullProcessImageNameW.argtypes = [wt.HANDLE, wt.DWORD, wt.LPWSTR, ctypes.POINTER(wt.DWORD)]


def picture(icon):
    """The icon's pixels at 32, as a hash; 0: none."""
    if not icon:
        return None
    screen = user.GetDC(None)
    dc = gdi.CreateCompatibleDC(screen)
    bitmap = gdi.CreateCompatibleBitmap(screen, 32, 32)
    old = gdi.SelectObject(dc, bitmap)
    user.DrawIconEx(dc, 0, 0, icon, 32, 32, 0, None, 3)
    pixels = [gdi.GetPixel(dc, x, y) & 0xffffff for y in range(0, 32, 2) for x in range(0, 32, 2)]
    gdi.SelectObject(dc, old), gdi.DeleteObject(bitmap), gdi.DeleteDC(dc), user.ReleaseDC(None, screen)
    return hashlib.sha256(repr(pixels).encode()).hexdigest()[:12]


def image_of(window):
    owner = wt.DWORD()
    user.GetWindowThreadProcessId(window, ctypes.byref(owner))
    handle = kernel.OpenProcess(0x1000, False, owner.value)
    name, size = ctypes.create_unicode_buffer(1024), wt.DWORD(1024)
    if handle:
        kernel.QueryFullProcessImageNameW(handle, 0, name, ctypes.byref(size))
        kernel.CloseHandle(wt.HANDLE(handle))
    return owner.value, name.value


def ask(window, kind):
    answer = ctypes.c_size_t()
    return answer.value if user.SendMessageTimeoutW(window, 0x7F, kind, 0, 2, 300, ctypes.byref(answer)) else 'silent'


def windows():
    found = []

    def each(window, _):
        if user.IsWindowVisible(window):
            process, image = image_of(window)
            named = ctypes.create_unicode_buffer(256)
            user.GetClassNameW(window, named, 256)
            if 'androdos' in image.lower() or image.lower().endswith('.tmp') or named.value == 'Ghost':
                cls, title = ctypes.create_unicode_buffer(256), ctypes.create_unicode_buffer(256)
                user.GetClassNameW(window, cls, 256), user.GetWindowTextW(window, title, 256)
                icons = {name: ask(window, kind) for name, kind in (('small', 0), ('big', 1), ('small2', 2))}
                icons.update(class_big=user.GetClassLongPtrW(window, -14), class_small=user.GetClassLongPtrW(window, -34))
                found.append({'process': process, 'image': Path(image).name, 'hung': bool(user.IsHungAppWindow(window)), 'class': cls.value, 'title': title.value,
                              'owner': bool(user.GetWindow(window, 4)), 'exstyle': hex(user.GetWindowLongPtrW(window, -20)),
                              'icons': {k: v if v == 'silent' else picture(v) for k, v in icons.items()}})
        return True
    user.EnumWindows(ENUM(each), 0)
    return found


def bar(path):
    from PIL import ImageGrab
    window = user.FindWindowW('Shell_TrayWnd', None)
    if not window:
        return 'no taskbar'
    r = wt.RECT()
    user.GetWindowRect(wt.HWND(window), ctypes.byref(r))
    ImageGrab.grab((r.left, r.top, r.right, r.bottom), all_screens=True).save(path)
    return [r.left, r.top, r.right, r.bottom]


class Watch(threading.Thread):
    """Looks at Setup's wizard until stopped: every state of it, and pictures of the taskbar beside them."""

    def __init__(self, pictures):
        super().__init__(daemon=True)
        self.pictures, self.seen, self.done, self.error = Path(pictures), [], threading.Event(), None

    def run(self):
        try:
            started, last, number = time.time(), None, 0
            while not self.done.wait(0.3):
                found = [w for w in windows() if w['class'] == 'TWizardForm']
                if found and found != last:
                    self.seen.append({'at': round(time.time() - started, 1), 'windows': found})
                if found and (found != last or number < 12):
                    time.sleep(0.5)  # the taskbar's button comes after the window
                    bar(self.pictures / ('taskbar-%02d.png' % number))
                    number += 1
                last = found
        except Exception as error:
            self.error = '%s: %s' % (type(error).__name__, error)

    def check(self):
        """What is wrong with the icons, or None."""
        self.done.set()
        self.join(30)
        general = picture(user.LoadIconW(None, 32512))
        wizards = [w['icons'] for look in self.seen for w in look['windows']]
        if self.error or not wizards:
            return self.error or 'no window of Setup was seen'
        for icons in wizards:
            if icons['class_big'] in (None, general) or icons['class_small'] in (None, general):
                return 'a window of Setup has no icon for Windows when it is busy: %r' % icons
            if icons['big'] not in ('silent', icons['class_big']) or icons['small2'] not in ('silent', icons['class_small']):
                return 'the icons of a window of Setup differ: %r' % icons
        return None
