"""What the taskbar shows while Setup updates AndroDos (a user saw Windows' own program icon there instead of AndroDos's).
Runs given Setups one after another as the manager starts them, and records every window of Setup: its class, its icons
(WM_GETICON, the class's), its AppUserModelID, and pictures of the taskbar."""
import argparse, ctypes, hashlib, json, os, subprocess, sys, time
from ctypes import wintypes as wt
from pathlib import Path

from PIL import Image, ImageGrab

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
    window = user.FindWindowW('Shell_TrayWnd', None)
    if not window:
        return 'no taskbar'
    r = wt.RECT()
    user.GetWindowRect(wt.HWND(window), ctypes.byref(r))
    ImageGrab.grab((r.left, r.top, r.right, r.bottom), all_screens=True).save(path)
    return [r.left, r.top, r.right, r.bottom]


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--first')
    p.add_argument('--then', nargs='+', required=True)
    p.add_argument('--output', required=True)
    a = p.parse_args()
    out = Path(a.output)
    out.mkdir(parents=True)
    ctypes.windll.shcore.SetProcessDpiAwareness(2)
    report = {'windows_own_icon': picture(user.LoadIconW(None, 32512)), 'runs': []}
    exe = Path(os.environ['LOCALAPPDATA']) / 'Programs/AndroDos/AndroDos.exe'
    if a.first:
        print(subprocess.run([a.first, '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'], timeout=900).returncode)
    if not user.FindWindowW('Shell_TrayWnd', None):
        subprocess.Popen(['explorer.exe'])
        time.sleep(15)
    for number, setup in enumerate(a.then):
        run = {'setup': Path(setup).name, 'looks': []}
        report['runs'].append(run)
        manager = a.first and subprocess.Popen([str(exe), '--root', str(out.resolve() / ('library%d' % number))])
        time.sleep(12 if manager else 2)
        run['bar_before'] = bar(out / ('%d-before.png' % number))
        run['before'] = windows()
        started = time.time()
        proc = subprocess.Popen([setup, '/SILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/CLOSEAPPLICATIONS'], cwd=os.environ['TEMP'])
        time.sleep(0.4)
        if manager:
            manager.terminate()
        last = None
        while proc.poll() is None and time.time() - started < 600:
            seen = windows()
            if seen != last:
                last = seen
                at = round(time.time() - started, 1)
                run['looks'].append({'at': at, 'windows': seen})
                bar(out / ('%d-%05.1f.png' % (number, at)))
            elif int(time.time() - started) % (5 if a.first else 1) == 0:
                bar(out / ('%d-t%03d.png' % (number, int(time.time() - started))))
            time.sleep(0.3)
        run['exit'], run['seconds'] = proc.poll(), round(time.time() - started, 1)
        time.sleep(3)
    (out / 'report.json').write_text(json.dumps(report, indent=1, ensure_ascii=False), encoding='utf-8')
    print(json.dumps(report, indent=1, ensure_ascii=False)[:20000])


main()
