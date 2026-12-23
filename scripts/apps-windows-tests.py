"""What real apps do that failed in beta 5 (art/framework/ACTIVITY-HOST.md,
"The Windows user's desktop"): the app patterns fixture (samples/art-apps,
built in CI by scripts/apps-fixture.py) run by run-app inside its
AppContainer in the automatic window mode, driven from outside as a user does.

The app itself checks what needs no user (colours, maps, sockets, /proc,
fonts, MediaStore, package lists ...) and writes name=ok to files/apps.txt.
From outside:
- a dialog shown before the activity's own window, with a popup over it, and
  a see-through activity must all stay in one desktop window of the app;
- Escape must leave the second screen (Back);
- ACTION_CREATE_DOCUMENT must show Windows' own Save dialog (a #32770 window
  of the run-app process, outside the AppContainer); the file the user names
  must hold exactly what the app wrote, with the mark of a downloaded file;
- a web link must ask the user first, with the address in the question, and
  do nothing when the user says no;
- run again at once after closing, the app must start again; that run draws on
  the GPU path (ANDRODOS_GPU=warp) and shows two TextureViews, one drawn with
  a Canvas and one with OpenGL ES: the window must show red above green; then
  it ends its own process, as an Exit button does, which is a normal end;
- a third run asks for the microphone, the camera and the location
  (art/framework/DEVICE-ACCESS.md): nothing is held before the question; closed
  without an answer it may ask again; No is kept and not asked about again; Yes
  is held, but not from a click in the question's first second; a decision
  taken back in the engine's file, as the manager writes it, is seen while the
  app runs. No device is opened here;
- a fourth run shows notifications (art/framework/ACTIVITY-HOST.md,
  "Notifications"): none before the user's Yes; what the engine gave Windows is
  read from the folder ANDRODOS_NOTIFICATIONS_TEST names, where a file also
  does what the user's click and dismissal do. Whether this Windows showed them
  is recorded, not required;
- a fifth run copies and pastes with this script as the other program
  ("The clipboard" there): text both ways, a sensitive text with Windows'
  formats that keep it out of the history, a text of another program marked so,
  nothing read or written while another window is in front, no log of a text.
"""
import argparse, contextlib, ctypes, importlib.util, json, os, platform, re, shutil, subprocess, tempfile, threading, time
import xml.etree.ElementTree
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'scripts' / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


pick = load('file_pick_windows_tests', 'file-pick-windows-tests.py')
app_run = load('app_windows_run', 'app-windows-run.py')
split = load('split_apk_windows_tests', 'split-apk-windows-tests.py')
tests = pick.tests
require, sha, wait = tests.require, tests.sha, pick.wait

APP_ID = 'com.androdos.appsfixture'
CHECKS = [*('as_android_' + name for name in ('time_zone', 'time_zones', 'file_types', 'http_agent', 'uncaught', 'maps', 'abi', 'library_of_library')),
          'dialog_popup', 'popup_shown', 'color_hsv', 'camera', 'path_iterator',
          'native_text', 'native_drawing', 'native_absent', 'native_parcels', 'native_libcore', 'native_metadata', 'region_decoder', 'mapped_file', 'expat', 'big_integer',
          'network_interfaces', 'pipe', 'pipe_streams', 'local_socket', 'socket_close', 'sysconf', 'services', 'ndk_trace', 'ndk_resolver', 'ndk_log', 'ndk_choreographer', 'ndk_services', 'ndk_shared_memory', 'ndk_hardware_buffer', 'ndk_fonts', 'ndk_image', 'ndk_surface_texture', 'ndk_media_format', 'ndk_media_audio', 'ndk_media_images', 'ndk_media_video', 'ndk_surface_control', 'packed_code', 'bitmap_parcel', 'media_router', 'file_dup', 'audio_record', 'proc', 'package_lists', 'change_icon', 'telephony', 'system_services', 'normal_permissions', 'battery_state', 'phone_listeners', 'own_process', 'other_packages', 'setting_values',
          'storage_volumes', 'audio_mode', 'job_scheduled', 'job', 'two_binders', 'download', 'finish_affinity', 'features', 'media_store', 'saved_files', 'bitmap_bytes', 'shared_memory', 'memory_info', 'pdf_document', 'pdf_edit', 'pdf_render', 'pdf_text', 'pdf_password', 'pdf_large', 'pdf_refused', 'pdf_save', 'animated_image', 'tone_generator', 'texture_image', 'emoji', 'scripts',
          'fonts', 'recreated', 'second_back', 'toast', 'settings', 'chooser', 'shared_text', 'save_asked', 'save', 'link']
SAVED_NAME = 'קובץ שמור.txt'
KEPT = {'ספר מהאפליקציה.pdf': '%PDF של האפליקציה\n'.encode('utf-8'), 'saved picture.png': b'by its path\n'}
SAVED_TEXT = 'נשמר דרך Windows\n'.encode('utf-8')
IDYES, IDNO, VK_ESCAPE, BM_CLICK = 6, 7, 0x1B, 0x00F5
DEVICE_CHECKS = ['unasked', 'dismissed', 'denied', 'denied_kept', 'allowed', 'taken_back', 'devices_end']
SHOWN_NAME = 'בדיקת התקנים'
DEVICE_WORDS = {'microphone': ('microphone', 'במיקרופון'), 'camera': ('camera', 'במצלמה'), 'location': ('location', 'במיקום')}


NOTICE_CHECKS = ['notices_unasked', 'notices_closed', 'notices_allowed', 'notices_posted', 'notices_updated', 'notices_clicked', 'notices_dismissed',
                 'notices_end', 'notices_off']
SW_MINIMIZE = 6


def downloads_folder():
    """The user's Downloads, as Windows knows it."""
    import ctypes
    from ctypes import wintypes
    text = ctypes.c_wchar_p()
    guid = (ctypes.c_ubyte * 16)(*__import__('uuid').UUID('374de290-123f-4565-9164-39c4925e467b').bytes_le)
    require(ctypes.windll.shell32.SHGetKnownFolderPath(guid, 0, wintypes.HANDLE(), ctypes.byref(text)) == 0, 'no Downloads folder')
    return Path(text.value)


@contextlib.contextmanager
def windows_zone(name):
    """Windows' time zone is `name` meanwhile."""
    tool = str(Path(os.environ['SystemRoot']) / 'System32/tzutil.exe')
    before = subprocess.run([tool, '/g'], capture_output=True, text=True, check=True).stdout.strip()
    subprocess.run([tool, '/s', name], check=True)
    try:
        yield
    finally:
        subprocess.run([tool, '/s', before], check=True)


def app_windows(dialogs):
    """The visible desktop windows of the app (its window class)."""
    found = []
    def each(h, _):
        if dialogs.user.IsWindowVisible(h) and dialogs.class_name(h) == 'AndroDosWindow':
            found.append(h)
        return True
    dialogs.user.EnumWindows(dialogs.proc_type(each), 0)
    return found


def message_text(dialogs, box):
    texts = []
    def each(h, _):
        texts.append(dialogs.title(h))
        return True
    dialogs.user.EnumChildWindows(box, dialogs.proc_type(each), 0)
    return '\n'.join(texts)


def start(engine, runtime, apk, framework, root, gpu=None, extra={}, app=APP_ID):
    env = {**{k: v for k, v in os.environ.items() if k not in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST')}, **extra}
    if gpu:
        env['ANDRODOS_GPU'] = gpu
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(apk), str(framework), sha(framework), str(root), app, '--window', 'auto',
                             '--internet'],  # as the manager starts an app that asks for INTERNET
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
    output = {}
    readers = [threading.Thread(target=lambda key, stream: output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
               for key, stream in [('stdout', proc.stdout), ('stderr', proc.stderr)]]
    for reader in readers:
        reader.start()
    return proc, output, readers


def devices_run(engine, runtime, apk, framework, root, files, dialogs, ui, out, result, need):
    """The third run: the user's decisions about the PC's devices, answered as a user does."""
    home, record = root / APP_ID, {}
    result['devices'] = record
    kept = home / 'device-access.txt'
    for name in ('textures', 'quit'):
        (files / name).unlink(missing_ok=True)
    (files / 'devices').write_text('')
    need(not kept.exists(), 'a decision before any question: %r' % (kept.read_text() if kept.exists() else None))
    (home / 'app-name.txt').write_text(SHOWN_NAME + '\n' + APP_ID + '\n', encoding='utf-8')  # the manager's part (DeviceAccess.WriteName)
    proc, output, readers = start(engine, runtime, apk, framework, root)
    said = lambda key: pick.read_report(files / 'apps.txt').get(key)
    alive = lambda: proc.poll() is None

    def question(device, answer):
        """One question: names the device and the app, then "close", "no" or "yes"."""
        box = dialogs.wait(proc.pid, 120) if alive() else None
        need(box, 'no question about the ' + device)
        if not box:
            return
        text = message_text(dialogs, box)
        record.setdefault('questions', []).append(text)
        need(any(word in text for word in DEVICE_WORDS[device]) and SHOWN_NAME in text and APP_ID in text, 'the question about the %s: %r' % (device, text))
        if answer == 'close':
            dialogs.user.PostMessageW(box, pick.WM_CLOSE, 0, 0)
        elif answer == 'no':
            dialogs.user.PostMessageW(dialogs.user.GetDlgItem(box, IDNO), BM_CLICK, 0, 0)
        else:
            yes = dialogs.user.GetDlgItem(box, IDYES)
            dialogs.user.PostMessageW(yes, BM_CLICK, 0, 0)  # too early: a click meant for the app
            time.sleep(0.3)
            need(dialogs.user.IsWindow(box) and dialogs.user.IsWindowVisible(box), 'a click in the first second was a Yes')
            time.sleep(1.5)
            dialogs.user.PostMessageW(yes, BM_CLICK, 0, 0)
        need(dialogs.gone(box, 30), 'the question about the %s stayed open' % device)

    try:
        question('microphone', 'close')
        need(wait(lambda: said('dismissed') or not alive(), 60) and said('dismissed'), 'no answer after the question was closed')
        need(not kept.exists(), 'a closed question was kept')
        question('microphone', 'no')
        question('camera', 'yes')
        question('location', 'yes')
        need(wait(lambda: said('allowed') or not alive(), 60) and said('allowed'), 'no answer after Yes')
        need(kept.is_file() and kept.read_bytes() == b'microphone=denied\nlocation=allowed\ncamera=allowed\n', 'kept: %r' % (kept.read_bytes() if kept.is_file() else None))
        shown = ui.window(5)
        kept.write_bytes(b'microphone=denied\nlocation=allowed\ncamera=denied\n')  # as DeviceAccess.Set writes it
        need(wait(lambda: said('devices_end') or not alive(), 180) and said('devices_end'), 'the app did not see the camera taken back')
        need(not dialogs.of_process(proc.pid), 'a kept No was asked about again')
        report = record['report'] = pick.read_report(files / 'apps.txt')
        for check in DEVICE_CHECKS:
            need(report.get(check) == 'ok', '%s: %r' % (check, report.get(check)))
        if shown and alive():
            ui.close(shown)
        proc.wait(timeout=180)
        for reader in readers:
            reader.join(30)
        need(proc.returncode == 0, 'the devices run ended with %r' % proc.returncode)
        stderr = output.get('stderr', '')
        lines = record['lines'] = [l[l.index('ANDRODOS_DEVICE_ACCESS'):][:200].strip() for l in stderr.splitlines() if 'ANDRODOS_DEVICE_ACCESS' in l]
        need(lines == ['ANDRODOS_DEVICE_ACCESS device=%s question=%s' % row for row in
                       [('microphone', 'dismissed'), ('microphone', 'denied'), ('camera', 'allowed'), ('location', 'allowed')]], 'the engine asked: %r' % lines)
        need(SHOWN_NAME not in stderr, 'the app\'s name is in the engine\'s log')
    finally:
        for left in dialogs.of_process(proc.pid) if alive() else []:
            dialogs.user.PostMessageW(left, pick.WM_CLOSE, 0, 0)
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        (out / 'devices.stderr.log').write_text(output.get('stderr', ''), encoding='utf-8')


def windows_notifications(name):
    """The app's notifications in Windows' own list, as another program reads it."""
    script = ("$null = [Windows.UI.Notifications.ToastNotificationManager, Windows.UI.Notifications, ContentType = WindowsRuntime]; "
              "@([Windows.UI.Notifications.ToastNotificationManager]::History.GetHistory('%s')).Count" % name)
    try:
        r = subprocess.run(['powershell.exe', '-NoProfile', '-Command', script], capture_output=True, text=True, timeout=60)
        return (r.stdout + r.stderr).strip()[:300]
    except (OSError, subprocess.SubprocessError) as error:
        return str(error)[:300]


def registered_name(name):
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, 'Software\\Classes\\AppUserModelId\\' + name) as key:
            return {value: winreg.QueryValueEx(key, value)[0] for value in ('DisplayName', 'IconUri', 'CustomActivator')}
    except OSError:
        return None


def notices_run(engine, runtime, apk, framework, root, files, dialogs, ui, out, result, need):
    """The fourth run: the app's notifications, answered, clicked and dismissed as a user does."""
    home, record, name = root / APP_ID, {}, 'AndroDos.App.' + APP_ID
    result['notifications'] = record
    kept = home / 'notifications.txt'
    (files / 'devices').unlink(missing_ok=True)
    (files / 'notices').write_text('')
    (home / 'app-name.txt').write_text(SHOWN_NAME + '\n' + APP_ID + '\n', encoding='utf-8')
    given = Path(tempfile.mkdtemp(prefix='AndroDos notifications '))
    need(not kept.exists(), 'a decision about notifications before any question')
    proc, output, readers = start(engine, runtime, apk, framework, root, extra={'ANDRODOS_NOTIFICATIONS_TEST': str(given)})
    said = lambda key: pick.read_report(files / 'apps.txt').get(key)
    alive = lambda: proc.poll() is None

    def shown():
        """What Windows was given and still has, by number: the lines of each."""
        found = {}
        for file in given.glob('*.xml'):
            try:
                toast = xml.etree.ElementTree.fromstring(file.read_text(encoding='utf-8'))
            except OSError:  # replaced at this moment
                continue
            lines = toast.findall('./visual/binding/text')
            found[int(file.stem)] = [line.text or '' for line in lines if not line.get('placement')]
        return found

    def number(text):
        return next((key for key, lines in shown().items() if lines[0].startswith(text)), None)

    def question(button):
        box = dialogs.wait(proc.pid, 120) if alive() else None
        need(box, 'no question about notifications')
        if not box:
            return
        text = message_text(dialogs, box)
        record.setdefault('questions', []).append(text)
        need(('notifications' in text or 'התראות' in text) and SHOWN_NAME in text and APP_ID in text, 'the question about notifications: %r' % text)
        time.sleep(1.5)  # Yes cannot be pressed in the first second
        if button is None:
            dialogs.user.PostMessageW(box, pick.WM_CLOSE, 0, 0)
        else:
            dialogs.user.PostMessageW(dialogs.user.GetDlgItem(box, button), BM_CLICK, 0, 0)
        need(dialogs.gone(box, 30), 'the question about notifications stayed open')

    try:
        question(None)
        need(wait(lambda: said('notices_closed') or not alive(), 60) and not kept.exists(), 'a closed question was kept, or not answered')
        need(not shown(), 'notifications before the user agreed: %r' % shown())
        question(IDYES)
        need(wait(lambda: said('notices_allowed') or not alive(), 60) and kept.is_file() and kept.read_bytes() == b'notifications=allowed\n', 'Yes was not kept')
        need(wait(lambda: number('MARK service') or not alive(), 60), 'the service\'s notification was not shown')
        need(wait(lambda: said('notices_updated') or not alive(), 60) and said('notices_updated'), 'no end of posting')
        again = wait(lambda: number('MARK <b>one</b> & "two" again') or not alive(), 30)
        time.sleep(3)  # what is cancelled is gone
        record['name'] = registered_name(name)
        need(record['name'] and record['name']['DisplayName'] == SHOWN_NAME and Path(record['name']['IconUri']).is_file(), 'the name for Windows: %r' % record['name'])
        record['windows_list'] = windows_notifications(name)
        now = shown()
        record['shown'] = {key: [line[:60] for line in lines] for key, lines in now.items()}
        need(sorted(lines[0][:13] for lines in now.values()) == ['MARK <b>one</', 'MARK long xxx', 'MARK transfer'], 'shown: %r' % record['shown'])
        chat, long_one = number('MARK <b>one</b>'), number('MARK long')
        # The override that turns text around (U+202E) and the bell are left out (notification_text.cpp).
        need(again and chat and now[chat] == ['MARK <b>one</b> & "two" again', 'שלום שני\nand a second line'], 'the text as Windows gets it: %r' % now.get(chat))
        need(long_one and len(now[long_one][0]) <= 201 and len(now[long_one][1]) <= 1001, 'a long text was not cut')
        # The click brings the window back and reaches the app; the dismissal too.
        window = ui.window(5)
        if window:
            dialogs.user.ShowWindow(window, SW_MINIMIZE)
            need(wait(lambda: dialogs.user.IsIconic(window), 10), 'the window was not minimized')
        (given / ('click-%s' % chat)).write_text('')
        need(wait(lambda: said('notices_clicked') or not alive(), 60) and said('notices_clicked'), 'the click did not reach the app')
        need(window and wait(lambda: not dialogs.user.IsIconic(window), 10), 'the click did not bring the window back')
        (given / ('dismiss-%s' % long_one)).write_text('')
        need(wait(lambda: said('notices_end') or not alive(), 60) and said('notices_end'), 'the dismissal did not reach the app')
        kept.write_bytes(b'notifications=denied\n')  # as AppNotifications.Set writes it
        need(wait(lambda: said('notices_off') or not alive(), 180) and said('notices_off'), 'the app did not see its notifications turned off')
        need(wait(lambda: not shown(), 10), 'left after they were turned off: %r' % shown())
        time.sleep(2)
        need(not shown(), 'shown while off: %r' % shown())
        report = record['report'] = pick.read_report(files / 'apps.txt')
        for check in NOTICE_CHECKS:
            need(report.get(check) == 'ok', '%s: %r' % (check, report.get(check)))
        window = ui.window(5)
        if window and alive():
            ui.close(window)
        proc.wait(timeout=180)
        for reader in readers:
            reader.join(30)
        need(proc.returncode == 0, 'the notifications run ended with %r' % proc.returncode)
        need(registered_name(name) is None, 'the name for Windows is left after the run')
        stderr = output.get('stderr', '')
        lines = record['lines'] = [l[l.index('ANDRODOS_NOTIFICATIONS'):][:200].strip() for l in stderr.splitlines() if 'ANDRODOS_NOTIFICATIONS' in l]
        # Whether this Windows showed them: evidence only, a server image may have them off.
        record['windows_took_them'] = not any('not shown' in l or 'windows setting' in l or 'error=' in l for l in lines)
        need([l.split('=')[1] for l in lines if ' question=' in l] == ['dismissed', 'allowed'], 'the engine asked: %r' % lines)
        popups = {l.split('key=')[1].split()[0]: 'popup=1' in l for l in reversed(lines) if ' show key=' in l}
        need(popups.get(str(chat)) and popups.get(str(long_one)) and list(popups.values()).count(True) == 2, 'popups: %r' % lines)
        need('MARK' not in stderr and 'ראשון' not in stderr and SHOWN_NAME not in stderr, 'a notification\'s text is in the engine\'s log')
    finally:
        for left in dialogs.of_process(proc.pid) if alive() else []:
            dialogs.user.PostMessageW(left, pick.WM_CLOSE, 0, 0)
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        (out / 'notifications.stderr.log').write_text(output.get('stderr', ''), encoding='utf-8')
        shutil.rmtree(given, ignore_errors=True)


class Clipboard:
    """Windows' clipboard, as another program uses it."""
    TEXT = 13
    PRIVATE = ['ExcludeClipboardContentFromMonitorProcessing', 'CanIncludeInClipboardHistory', 'CanUploadToCloudClipboard']

    def __init__(self):
        from ctypes import wintypes as w
        self.user, self.kernel = ctypes.WinDLL('user32', use_last_error=True), ctypes.WinDLL('kernel32', use_last_error=True)
        self.user.OpenClipboard.argtypes = [w.HWND]
        self.user.GetClipboardData.restype = ctypes.c_void_p
        self.user.SetClipboardData.argtypes, self.user.SetClipboardData.restype = [w.UINT, ctypes.c_void_p], ctypes.c_void_p
        self.user.RegisterClipboardFormatW.argtypes = [w.LPCWSTR]
        self.user.GetForegroundWindow.restype = w.HWND
        self.user.SetForegroundWindow.argtypes = [w.HWND]
        self.user.DestroyWindow.argtypes = [w.HWND]
        self.user.CreateWindowExW.restype = w.HWND
        self.user.CreateWindowExW.argtypes = [w.DWORD, w.LPCWSTR, w.LPCWSTR, w.DWORD] + [ctypes.c_int] * 4 + [w.HWND, w.HMENU, w.HINSTANCE, w.LPVOID]
        self.kernel.GlobalAlloc.argtypes, self.kernel.GlobalAlloc.restype = [w.UINT, ctypes.c_size_t], ctypes.c_void_p
        for name in ('GlobalLock', 'GlobalUnlock', 'GlobalSize'):
            getattr(self.kernel, name).argtypes = [ctypes.c_void_p]
        self.kernel.GlobalLock.restype, self.kernel.GlobalSize.restype = ctypes.c_void_p, ctypes.c_size_t
        # Another program's window: what is in front while the app is not.
        self.window = self.user.CreateWindowExW(0, 'STATIC', 'Another program', 0x10CF0000, 20, 20, 300, 200, None, None, None, None)
        require(self.window, 'no window of another program')

    def front(self, h):
        """The window in front, as after a click on it. A key press lets this process choose."""
        for _ in range(20):
            if self.user.GetForegroundWindow() == h:
                return True
            self.user.keybd_event(0x12, 0, 0, 0)
            self.user.SetForegroundWindow(h)
            self.user.keybd_event(0x12, 0, 2, 0)
            time.sleep(0.25)
        return self.user.GetForegroundWindow() == h

    def _open(self):
        require(wait(lambda: self.user.OpenClipboard(self.window), 10), 'the clipboard is held by another program')

    def write(self, text, private=False, other=False):
        self._open()
        try:
            require(self.user.EmptyClipboard(), 'EmptyClipboard')
            data = [(self.user.RegisterClipboardFormatW('AndroDos test'), b'not text')] if other else [(self.TEXT, (text + '\0').encode('utf-16-le'))]
            data += [(self.user.RegisterClipboardFormatW(name), bytes(4)) for name in self.PRIVATE[1:]] if private else []
            for number, value in data:
                memory = self.kernel.GlobalAlloc(2, len(value))
                ctypes.memmove(self.kernel.GlobalLock(memory), value, len(value))
                self.kernel.GlobalUnlock(memory)
                require(self.user.SetClipboardData(number, memory), 'SetClipboardData')
        finally:
            self.user.CloseClipboard()

    def _bytes(self, number):
        memory = self.user.GetClipboardData(number) if self.user.IsClipboardFormatAvailable(number) else None
        if not memory:
            return None
        value = ctypes.string_at(self.kernel.GlobalLock(memory), self.kernel.GlobalSize(memory))
        self.kernel.GlobalUnlock(memory)
        return value

    def read(self):
        """The text (or None), and the first number in each format that keeps it private (or None)."""
        self._open()
        try:
            text = self._bytes(self.TEXT)
            marks = [self._bytes(self.user.RegisterClipboardFormatW(name)) for name in self.PRIVATE]
        finally:
            self.user.CloseClipboard()
        return text and text.decode('utf-16-le').split('\0')[0], [value and int.from_bytes(value[:4], 'little') for value in marks]

    def close(self):
        self._open()
        self.user.EmptyClipboard()
        self.user.CloseClipboard()
        self.user.DestroyWindow(self.window)


def clips_run(engine, runtime, apk, framework, root, files, ui, out, result, need):
    """The fifth run: copy and paste between the app and another program (this script)."""
    record = result['clipboard'] = {}
    (files / 'notices').unlink(missing_ok=True)
    (files / 'clips').write_text('')
    plain, none = [None] * 3, (None, [None] * 3)
    clipboard = Clipboard()
    clipboard.write('windows ראשון\r\nשורה שנייה')
    proc, output, readers = start(engine, runtime, apk, framework, root)
    said = lambda key: pick.read_report(files / 'apps.txt').get(key)
    alive = lambda: proc.poll() is None

    def step(name, window, want):
        """One step of the app with this window in front, and Windows' clipboard after it."""
        need(clipboard.front(window), '%s: the window did not come to the front' % name)
        (files / ('clip-' + name)).write_text('')
        need(wait(lambda: said('clip_' + name) or not alive(), 30) and said('clip_' + name) == 'ok', 'clipboard %s: %r' % (name, said('clip_' + name)))
        time.sleep(0.5)
        found = record[name] = clipboard.read()
        need(tuple(found) == want, 'Windows\' clipboard after %s: %r' % (name, found))

    try:
        window = ui.window(420)
        require(window, 'no app window for the clipboard')
        time.sleep(2)
        step('read', window, ('app שלום\r\nline two', plain))
        step('own', window, ('app secret סוד', [0, 0, 0]))
        clipboard.write('windows password', private=True)
        step('sensitive', window, ('windows password', [None, 0, 0]))
        clipboard.write('', other=True)
        step('other', window, none)
        clipboard.write('windows not for the background')
        step('background', clipboard.window, ('windows not for the background', plain))
        clipboard.write('x' * 1000001)
        step('large', window, none)
        # The right mouse button on a selected text: its context menu, with Copy.
        x, y = map(int, said('clip_point').split())
        for message, buttons in ((0x0204, 2), (0x0205, 0)):  # WM_RBUTTONDOWN, WM_RBUTTONUP
            ui.user.PostMessageW(window, message, buttons, y << 16 | x)
            time.sleep(0.1)
        time.sleep(2)
        (out / 'context-menu.bmp').write_bytes(ui.capture(window))
        step('menu', window, ('Clips העתקה', plain))
        record['report'] = pick.read_report(files / 'apps.txt')
        if alive():
            ui.close(window)
        proc.wait(timeout=180)
        for reader in readers:
            reader.join(30)
        need(proc.returncode == 0, 'the clipboard run ended with %r' % proc.returncode)
        stderr = output.get('stderr', '')
        need(not any(text in stderr for text in ('שורה שנייה', 'line two', 'app secret', 'windows password', 'from the background', 'not for the background', 'xxxxxxxx')),
             'a copied text is in the engine\'s log')
    finally:
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        (out / 'clipboard.stderr.log').write_text(output.get('stderr', ''), encoding='utf-8')
        clipboard.close()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'angle', 'output']:
        p.add_argument('--' + n, required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ['amd64', 'x86_64'], 'Actual Windows x64 required')
    engine, native = Path(a.engine).resolve(), Path(a.native_build).resolve()
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    framework_dir = Path(a.framework).resolve()
    manifest = json.loads((framework_dir / 'report.json').read_text())
    framework = framework_dir / manifest['output']['file']
    require(sha(framework) == manifest['output']['sha256'], 'Changed Framework candidate')
    fixture = Path(a.resource_fixture).resolve()
    fixture_report = json.loads((fixture / 'report.json').read_text())
    font_apk = fixture / 'resource-fixture.apk'
    require(fixture_report['official_apk_v2_verified'] and fixture_report['apk']['sha256'] == sha(font_apk), 'Changed signed resource APK')
    apps_report = json.loads((fixture / 'apps/report.json').read_text())
    row = apps_report['apps']['apps']
    apk = fixture / 'apps' / row['file']
    require(apps_report['official_apk_v2_verified'] and row['package'] == APP_ID and sha(apk) == row['sha256'], 'Unverified app patterns fixture')
    source_dir = ROOT / 'samples/art-apps'
    require(sorted(apps_report['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source_dir).as_posix(), 'sha256': sha(f)}
            for f in source_dir.rglob('*') if f.is_file()], key=lambda r: r['file']), 'Changed app patterns fixture sources')
    system = native / 'runtime/system'
    user_files = Path(tempfile.mkdtemp(prefix='AndroDos user files '))
    target = user_files / SAVED_NAME
    library = Path(tempfile.gettempdir()) / 'AndroDos app patterns שלום'
    root = library / 'data'  # with the APK in apks\\, as the manager keeps them
    stored = library / 'apks' / (row['sha256'] + '.apk')
    placed = root / APP_ID / 'first/app' / APP_ID / 'base.apk'
    profile = 'AndroDos.App.' + APP_ID
    files = root / APP_ID / 'first/user/0' / APP_ID / 'files'
    failures = []
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture': row, 'failures': failures}
    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    def need(ok, what):
        if not ok:
            failures.append(what)
    def said(key):
        return pick.read_report(files / 'apps.txt').get(key)
    ui, dialogs = tests.ProductRunUser(), pick.Dialogs()
    proc = None
    shutil.rmtree(downloads_folder() / 'AndroDos' / APP_ID, ignore_errors=True)  # of an earlier run of this script
    shutil.rmtree(library, ignore_errors=True)
    tests.delete_app_profile(profile)
    stored.parent.mkdir(parents=True)
    shutil.copy(apk, stored)
    apk = stored
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['angle'] = app_run.stage_angle(Path(a.angle).resolve(), native / 'runtime')
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        save()
        started = time.time()
        with windows_zone('Israel Standard Time'):  # the hosts are in UTC
            proc, output, readers = start(engine, native / 'runtime', apk, framework, root)
            h = ui.window(420)
            wait(lambda: said('as_android_library_of_library') or proc.poll() is not None, 60)
        require(h, 'no app window')
        result['window_seconds'] = round(time.time() - started, 1)
        # One desktop window, whatever the app shows: counted twenty times a second to the end. While one screen
        # replaces another its new window is shown just before the old one goes: more than one, for how long at most.
        counts, counting, more = {}, [True], [0.0]
        def count():
            since = None
            while counting[0]:
                now, number = time.time(), len(app_windows(dialogs))
                counts[number] = counts.get(number, 0) + 1
                since = (since or now) if number > 1 else None
                more[0] = max(more[0], now - since if since else 0)
                time.sleep(0.05)
        counter = threading.Thread(target=count, daemon=True)
        counter.start()
        alive = lambda: proc.poll() is None
        need(wait(lambda: said('through') or not alive(), 240) and said('through'), 'the see-through screen did not show')
        shown = ui.window(5)
        if shown:
            (out / 'through.bmp').write_bytes(ui.capture(shown))
        need(wait(lambda: said('second') or not alive(), 60) and said('second'), 'the second screen did not show')
        time.sleep(1)
        shown = ui.window(5)
        if shown and alive():
            ui.key(shown, VK_ESCAPE)
        need(wait(lambda: said('second_back') or not alive(), 60) and said('second_back'), 'Escape did not go back')
        need(wait(lambda: said('save_asked') or not alive(), 120) and said('save_asked'), 'the app did not ask to save')
        dialog = dialogs.wait(proc.pid, 60) if alive() else None
        need(dialog, 'no Save dialog of the run-app process')
        if dialog:
            result['save_dialog_title'] = dialogs.title(dialog)
            time.sleep(1.5)
            result['save_dialog_boxes'], result['save_typed'] = dialogs.save_as(dialog, target, 'apps.txt')
            need(result['save_typed'] == str(target), 'the name typed: %r' % result['save_typed'])
            need(dialogs.gone(dialog, 30), 'the Save dialog stayed open')
        question = None
        if wait(lambda: said('link') or not alive(), 60) and alive():
            question = dialogs.wait(proc.pid, 60)
        need(question, 'no question before the link')
        if question:
            result['link_question'] = message_text(dialogs, question)
            need('https://example.com/?q=%D7%A9%D7%9C%D7%95%D7%9D' in result['link_question'], 'the question does not show the address: %r' % result['link_question'])
            time.sleep(1)
            dialogs.press(question, IDNO)
            need(dialogs.gone(question, 30), 'the question stayed open')
        need(wait(lambda: said('end') == '1' or not alive(), 60) and said('end') == '1', 'the app did not finish its list')
        counting[0] = False
        counter.join(5)
        result['desktop_windows'] = counts
        result['second_window_seconds'] = round(more[0], 3)
        need(set(counts) <= {0, 1, 2} and counts.get(1), 'the app had more than two desktop windows, or none: %r' % counts)
        need(more[0] < 0.5, 'the app had a second desktop window for %.2f seconds: %r' % (more[0], counts))
        report = result['report'] = pick.read_report(files / 'apps.txt')
        for check in CHECKS:
            need(report.get(check) == 'ok', '%s: %r' % (check, report.get(check)))
        result['saved_files'] = [f.read_text(encoding='utf-8') for f in root.rglob('saved-files.txt')]  # the engine's own list
        need(target.is_file() and target.read_bytes() == SAVED_TEXT, 'the saved file: %r' % (target.read_bytes()[:80] if target.is_file() else None))
        # What the app saved for its user, by itself: Downloads\\AndroDos\\<the app>, no dialog, marked as downloaded.
        own = downloads_folder() / 'AndroDos' / (root / APP_ID / 'downloads-folder.txt').read_text(encoding='utf-8').strip()
        wait(lambda: all((own / name).is_file() for name in KEPT), 30)
        time.sleep(4)  # what must not come would have come
        result['kept_folder'], result['kept_files'] = own.name, sorted(p.name for p in own.iterdir()) if own.is_dir() else []
        need(result['kept_files'] == sorted(KEPT), 'the files in the app\'s folder in Downloads: %r' % result['kept_files'])
        for name, text in KEPT.items():
            if (own / name).is_file():
                need((own / name).read_bytes() == text, 'the kept file %s has other bytes' % name)
                need('ZoneId=3' in Path(str(own / name) + ':Zone.Identifier').read_text(), 'the kept file %s is not marked as downloaded' % name)
        mark = Path(str(target) + ':Zone.Identifier')
        try:
            result['mark'] = mark.read_text()
        except OSError as error:
            result['mark'] = str(error)
        need('ZoneId=3' in result['mark'], 'the saved file is not marked as downloaded: %r' % result['mark'])
        shown = ui.window(5)
        if shown:
            size = ui.size(shown)
            result['client'] = list(size)
            need(size[0] < size[1], 'the automatic window is not a phone\'s: %r' % (size,))
            (out / 'end.bmp').write_bytes(ui.capture(shown))
        # Closed and opened again at once: the second run waits for the first to end.
        shutil.copy(files / 'apps.txt', out / 'apps.txt')
        (files / 'textures').write_text('')
        if alive() and shown:
            ui.close(shown)
        second, second_output, second_readers = start(engine, native / 'runtime', apk, framework, root, 'warp')
        try:
            proc.wait(timeout=180)
            for reader in readers:
                reader.join(30)
            again = wait(lambda: app_windows(dialogs) or second.poll() is not None, 300)
            result['reopened'] = bool(again and second.poll() is None and app_windows(dialogs))
            wait(lambda: 'texture_canvas' in pick.read_report(files / 'apps.txt') and said('end') == '1' or second.poll() is not None, 120)
            textures = result['textures'] = pick.read_report(files / 'apps.txt')
            for check in ('texture_canvas', 'texture_gl'):
                need(textures.get(check) == 'ok', '%s: %r %r' % (check, textures.get(check), textures.get(check + '_thread')))
            shown = ui.window(5)
            if shown and second.poll() is None:
                image = ui.capture(shown, True)  # as the desktop composed it: the frames are a GPU swap chain's
                (out / 'textures.bmp').write_bytes(image)
                width, height = ui.size(shown)
                colours = result['texture_colours'] = [split.bmp_pixel(image, width // 2, height * part // 4) for part in (1, 3)]
                need(split.close_to(colours[0], (255, 0, 0), 8) and split.close_to(colours[1], (0, 255, 0), 8), 'the TextureViews show %r' % colours)
            else:
                need(False, 'the TextureViews have no window')
            (files / 'quit').write_text('')  # its Exit button: Process.killProcess(Process.myPid())
            wait(lambda: second.poll() is not None, 60)
        finally:
            if second.poll() is None:
                second.kill()
                second.wait()
            for reader in second_readers:
                reader.join(30)
            (out / 'second.stderr.log').write_text(second_output.get('stderr', ''), encoding='utf-8')
        need('ANDRODOS_APP_KILLED_ITSELF signal=9' in second_output.get('stderr', ''), 'the app did not end its own process')
        need(result['reopened'] and second.returncode == 0, 'run again at once: opened %r exit %r' % (result['reopened'], second.returncode))
        # One file on the disk under two names, as a phone keeps one APK of an app; a full copy that an engine before
        # 0.2.0.11 left is replaced by it at the next run.
        same = result['one_apk'] = {'first': placed.is_file() and os.path.samefile(placed, stored)}
        placed.unlink(missing_ok=True)
        shutil.copy(stored, placed)
        devices_run(engine, native / 'runtime', apk, framework, root, files, dialogs, ui, out, result, need)
        same.update(after_a_copy=placed.is_file() and os.path.samefile(placed, stored), names=os.stat(stored).st_nlink, unchanged=sha(stored) == row['sha256'])
        need(same['first'] and same['after_a_copy'] and same['unchanged'], 'the APK is on the disk twice, or changed: %r' % same)
        notices_run(engine, native / 'runtime', apk, framework, root, files, dialogs, ui, out, result, need)
        clips_run(engine, native / 'runtime', apk, framework, root, files, ui, out, result, need)
        stderr = output.get('stderr', '')
        try:
            proof = json.loads(output.get('stdout', '') or 'null') or {}
        except ValueError:
            proof = {}
        result['exit'] = proc.returncode
        need('ANDRODOS_APP_APKS_SHARED=1 of 1' in stderr, 'the engine copied the APK')
        need(proc.returncode == 0 and proof.get('passed') is True and proof.get('appcontainer') == 1, 'run failed: exit %r' % proc.returncode)
        lines = [l[l.index('ANDRODOS_DESKTOP'):][:200] for l in stderr.splitlines() if 'ANDRODOS_DESKTOP' in l]
        result['desktop_lines'] = lines
        for line in ('ANDRODOS_DESKTOP request=save answer=chosen', 'ANDRODOS_DESKTOP request=link answer=declined'):
            need(line in lines, 'missing %r in %r' % (line, lines))
        need(SAVED_NAME not in stderr and 'example.com' not in '\n'.join(lines), 'a name or an address is in the engine\'s log')
        # The app's own handler took the exception; the log has it all the same.
        need('FATAL EXCEPTION: fails' in stderr and 'thrown to be in the log' in stderr, 'an uncaught exception is not in the log')
        faults = [l[:200] for l in stderr.splitlines() if pick.FAULTS.search(l)][:5]
        need(not faults, 'faults in the log: %r' % faults)
        result['passed'] = not failures
    except Exception as error:
        failures.append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        if proc is not None:
            for left in dialogs.of_process(proc.pid) if proc.poll() is None else []:
                dialogs.user.PostMessageW(left, pick.WM_CLOSE, 0, 0)
            if proc.poll() is None:
                proc.kill()
                proc.wait()
            for reader in readers:
                reader.join(30)
            (out / 'stderr.log').write_text(output.get('stderr', ''), encoding='utf-8')
            (out / 'stdout.log').write_text(output.get('stdout', ''), encoding='utf-8')
            if files.joinpath('apps.txt').is_file() and not (out / 'apps.txt').exists():
                shutil.copy(files / 'apps.txt', out / 'apps.txt')
        for name in ['libEGL.dll', 'libGLESv2.dll']:  # the next gates run without them
            (native / 'runtime' / name).unlink(missing_ok=True)
        tests.delete_app_profile(profile)
        shutil.rmtree(library, ignore_errors=True)
        shutil.rmtree(system, ignore_errors=True)
        shutil.rmtree(user_files, ignore_errors=True)
        save()
    print(json.dumps({'passed': result['passed'], 'failures': failures}, ensure_ascii=False), flush=True)
    require(result['passed'], 'App patterns gate failed:\n' + '\n'.join(failures))


if __name__ == '__main__':
    main()
