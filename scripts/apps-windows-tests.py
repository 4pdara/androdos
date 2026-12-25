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
  a Canvas and one with OpenGL ES, and a View that draws an engine's OpenGL ES
  frames through their hardware buffers, as Flutter does: the window must show
  red above green above blue, the last frame's colour; then it ends its own process, as an Exit button does, which is a normal end;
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
  nothing read or written while another window is in front, no log of a text;
- the sixth runs go back and forward (art/framework/WINDOW-HOST.md, "Back"), in
  Hebrew, in English, and in Hebrew with a left-to-right language chosen for
  AndroDos itself: swipes of a touchpad as Windows sends them to a window
  (WM_MOUSEHWHEEL), and the Back button in the title bar: its place, its name,
  its press, and that it takes no focus. A touchpad itself is not in a CI
  machine: that its fingers give these messages is not tested here;
- then the window is minimised and shown again (WINDOW-HOST.md, "Minimising"),
  in the automatic window and in full screen: by the message a click on the
  taskbar button sends, by the app itself (moveTaskToBack), with a see-through
  screen over the first, and by the bar at the top of a full-screen window,
  with the pointer and with the keyboard. Each time the app must be told what
  Android tells it, keep its one desktop window, and draw again. A screen that
  the app opens there comes with the app's return, not before. The taskbar
  itself is not pressed;
- and it plays while its sound device goes away, and with none at the start
  (MEDIA-HOST.md, "The output device"; ANDRODOS_AUDIO_TEST puts a device of the
  test's own in place of Windows': a CI machine has none);
- the last runs close the window of an app that its user keeps running in the
  background (art/framework/BACKGROUND-HOST.md): no window, but the process,
  its icon in the notification area, an alarm, a notification and the memory it
  takes; the icon's messages as Explorer sends them, its menu, a second launch
  and a click on the notification bring back the same screen as it was; Close
  ends every process, also of an app that hangs, and so does the end of the
  session; an app that waits for ever before its first window is known as stuck
  after a minute, a second launch ends it and starts anew, and the manager can
  end it; with the choice taken back the X ends the app; closed while it is
  minimised it is told nothing twice, and comes back to the screen. How the icon looks,
  and where Windows puts it, is for a person to see;
- and at the end the device's sounds and an alarm clock (art/framework/SOUNDS-HOST.md):
  the default sounds and the lists, played sounds compared with what Android's own
  decoder made of them, the answers of Settings' pages, the sound picker and the sound
  page (used from inside the process; Escape from outside), who plays a notification's
  sound, and an alarm that rings while the window is closed: its notification with
  Windows' alarm scenario, its button, and its screen when the app is opened. That a
  person hears it, and how Windows shows the notification, is not tested here.
- a calendar app twice (art/framework/CALENDAR-HOST.md): the permission before and
  after the request, a calendar on the device, events, a weekly one over a change of
  the clock with changed occurrences, days, search, an observer; the second run finds
  them and gets the reminder of the first.
"""
import argparse, contextlib, ctypes, importlib.util, json, os, platform, re, shutil, subprocess, sys, tempfile, threading, time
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
CHECKS = [*('as_android_' + name for name in ('time_zone', 'time_zones', 'file_types', 'http_agent', 'class_loaders', 'uncaught', 'maps', 'abi', 'provider_order', 'library_of_library')),
          'dialog_popup', 'popup_shown', 'color_hsv', 'camera', 'path_iterator',
          'native_text', 'native_drawing', 'picture_files', 'native_absent', 'native_parcels', 'native_libcore', 'native_metadata', 'renderscript', 'region_decoder', 'mapped_file', 'file_names', 'expat', 'big_integer',
          'network_interfaces', 'pipe', 'pipe_streams', 'local_socket', 'ads', 'socket_close', 'sysconf', 'services', 'ndk_trace', 'ndk_resolver', 'ndk_log', 'ndk_choreographer', 'ndk_services', 'ndk_shared_memory', 'ndk_hardware_buffer', 'ndk_fonts', 'ndk_image', 'ndk_surface_texture', 'ndk_media_format', 'ndk_media_audio', 'ndk_media_images', 'ndk_image_textures', 'ndk_media_video', 'ndk_surface_control', 'ndk_critical', 'ndk_stop_threads', 'ndk_own_pages', 'ndk_reserved_address', 'ndk_java_file', 'ndk_watch', 'ndk_seals', 'ndk_environment', 'ndk_thread_ends', 'ndk_java_threads', 'ndk_fences', 'video_images', 'ndk_ads', 'audio_devices', 'packed_code', 'bitmap_parcel', 'media_router', 'replace_open_file', 'file_dup', 'audio_record', 'proc', 'package_lists', 'change_icon', 'telephony', 'system_services', 'normal_permissions', 'battery_state', 'phone_listeners', 'own_process', 'other_packages', 'setting_values',
          'storage_volumes', 'chmod_command', 'audio_mode', 'job_scheduled', 'job', 'two_binders', 'download', 'finish_affinity', 'features', 'media_store', 'saved_files', 'bitmap_bytes', 'shared_memory', 'memory_info', 'pdf_document', 'pdf_edit', 'pdf_render', 'pdf_text', 'pdf_password', 'pdf_large', 'pdf_refused', 'pdf_save', 'animated_image', 'tone_generator', 'texture_image', 'hardware_images', 'hardware_bitmaps', 'emoji', 'scripts',
          'fonts', 'main_stack', 'recreated', 'second_back', 'toast', 'settings', 'chooser', 'shared_text', 'save_asked', 'save', 'link']
SAVED_NAME = 'קובץ שמור.txt'
KEPT = {'ספר מהאפליקציה.pdf': '%PDF של האפליקציה\n'.encode('utf-8'), 'saved picture.png': b'by its path\n'}
SAVED_TEXT = 'נשמר דרך Windows\n'.encode('utf-8')
IDYES, IDNO, VK_ESCAPE, BM_CLICK = 6, 7, 0x1B, 0x00F5
DEVICE_CHECKS = ['unasked', 'dismissed', 'denied', 'denied_kept', 'allowed', 'taken_back', 'devices_end']
SHOWN_NAME = 'בדיקת התקנים'
DEVICE_WORDS = {'microphone': ('microphone', 'במיקרופון'), 'camera': ('camera', 'במצלמה'), 'location': ('location', 'במיקום')}


NOTICE_CHECKS = ['notices_unasked', 'notices_closed', 'notices_allowed', 'notices_posted', 'notices_updated', 'notices_clicked', 'notices_dismissed',
                 'notices_end', 'notices_off']
CALENDAR_CHECKS = ['unasked', 'granted', 'empty', 'local', 'event', 'weekly', 'days', 'search', 'observer', 'entity', 'reminder_set']
CALENDAR_AGAIN = ['kept_permission', 'reminded', 'kept']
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


def start(engine, runtime, apk, framework, root, gpu=None, extra={}, app=APP_ID, window='auto', options=('--block-ads', '--keep-ads-of', 'amazon-adsystem.com')):
    env = {**{k: v for k, v in os.environ.items() if k not in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST')}, **extra}
    if gpu:
        env['ANDRODOS_GPU'] = gpu
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(apk), str(framework), sha(framework), str(root), app, '--window', window,
                             '--internet', *options],  # as the manager starts an app that asks for INTERNET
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


AWAY_RUNS = [('auto', 'en-US', None), ('fullscreen', 'he-IL;en-US', None), ('fullscreen', 'en-US', 'warp')]
BACK_RUNS = [('he-IL;en-US', None, 'rtl'), ('en-US', None, 'ltr'), ('he-IL;en-US', 'ltr', 'ltr')]


def back_run(engine, runtime, apk, framework, root, files, dialogs, ui, out, result, need, languages, chosen, direction):
    """Back and Forward in one language: the touchpad's swipe and the title bar's button."""
    from ctypes import wintypes
    name = languages.split(';')[0] + ('-' + chosen if chosen else '')
    record = result.setdefault('back', {})[name] = {'direction': direction}
    for flag in ('notices', 'clips'):
        (files / flag).unlink(missing_ok=True)
    (files / 'backs').write_text('')
    proc, output, readers = start(engine, runtime, apk, framework, root,
                                  extra={'ANDRODOS_UI_LANGUAGES': languages, **({'ANDRODOS_NAVIGATION_DIRECTION': chosen, 'ANDRODOS_UI_LANGUAGE': 'fr'} if chosen else {})})
    said = lambda key: pick.read_report(files / 'apps.txt').get(key)
    alive = lambda: proc.poll() is None
    user, dwm = ctypes.WinDLL('user32', use_last_error=True), ctypes.WinDLL('dwmapi')
    user.GetWindow.restype, user.GetWindow.argtypes = wintypes.HWND, [wintypes.HWND, wintypes.UINT]
    user.GetWindowLongPtrW.restype, user.GetWindowLongPtrW.argtypes = ctypes.c_ssize_t, [wintypes.HWND, ctypes.c_int]
    user.GetForegroundWindow.restype = wintypes.HWND
    user.SetForegroundWindow.argtypes = user.IsWindowVisible.argtypes = [wintypes.HWND]
    user.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
    user.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    user.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
    user.SetWindowPos.argtypes = [wintypes.HWND, wintypes.HWND] + [ctypes.c_int] * 4 + [wintypes.UINT]
    dwm.DwmGetWindowAttribute.argtypes = [wintypes.HWND, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD]
    user.SetThreadDpiAwarenessContext.restype, user.SetThreadDpiAwarenessContext.argtypes = ctypes.c_void_p, [ctypes.c_void_p]
    aware = user.SetThreadDpiAwarenessContext(ctypes.c_void_p(-4))  # physical pixels, as the engine's windows

    def rect(h):
        r = wintypes.RECT()
        require(user.GetWindowRect(h, ctypes.byref(r)), 'GetWindowRect')
        return [r.left, r.top, r.right, r.bottom]

    def button(window):
        """The visible Back button of the window."""
        found = []
        def each(h, _):
            if dialogs.class_name(h) == 'AndroDosBackButton' and user.GetWindow(h, 4) == window and user.IsWindowVisible(h):  # GW_OWNER
                found.append(h)
            return True
        dialogs.user.EnumWindows(dialogs.proc_type(each), 0)
        return found[0] if len(found) == 1 else None

    def in_title_bar(window, what):
        """The button is in the window's title bar, just before Windows' own buttons."""
        h = None
        for _ in range(20):
            h = button(window)
            if h:
                break
            time.sleep(0.25)
        need(h, '%s %s: no Back button' % (name, what))
        if not h:
            return None
        time.sleep(0.5)
        outer, at, client, own = rect(window), rect(h), wintypes.POINT(0, 0), wintypes.RECT()
        user.ClientToScreen(window, ctypes.byref(client))
        known = dwm.DwmGetWindowAttribute(window, 5, ctypes.byref(own), ctypes.sizeof(own)) == 0  # DWMWA_CAPTION_BUTTON_BOUNDS
        record.setdefault('places', []).append({'what': what, 'window': outer, 'button': at, 'client_top': client.y, 'windows_buttons': [own.left, own.top, own.right, own.bottom] if known else None})
        need(outer[0] < at[0] < at[2] < outer[2] and outer[1] <= at[1] < at[3] <= client.y, '%s %s: the button %r is not in the title bar of %r (client %d)' % (name, what, at, outer, client.y))
        if known:
            need(abs(outer[0] + own.left - at[2]) <= 2 and at[3] - at[1] == own.bottom - own.top, '%s %s: the button %r is not beside Windows\' own %r' % (name, what, at, record['places'][-1]))
        return h

    counted = lambda: (int(said('backs') or 0), int(said('forwards') or 0))
    points = {}

    def swipe(what, where, steps, want):
        """Wheel messages at a place of the window, 12 ms apart as a touchpad's, and the keys the app got of them."""
        before = counted()
        p = wintypes.POINT(*points[where])
        user.ClientToScreen(window, ctypes.byref(p))
        for across, along in steps:
            for message, delta in ((0x020E, across), (0x020A, along)):  # WM_MOUSEHWHEEL, WM_MOUSEWHEEL
                if delta:
                    require(ui.user.PostMessageW(window, message, (delta & 0xffff) << 16, (p.y & 0xffff) << 16 | (p.x & 0xffff)), 'Post wheel')
            time.sleep(0.012)
        want = {'back': (1, 0), 'forward': (0, 1), None: (0, 0)}[want]
        wait(lambda: counted() != before or not alive(), 5 if any(want) else 1.2)
        time.sleep(0.4)  # a second one would have come
        got = tuple(now - then for now, then in zip(counted(), before))
        record.setdefault('swipes', {})[what] = got
        need(got == want, '%s: %s: (back, forward) %r, not %r' % (name, what, got, want))

    try:
        window = ui.window(420)
        require(window and wait(lambda: said('back_points') or not alive(), 60) and said('back_points'), 'no app window for Back')
        x1, y1, x2, y2 = map(int, said('back_points').split())
        points.update(text=(x1, y1), list=(x2, y2))
        user.SetForegroundWindow(window)
        time.sleep(1)
        # Fingers to the right turn the wheel to the left: negative.
        right, left = ('forward', 'back') if direction == 'rtl' else ('back', 'forward')
        swipe('fingers right', 'text', [(-30, 0)] * 12, right)
        swipe('fingers left', 'text', [(30, 0)] * 12, left)
        swipe('one long swipe is one step', 'text', [(-30, 4)] * 40, right)
        swipe('a short one', 'text', [(-30, 0)] * 5, None)
        swipe('mostly down', 'text', [(-30, -40)] * 12, None)
        swipe('a wheel tilted once', 'text', [(-120, 0)], None)
        swipe('a wheel tilted three times', 'text', [(120, 0)] * 3, None)
        swipe('a touchpad of whole notches', 'text', [(-120, 0)] * 6, right)
        swipe('the list at its start, away from it', 'list', [(-30, 0)] * 12, right)
        need(not int(said('scrolled') or 0), '%s: the list moved: %r' % (name, said('scrolled')))
        swipe('the list scrolls itself', 'list', [(30, 0)] * 12, None)
        need(int(said('scrolled') or 0) > 0, '%s: the list did not scroll: %r' % (name, said('scrolled')))
        swipe('and back to its start', 'list', [(-30, 0)] * 12, None)

        h = in_title_bar(window, 'opened')
        if h:
            text = 'חזור' if direction == 'rtl' else 'Retour' if chosen else 'Back'  # as the manager starts it in French
            need(dialogs.title(h) == text, '%s: the button is named %r' % (name, dialogs.title(h)))
            style = user.GetWindowLongPtrW(h, -20)
            need(style & 0x08000000 and style & 0x80 and not style & 0x40000, '%s: the button\'s style 0x%x: it could be in Alt+Tab or take the focus' % (name, style))
            (out / ('back-%s.bmp' % name)).write_bytes(screen(ui, rect(window)))
            front, before = user.GetForegroundWindow(), counted()
            middle = (rect(h)[3] - rect(h)[1]) // 2 << 16 | (rect(h)[2] - rect(h)[0]) // 2
            ui.user.PostMessageW(h, 0x201, 1, middle)
            time.sleep(0.2)
            ui.user.PostMessageW(h, 0x202, 0, middle)
            need(wait(lambda: counted() == (before[0] + 1, before[1]) or not alive(), 5), '%s: a click on the button: %r after %r' % (name, counted(), before))
            ui.user.PostMessageW(h, BM_CLICK, 0, 0)  # as a screen reader presses it
            need(wait(lambda: counted() == (before[0] + 2, before[1]) or not alive(), 5), '%s: the button pressed by a screen reader: %r after %r' % (name, counted(), before))
            ui.user.PostMessageW(h, 0x201, 1, middle)
            time.sleep(0.2)
            ui.user.PostMessageW(h, 0x202, 0, 400 << 16 | 1)  # let go elsewhere
            time.sleep(1)
            need(counted() == (before[0] + 2, before[1]), '%s: a press let go outside the button went back' % name)
            after = user.GetForegroundWindow()
            record['front'] = [front == window, after == window]
            need(after != h and (after == window or front != window), '%s: the button took the window\'s place in front' % name)
            place = rect(window)
            user.SetWindowPos(window, None, place[0] + 40, place[1] + 30, place[2] - place[0] + 120, place[3] - place[1], 0x14)  # SWP_NOZORDER|SWP_NOACTIVATE
            in_title_bar(window, 'moved and wider')
            user.ShowWindow(window, SW_MINIMIZE)
            time.sleep(1.5)
            need(not button(window), '%s: the button stayed when the window was minimized' % name)
            user.ShowWindow(window, 9)  # SW_RESTORE
            in_title_bar(window, 'restored')
            user.ShowWindow(window, 3)  # SW_MAXIMIZE
            time.sleep(1)
            need(button(window), '%s: no button in the maximized window' % name)
            user.ShowWindow(window, 9)
            time.sleep(1)
        record['report'] = pick.read_report(files / 'apps.txt')
        if alive():
            ui.close(window)
        proc.wait(timeout=180)
        for reader in readers:
            reader.join(30)
        need(proc.returncode == 0, 'the %s run for Back ended with %r' % (name, proc.returncode))
        stderr = output.get('stderr', '')
        for line in ('ANDRODOS_BACK_DIRECTION=%s source=%s' % (direction, 'controller' if chosen else 'language'),
                     'ANDRODOS_BACK_BUTTON=made arrow=%s' % ('right' if direction == 'rtl' else 'left')):
            need(line in stderr, '%s: no %r in the log' % (name, line))
    finally:
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        (out / ('back-%s.stderr.log' % name)).write_text(output.get('stderr', ''), encoding='utf-8')
        if aware:
            user.SetThreadDpiAwarenessContext(ctypes.c_void_p(aware))


def away_run(engine, runtime, apk, framework, root, files, dialogs, ui, out, result, need, mode, languages, gpu=None):
    """The window is minimised and shown again, in every way that needs no taskbar, and the app with it."""
    from ctypes import wintypes
    full, rtl = mode == 'fullscreen', languages.startswith('he')
    name = 'away-%s%s' % (mode, '-' + gpu if gpu else '')
    record = result.setdefault('away', {})[name] = {}
    for flag in ('notices', 'clips', 'backs', 'sound'):
        (files / flag).unlink(missing_ok=True)
    (files / 'apps.txt').unlink(missing_ok=True)
    (files / 'away').write_text('')
    proc, output, readers = start(engine, runtime, apk, framework, root, gpu, {'ANDRODOS_UI_LANGUAGES': languages}, window=mode)
    said = lambda key: pick.read_report(files / 'apps.txt').get(key)
    alive = lambda: proc.poll() is None
    user = ctypes.WinDLL('user32', use_last_error=True)
    user.GetWindow.restype, user.GetWindow.argtypes = wintypes.HWND, [wintypes.HWND, wintypes.UINT]
    user.GetWindowLongPtrW.restype, user.GetWindowLongPtrW.argtypes = ctypes.c_ssize_t, [wintypes.HWND, ctypes.c_int]
    user.GetForegroundWindow.restype = user.FindWindowExW.restype = wintypes.HWND
    user.IsIconic.argtypes = user.IsWindowVisible.argtypes = [wintypes.HWND]
    user.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
    user.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    user.FindWindowExW.argtypes = [wintypes.HWND, wintypes.HWND, wintypes.LPCWSTR, wintypes.LPCWSTR]
    user.GetSystemMenu.restype, user.GetSystemMenu.argtypes = wintypes.HMENU, [wintypes.HWND, wintypes.BOOL]
    user.GetMenuState.restype, user.GetMenuState.argtypes = wintypes.UINT, [wintypes.HMENU, wintypes.UINT, wintypes.UINT]
    user.SetThreadDpiAwarenessContext.restype, user.SetThreadDpiAwarenessContext.argtypes = ctypes.c_void_p, [ctypes.c_void_p]
    aware = user.SetThreadDpiAwarenessContext(ctypes.c_void_p(-4))  # physical pixels, as the engine's windows
    other = Clipboard()  # another program, with a window

    def rect(h):
        r = wintypes.RECT()
        require(user.GetWindowRect(h, ctypes.byref(r)), 'GetWindowRect')
        return [r.left, r.top, r.right, r.bottom]

    def bar():
        """The full-screen window's bar while it is shown."""
        h = None
        while True:
            h = user.FindWindowExW(None, h, 'AndroDosFullScreenBar', None)
            if not h or user.GetWindow(h, 4) == window and user.IsWindowVisible(h):  # GW_OWNER
                return h

    def buttons(h):
        """The bar's buttons in the order the keyboard goes through them."""
        found = [None]
        while True:
            found.append(user.FindWindowExW(h, found[-1], 'AndroDosFullScreenBarButton', None))
            if not found[-1]:
                return found[1:-1]

    def keys(*codes):
        for code in codes:
            user.keybd_event(code, 0, 1 if code in (0x24, 0x25, 0x27) else 0, 0)  # KEYEVENTF_EXTENDEDKEY
            time.sleep(0.05)
        for code in reversed(codes):
            user.keybd_event(code, 0, 2 | (1 if code in (0x24, 0x25, 0x27) else 0), 0)
            time.sleep(0.05)

    def told(what, act, want, iconic):
        """After act the app was told exactly want, and its one window is (or is not) in the taskbar."""
        before = said('life')
        act()
        now = lambda: said('life')[len(before):].strip(',').split(',') if said('life') != before else []
        wait(lambda: len(now()) >= len(want) and bool(user.IsIconic(window)) == iconic or not alive(), 15, 0.1)
        time.sleep(0.6)  # what should not come would have come
        record.setdefault('told', []).append([what, now()])
        need(now() == want, '%s: %s: told %r, not %r' % (name, what, now(), want))
        need(bool(user.IsIconic(window)) == iconic, '%s: %s: in the taskbar %r' % (name, what, not iconic))
        need(app_windows(dialogs) == [window], '%s: %s: another window, or none' % (name, what))

    def back_again(what, want, act=None):
        """Shown again as a click on its taskbar button does: the same window, and the app draws in it."""
        drawn = int(said('drawn'))
        told(what, act or (lambda: user.ShowWindow(window, 9)), want, False)  # SW_RESTORE
        need(wait(lambda: int(said('drawn')) == drawn + 1 or not alive(), 15), '%s: %s: the app did not draw' % (name, what))
        need(rect(window) == place and user.GetWindowLongPtrW(window, -16) & 0xffff0000 == style & 0xffff0000,
             '%s: %s: the window is %r 0x%x, not %r 0x%x' % (name, what, rect(window), user.GetWindowLongPtrW(window, -16), place, style))

    left, returned = ['first leave', 'first pause', 'first stop'], ['first start', 'first resume']
    minimize = lambda: ui.user.PostMessageW(window, 0x0112, 0xF020, 0)  # WM_SYSCOMMAND SC_MINIMIZE, as the taskbar sends it
    try:
        window = ui.window(420)
        require(window and wait(lambda: said('drawn') or not alive(), 60) and said('drawn'), 'no app window to minimise')
        time.sleep(1.5)
        place, style = rect(window), user.GetWindowLongPtrW(window, -16)
        record['window'], record['style'] = place, '0x%x' % (style & 0xffffffff)
        need(style & 0x20000 and style & 0x80000, '%s: no WS_MINIMIZEBOX or WS_SYSMENU: 0x%x' % (name, style))
        need(said('life') == 'first start,first resume', '%s: at the start: %r' % (name, said('life')))

        told('minimised', minimize, left, True)
        need(wait(lambda: int(said('importance') or 0) >= 400 or not alive(), 5), '%s: in the taskbar the app is still in the foreground: %r' % (name, said('importance')))
        need(wait(lambda: said('trims') == '20' or not alive(), 5), '%s: TRIM_MEMORY_UI_HIDDEN: %r' % (name, said('trims')))
        back_again('shown again', returned)
        (out / (name + '.bmp')).write_bytes(ui.capture(window, True))
        told('minimised by another program', lambda: user.ShowWindow(window, SW_MINIMIZE), left, True)
        need(wait(lambda: said('trims') == '20,20' or not alive(), 5), '%s: the memory calls: %r' % (name, said('trims')))
        back_again('shown after that', returned)
        # The app does it itself: no onUserLeaveHint, as on Android.
        told('moveTaskToBack', lambda: ui.key(window, ord('M')), left[1:], True)
        need(said('moved') == 'true', '%s: moveTaskToBack: %r' % (name, said('moved')))
        back_again('shown after moveTaskToBack', returned)
        # A see-through screen over the first: both are visible, both stop and start.
        told('a second screen', lambda: ui.key(window, ord('O')), ['first leave', 'first pause', 'over create', 'over start', 'over resume'], False)
        told('minimised with two screens', minimize, ['over leave', 'over pause', 'over stop', 'first stop'], True)
        told('two screens shown again', lambda: user.ShowWindow(window, 9), ['over start', 'over resume', 'first start'], False)
        told('back from the second', lambda: ui.key(window, VK_ESCAPE), ['over pause', 'over stop', 'over destroy', 'first resume'], False)
        # What it starts just after it went there itself brings it back.
        told('a screen opened from the taskbar', lambda: ui.key(window, ord('N')),
             ['first pause', 'first stop', 'over create', 'over start', 'over resume', 'first start'], False)
        told('back from that', lambda: ui.key(window, VK_ESCAPE), ['over pause', 'over stop', 'over destroy', 'first resume'], False)
        # Once the user sent it there, it waits for the user.
        told('minimised before it opens a screen', lambda: (ui.key(window, ord('L')), time.sleep(0.3), minimize()), left, True)
        told('the screen it opens there', lambda: time.sleep(3), [], True)
        told('that screen with the app', lambda: user.ShowWindow(window, 9), ['over create', 'over start', 'over resume', 'first start'], False)
        told('back from that one', lambda: ui.key(window, VK_ESCAPE), ['over pause', 'over stop', 'over destroy', 'first resume'], False)

        if full:
            monitor = [0, 0, user.GetSystemMetrics(0), user.GetSystemMetrics(1)]
            need(place == monitor and style & 0x80000000 and style & 0x00C00000 != 0x00C00000, '%s: not a window over the screen without a frame: %r 0x%x' % (name, place, style))
            menu = user.GetSystemMenu(window, False)
            need(menu and user.GetMenuState(menu, 0xF020, 0) != 0xffffffff and user.GetMenuState(menu, 0xF060, 0) != 0xffffffff
                 and user.GetMenuState(menu, 0xF010, 0) == 0xffffffff, '%s: the system menu' % name)
            need(not bar(), '%s: the bar is there without being asked for' % name)
            front = record['front'] = other.front(window)
            need(front, '%s: the window cannot be brought to the front' % name)
            words = ['חזור', 'מזעור', 'סגירה'] if rtl else ['Back', 'Minimize', 'Close']
            # The keyboard: Ctrl+Alt+Home, Enter on Back; again, on to Minimise.
            before = int(said('backs') or 0)
            keys(0x11, 0x12, 0x24)
            need(wait(bar, 5, 0.1), '%s: Ctrl+Alt+Home shows no bar' % name)
            h = bar()
            if h:
                time.sleep(0.3)
                (out / (name + '-bar.bmp')).write_bytes(screen(ui, rect(h)))
                row = buttons(h)
                need([dialogs.title(b) for b in row] == words and 'Ctrl+Alt+Home' in dialogs.title(h), '%s: the bar says %r' % (name, [dialogs.title(b) for b in [h, *row]]))
                xs = [rect(b)[0] for b in row]
                need(xs == sorted(xs, reverse=rtl) and rect(h)[1] == place[1], '%s: the buttons are at %r' % (name, xs))
                keys(0x0D)
                need(wait(lambda: int(said('backs') or 0) == before + 1, 5) and not bar(), '%s: Enter on Back: %r after %d' % (name, said('backs'), before))
                keys(0x11, 0x12, 0x24)
                need(wait(bar, 5, 0.1), '%s: Ctrl+Alt+Home shows the bar once only' % name)
                keys(0x1B)
                need(wait(lambda: not bar(), 5, 0.1) and user.GetForegroundWindow() == window and int(said('backs')) == before + 1, '%s: Escape closes the bar and no more' % name)
                keys(0x11, 0x12, 0x24)
                need(wait(bar, 5, 0.1), '%s: no third bar' % name)
                told('minimised from the bar with the keyboard', lambda: (keys(0x09), keys(0x20)), left, True)  # Tab, Space
                need(not bar(), '%s: the bar stayed when the window went' % name)
                back_again('shown after the bar', returned)
            # The pointer: where this machine has one that Windows shows.
            other.front(window)
            class Cursor(ctypes.Structure):
                _fields_ = [('size', wintypes.DWORD), ('flags', wintypes.DWORD), ('cursor', wintypes.HANDLE), ('at', wintypes.POINT)]
            cursor = Cursor(ctypes.sizeof(Cursor))
            middle = (place[0] + place[2]) // 2
            def move(x, y):
                user.SetCursorPos(x - 1, y)
                user.mouse_event(1, 1, 0, 0, 0)  # a movement of the mouse itself
                user.SetCursorPos(x, y)
            move(middle, (place[1] + place[3]) // 2)
            time.sleep(1.5)
            need(not bar(), '%s: the bar is there with the pointer in the middle' % name)
            user.GetCursorInfo(ctypes.byref(cursor))
            record['pointer'] = cursor.flags
            move(middle, place[1])
            if cursor.flags == 1:  # CURSOR_SHOWING
                need(wait(bar, 5, 0.1), '%s: the pointer rests at the top edge and no bar comes' % name)
                move(middle, place[1] + 300)
                need(wait(lambda: not bar(), 1, 0.05), '%s: the bar stays when the pointer has left' % name)
                user.mouse_event(2, 0, 0, 0, 0)  # the left button is held, as in a game
                move(middle, place[1])
                time.sleep(1.5)
                need(not bar(), '%s: the bar came while a button was held' % name)
                user.mouse_event(4, 0, 0, 0, 0)
                move(middle, place[1] + 300)
                time.sleep(0.5)
                move(middle, place[1])
                need(wait(bar, 5, 0.1), '%s: the bar does not come again' % name)
                h = bar()
                if h:
                    at = rect(buttons(h)[1])
                    def click():
                        move(at[0] + 12, (at[1] + at[3]) // 2 + 6)
                        time.sleep(0.3)
                        user.mouse_event(2, 0, 0, 0, 0)
                        time.sleep(0.1)
                        user.mouse_event(4, 0, 0, 0, 0)
                    told('minimised from the bar with the mouse', click, left, True)
                    back_again('shown after the mouse', returned)
            else:
                time.sleep(1.5)
                need(not bar(), '%s: the bar came without a pointer' % name)
            # Close, as a screen reader presses it.
            other.front(window)
            keys(0x11, 0x12, 0x24)
            h = wait(bar, 5, 0.1) and bar()
            need(h, '%s: no bar to close with' % name)
            if h:
                ui.user.PostMessageW(buttons(h)[2], BM_CLICK, 0, 0)
        elif alive():
            told('minimised to be closed there', minimize, left, True)
            ui.close(window)
        if alive() and full and not h:
            ui.close(window)
        record['report'] = pick.read_report(files / 'apps.txt')
        proc.wait(timeout=180)
        for reader in readers:
            reader.join(30)
        need(proc.returncode == 0, 'the %s run ended with %r' % (name, proc.returncode))
        faults = [l[:200] for l in output.get('stderr', '').splitlines() if pick.FAULTS.search(l)][:5]
        need(not faults, '%s: faults in the log: %r' % (name, faults))
    finally:
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        other.user.DestroyWindow(other.window)
        (out / (name + '.stderr.log')).write_text(output.get('stderr', ''), encoding='utf-8')
        (files / 'away').unlink(missing_ok=True)
        if aware:
            user.SetThreadDpiAwarenessContext(ctypes.c_void_p(aware))


def pad_run(engine, runtime, apk, framework, root, files, ui, out, result, need, gpu=None):
    """The PC's keys on a number pad of the app's own (WINDOW-HOST.md, "Keys on a number pad")."""
    name = 'pad' + ('-' + gpu if gpu else '')
    record = result.setdefault('pad', {})[name] = {}
    for flag in ('notices', 'clips', 'backs', 'away', 'sound'):
        (files / flag).unlink(missing_ok=True)
    (files / 'apps.txt').unlink(missing_ok=True)
    (files / 'pad').write_text('')
    proc, output, readers = start(engine, runtime, apk, framework, root, gpu)
    said = lambda key: pick.read_report(files / 'apps.txt').get(key)
    alive = lambda: proc.poll() is None

    def key(what, code, field, want):
        """The key does exactly what it should, once."""
        ui.key(window, code)
        wait(lambda: said(field) == want or not alive(), 10, 0.1)
        time.sleep(0.5)  # a second press would have come
        record.setdefault('keys', []).append([what, field, said(field)])
        need(said(field) == want, '%s: %s: %s is %r, not %r' % (name, what, field, said(field), want))

    try:
        window = ui.window(420)
        require(window and wait(lambda: said('pad') is not None or not alive(), 60) and said('pad') is not None, 'no app window with a number pad')
        time.sleep(1.5)
        key('1', ord('1'), 'pad', '1')
        key('5', ord('5'), 'pad', '15')  # the display shows a digit as well
        key('5 again', ord('5'), 'pad', '155')
        key('+ of the numeric keypad', 0x6B, 'pad', '155+')
        key('7 of the numeric keypad', 0x67, 'pad', '155+7')
        key('* of the numeric keypad', 0x6A, 'pad', '155+7\u00d7')
        key('the point', 0xBE, 'pad', '155+7\u00d7.')
        key('Enter', 0x0D, 'pad', '155+7\u00d7.=')
        key('=', 0xBB, 'pad', '155+7\u00d7.==')
        # Typed faster than the app takes them: the same order.
        for code in (ord('2'), 0x6B, ord('3')):
            ui.key(window, code)
        key('2+3 and Enter at once', 0x0D, 'pad', '155+7\u00d7.==2+3=')
        pressed = said('pad')
        key('9, which the app takes', ord('9'), 'own', '1')
        key('Q, which no button has', ord('Q'), 'pad', pressed)
        need(said('pad') == pressed, '%s: the app took the 9 and its button was pressed too: %r' % (name, said('pad')))
        (out / (name + '.bmp')).write_bytes(ui.capture(window, bool(gpu)))
        # A dialog as wide as its parent whose content fades in, changes and grows (Metrolist's account window stayed empty).
        ui.key(window, ord('D'))
        wait(lambda: said('grown') or not alive(), 20, 0.1)
        time.sleep(0.5)
        picture = ui.capture(window, True)
        (out / (name + '-dialog.bmp')).write_bytes(picture)
        width, height = ui.size(window)
        stride, own = (width * 3 + 3) & ~3, bytes((255, 0, 255))
        rows = [picture[54 + y * stride:54 + y * stride + width * 3] for y in range(height)]
        filled = sum(row[i:i + 3] == own for row in rows for i in range(0, width * 3, 3))
        inside = re.fullmatch(r'(\d+)x400 of (\d+)', said('grown') or '')
        record['dialog'] = {'wide': said('wide'), 'grown': said('grown'), 'filled': filled}
        # A dialog's own frame has a margin; the content fills the rest of the width.
        need(inside and int(inside[1]) >= int(inside[2]) * 0.8 and said('wide') == said('grown').replace('x400', 'x200')
             and abs(filled - int(inside[1]) * 400) <= int(inside[1]) * 400 // 50, '%s: the wide dialog: %r' % (name, record['dialog']))
        ui.click(window, width // 2, 340)
        need(wait(lambda: said('touched') or not alive(), 10, 0.1) and said('touched') == 'true', '%s: a click where the dialog grew: %r' % (name, said('touched')))
        time.sleep(1)
        # With a text field, what is typed is text and no button.
        key('E opens a text field', ord('E'), 'field', 'true')
        key('4 in the field', ord('4'), 'text', '4')
        need(said('pad') == pressed, '%s: a digit for the text field pressed a button: %r' % (name, said('pad')))
        # Typed quickly, over a field that passes the typing on to the next one: each digit where it belongs.
        ui.type(window, '970501234567')
        wait(lambda: len(said('next') or '') >= 10 or not alive(), 15, 0.1)
        time.sleep(0.5)
        need((said('text'), said('next')) == ('497', '0501234567'), '%s: digits typed over two fields: %r %r' % (name, said('text'), said('next')))
        # The same in a window that takes no input method, as Telegram's with its own number pad: the
        # connection stays with the first field there, and what is typed belongs to the focused one.
        ui.type(window, '*')
        need(wait(lambda: said('alone') or not alive(), 15, 0.1) and said('alone') == 'true' and (said('text'), said('next')) == ('', ''),
             '%s: the fields without an input method: %r %r %r' % (name, said('alone'), said('text'), said('next')))
        ui.type(window, '970501234567\u05d0')
        wait(lambda: len(said('next') or '') >= 10 or not alive(), 15, 0.1)
        time.sleep(0.5)
        need((said('text'), said('next')) == ('970', '501234567\u05d0'), '%s: digits typed over two fields without an input method: %r %r' % (name, said('text'), said('next')))
        ui.key(window, 0x08)
        ui.key(window, ord('8'))
        wait(lambda: said('next') == '5012345678' or not alive(), 10, 0.1)
        need((said('text'), said('next')) == ('970', '5012345678'), '%s: Backspace and a key without an input method: %r %r' % (name, said('text'), said('next')))
        record['report'] = pick.read_report(files / 'apps.txt')
        if alive():
            ui.close(window)
        proc.wait(timeout=180)
        for reader in readers:
            reader.join(30)
        need(proc.returncode == 0, 'the %s run ended with %r' % (name, proc.returncode))
        # What is typed can be a PIN: the log says that a button was touched, and not which.
        lines = record['log'] = [l for l in output.get('stderr', '').splitlines() if 'ANDRODOS_KEYPAD' in l or 'keypad ' in l]
        need(len(lines) == len(pressed) and all(l.strip() == 'ANDRODOS_KEYPAD=touched' for l in lines), '%s: the log: %r' % (name, lines))
    finally:
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        (out / (name + '.stderr.log')).write_text(output.get('stderr', ''), encoding='utf-8')
        (files / 'pad').unlink(missing_ok=True)


MEDIA = r'''
param([string]$Title, [string]$Do)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$null = [Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager, Windows.Media.Control, ContentType = WindowsRuntime]
$null = [Windows.Media.Control.GlobalSystemMediaTransportControlsSessionMediaProperties, Windows.Media.Control, ContentType = WindowsRuntime]
$as = [System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' } | Select-Object -First 1
function Wait-For($operation, $type) { $task = $as.MakeGenericMethod($type).Invoke($null, @($operation)); if (-not $task.Wait(20000)) { throw 'no answer from Windows' }; $task.Result }
$manager = Wait-For ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager]::RequestAsync()) ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager])
$found = @()
foreach ($session in $manager.GetSessions()) {
  $shown = Wait-For ($session.TryGetMediaPropertiesAsync()) ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionMediaProperties])
  $info = $session.GetPlaybackInfo()
  $row = @{ title = $shown.Title; artist = $shown.Artist; status = "$($info.PlaybackStatus)"; app = $session.SourceAppUserModelId; next = $info.Controls.IsNextEnabled; previous = $info.Controls.IsPreviousEnabled }
  if ($Do -eq 'pause' -and $shown.Title -eq $Title) { $row.done = Wait-For ($session.TryPauseAsync()) ([bool]) }
  if ($Do -eq 'play' -and $shown.Title -eq $Title) { $row.done = Wait-For ($session.TryPlayAsync()) ([bool]) }
  if ($Do -eq 'next' -and $shown.Title -eq $Title) { $row.done = Wait-For ($session.TrySkipNextAsync()) ([bool]) }
  if ($Do -eq 'stop' -and $shown.Title -eq $Title) { $row.done = Wait-For ($session.TryStopAsync()) ([bool]) }
  $found += $row
}
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
ConvertTo-Json -Compress @($found)
'''
MEDIA_TITLE, MEDIA_ARTIST = 'שיר לבדיקה & <מבחן>', 'זמרת לבדיקה'


def media_run(engine, runtime, apk, framework, root, files, ui, out, result, need):
    """The buttons of headphones and keyboards (MEDIA-HOST.md), through Windows' own media controls: what they show of the
    app that plays, and what each button makes of it."""
    record = result['media'] = {}
    for flag in ('notices', 'clips', 'backs', 'away', 'pad', 'sound'):
        (files / flag).unlink(missing_ok=True)
    (files / 'apps.txt').unlink(missing_ok=True)
    (files / 'media').write_text('')
    script = out / 'media.ps1'
    script.write_text(MEDIA, encoding='utf-8-sig')
    proc, output, readers = start(engine, runtime, apk, framework, root)
    said = lambda key: pick.read_report(files / 'apps.txt').get(key)
    alive = lambda: proc.poll() is None

    def windows(do='look'):
        """The app as Windows shows it, or None."""
        r = subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(script), '-Title', MEDIA_TITLE, '-Do', do],
                           capture_output=True, encoding='utf-8', errors='replace', timeout=120)
        if r.returncode:
            raise RuntimeError('Windows\' media controls: ' + r.stderr[-600:])
        rows = json.loads(r.stdout.strip() or '[]')
        record.setdefault('looks', []).append([do, rows])
        return next((row for row in rows if row['title'] == MEDIA_TITLE), None)

    def key(code):
        ctypes.windll.user32.keybd_event(code, 0, 0, 0)
        ctypes.windll.user32.keybd_event(code, 0, 2, 0)

    # Windows Server 2022 gives the media keys to no player, Windows' own included (tools/research/media-keys, run 51694388890): there
    # the same buttons are pressed through Windows' own controls, and the keys are not checked. From Windows 11 on they must work.
    keys = record['keys'] = sys.getwindowsversion().build >= 22000

    def press(code, button):
        if keys:
            key(code)
        else:
            row = windows(button)
            need(row and row.get('done'), 'media: Windows did not take the button %s: %r' % (button, row))

    def asked(want, what):
        wait(lambda: said('media') == want or not alive(), 15, 0.1)
        time.sleep(0.5)  # the same button twice would have come
        need(said('media') == want, 'media: %s: the app was asked for %r, not %r' % (what, said('media'), want))

    try:
        window = ui.window(420)
        require(window and wait(lambda: said('media') is not None or not alive(), 60) and said('media') is not None, 'no app window with a player')
        shown = windows() if wait(windows, 20, 1) else None
        need(shown and shown['artist'] == MEDIA_ARTIST and shown['status'] == 'Playing' and shown['next'] and not shown['previous'], 'media: Windows shows %r' % shown)
        windows('pause')
        asked('pause', 'pause')
        paused = wait(lambda: (lambda row: row if row and row['status'] == 'Paused' else None)(windows()), 10, 0.5)
        need(paused, 'media: Windows does not say that it is paused')
        press(0xB3, 'play')  # VK_MEDIA_PLAY_PAUSE, which headphones send as well
        asked('pause,play', 'the play key')
        wait(lambda: (windows() or {}).get('status') == 'Playing', 10, 0.5)
        press(0xB3, 'pause')
        asked('pause,play,pause', 'the play key again')
        press(0xB0, 'next')  # VK_MEDIA_NEXT_TRACK
        asked('pause,play,pause,next', 'the next key')
        windows('stop')
        asked('pause,play,pause,next,stop', 'stop')
        need(wait(lambda: windows() is None, 10, 0.5), 'media: Windows still shows a player that ended')
        if alive():
            ui.close(window)
        proc.wait(timeout=180)
        for reader in readers:
            reader.join(30)
        need(proc.returncode == 0, 'the media run ended with %r' % proc.returncode)
        need('ANDRODOS_MEDIA_CONTROLS ready' in output.get('stderr', '') and MEDIA_TITLE not in output.get('stderr', ''), 'media: the log')
    finally:
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        (out / 'media.stderr.log').write_text(output.get('stderr', ''), encoding='utf-8')
        (files / 'media').unlink(missing_ok=True)


# Near, and far away (a long way there and back needs a window that grows).
SPEEDS = ['https://speed.cloudflare.com/__down?bytes=20000000', 'https://ftp.jaist.ac.jp/pub/Linux/ubuntu/ls-lR.gz',
          'https://mirror.aarnet.edu.au/pub/ubuntu/archive/ls-lR.gz']
NAMES = ('pipes', 'network sockets', 'addresses', 'an A record', 'no HTTPS record', 'a name that is not there', 'a query taken back', 'addresses on the active network', 'packets of java.net', 'a group on the network')


def names_run(engine, runtime, apk, framework, root, files, ui, out, result, need):
    """Descriptors that the main thread's MessageQueue watches, and android.net.DnsResolver over them (Names.java)."""
    record = result['names'] = {}
    for flag in ('notices', 'clips', 'backs', 'away', 'pad', 'sound', 'media'):
        (files / flag).unlink(missing_ok=True)
    (files / 'apps.txt').unlink(missing_ok=True)
    (files / 'names').write_text('\n'.join(SPEEDS))
    proc, output, readers = start(engine, runtime, apk, framework, root)
    said = lambda key: pick.read_report(files / 'apps.txt').get(key)
    alive = lambda: proc.poll() is None
    try:
        window = ui.window(420)
        require(window, 'no app window that looks names up')
        wait(lambda: said('names') == 'done' or not alive(), 300)
        for step, what in enumerate(NAMES):
            record[what] = said('names%d' % step)
            need(record[what] and set(record[what].split(',')) == {'ok'}, 'names: %s: %r' % (what, record[what]))
        # Not a condition, as the network of the day decides: the same bytes by the app and by Windows' own curl, side by side.
        record['speed'] = []
        for i, address in enumerate(SPEEDS):
            by_curl = subprocess.run(['curl.exe', '-s', '-o', 'NUL', '-r', '0-19999999', '-m', '60', '-w', '%{size_download} %{time_total}', address],
                                     capture_output=True, text=True).stdout
            record['speed'].append({'address': address, 'app_bytes_ms': said('speed%d' % i), 'curl_bytes_s': by_curl})
        print('SPEED ' + json.dumps(record['speed']), flush=True)
        if alive():
            ui.close(window)
        proc.wait(timeout=180)
        for reader in readers:
            reader.join(30)
        need(proc.returncode == 0, 'the names run ended with %r' % proc.returncode)
    finally:
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        (out / 'names.stderr.log').write_text(output.get('stderr', ''), encoding='utf-8')
        (files / 'names').unlink(missing_ok=True)


def faults_run(engine, runtime, apk, framework, root, files, ui, out, result, need, closing):
    """An exception on the app's main thread (Faults.java): after the user closed the window it is in the log and the run
    ends as closed; while the app is open it is a crash."""
    name = 'closing' if closing else 'open'
    record = result.setdefault('faults', {})[name] = {}
    for flag in ('notices', 'clips', 'backs', 'away', 'pad', 'sound', 'media', 'names', 'apps.txt'):
        (files / flag).unlink(missing_ok=True)
    (files / 'faults').write_text('closing' if closing else '')
    proc, output, readers = start(engine, runtime, apk, framework, root)
    said = lambda key: pick.read_report(files / 'apps.txt').get(key)
    alive = lambda: proc.poll() is None
    try:
        window = ui.window(420)
        require(window, 'no app window that ends with an exception')
        need(wait(lambda: said('faults') == 'ready' or not alive(), 60), 'faults %s: the app did not start' % name)
        if closing:
            time.sleep(3)
            need(alive(), 'faults closing: the app ended before its window was closed')
            if alive():
                ui.close(window)
        proc.wait(timeout=120)
    finally:
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        stderr = output.get('stderr', '')
        (out / ('faults-%s.stderr.log' % name)).write_text(stderr, encoding='utf-8')
        (files / 'faults').unlink(missing_ok=True)
    try:
        proof = json.loads(output.get('stdout', '') or 'null') or {}
    except ValueError:
        proof = {}
    record.update(exit=proc.returncode, closed=proof.get('app_ran_and_closed'), marked='ANDRODOS_CLOSE_EXCEPTION=1' in stderr)
    need('FATAL EXCEPTION: main' in stderr and 'thrown while ' + name in stderr, 'faults %s: the exception is not in the log' % name)
    need((proc.returncode == 0) == closing and (proof.get('app_ran_and_closed') is True) == closing and record['marked'] == closing,
         'faults %s: %r' % (name, record))


def sound_run(engine, runtime, apk, framework, root, files, ui, out, result, need, test):
    """The app plays while its sound device goes away ('lost'), or with none at the start ('late')."""
    record = result.setdefault('sound', {})[test] = {}
    for flag in ('notices', 'clips', 'backs', 'away'):
        (files / flag).unlink(missing_ok=True)
    (files / 'apps.txt').unlink(missing_ok=True)
    (files / 'sound').write_text('')
    proc, output, readers = start(engine, runtime, apk, framework, root, extra={'ANDRODOS_AUDIO_TEST': test})
    said = lambda key: pick.read_report(files / 'apps.txt').get(key)
    try:
        window = ui.window(420)
        need(window and wait(lambda: said('sound_end') or proc.poll() is not None, 90) and said('sound_end'), 'sound %s: it did not end' % test)
        record['report'] = pick.read_report(files / 'apps.txt')
        if window and proc.poll() is None:
            ui.close(window)
        proc.wait(timeout=180)
        for reader in readers:
            reader.join(30)
        frames, ms, longest = (int(said(key) or -1) for key in ('sound_frames', 'sound_ms', 'sound_longest_ms'))
        need(said('sound_error') is None and frames > 6 * 48000, 'sound %s: %r' % (test, record['report']))
        need(abs(frames / 48 - ms) < 400, 'sound %s: %d frames in %d ms: not in real time' % (test, frames, ms))
        need(0 <= longest < 500, 'sound %s: the sound stood still for %d ms' % (test, longest))
        need(said('sound_back') == '0' and int(said('sound_stamps') or 0) > 100, 'sound %s: positions or timestamps went back, or none came: %r' % (test, record['report']))
        need(said('noisy') == ('1' if test == 'lost' else None), 'sound %s: ACTION_AUDIO_BECOMING_NOISY %r times' % (test, said('noisy')))
        stderr = output.get('stderr', '')
        lines = record['log'] = [l[l.index('ANDRODOS_AUDIO_'):][:200] for l in stderr.splitlines() if 'ANDRODOS_AUDIO_DEVICE' in l or 'ANDRODOS_AUDIO_OUTPUT' in l]
        text = '\n'.join(lines)
        for want in (['ANDRODOS_AUDIO_OUTPUT sink=test', 'ANDRODOS_AUDIO_DEVICE lost', 'failed_tries=2', 'noisy=told'] if test == 'lost'
                     else ['ANDRODOS_AUDIO_OUTPUT sink=capture', 'failed_tries=1']):
            need(want in text, 'sound %s: no %r in %r' % (test, want, lines))
        need(text.count('ANDRODOS_AUDIO_DEVICE opened') == 1, 'sound %s: %r' % (test, lines))
        need(proc.returncode == 0, 'the sound %s run ended with %r' % (test, proc.returncode))
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        (out / ('sound-%s.stderr.log' % test)).write_text(output.get('stderr', ''), encoding='utf-8')
        (files / 'sound').unlink(missing_ok=True)


def calendar_run(engine, runtime, apk, framework, root, files, ui, out, result, need, again):
    """A calendar app (CALENDAR-HOST.md): the first run writes everything, the second finds it and gets a reminder nothing asked for."""
    name = 'again' if again else 'first'
    record = result.setdefault('calendar', {})[name] = {}
    for flag in ('textures', 'devices', 'notices', 'clips', 'backs', 'away', 'sound', 'pad', 'apps.txt'):
        (files / flag).unlink(missing_ok=True)
    (files / 'calendar').write_text('again' if again else '')
    store = files.parent / '.androdos'
    need(again == (store / 'calendar/calendar.db').is_file() == (store / 'calendar-permissions.txt').is_file(), 'calendar %s: what is kept before it' % name)
    proc, output, readers = start(engine, runtime, apk, framework, root)
    said = lambda key: pick.read_report(files / 'apps.txt').get(key)
    try:
        window = ui.window(420)
        need(window and wait(lambda: said('cal_end') or proc.poll() is not None, 180) and said('cal_end'), 'calendar %s: it did not end' % name)
        report = record['report'] = pick.read_report(files / 'apps.txt')
        if window and proc.poll() is None:
            ui.close(window)
        proc.wait(timeout=180)
        for reader in readers:
            reader.join(30)
        for check in CALENDAR_AGAIN if again else CALENDAR_CHECKS:
            need(report.get('cal_' + check) == 'ok', 'calendar %s: %s: %r' % (name, check, report.get('cal_' + check)))
        if again:
            reminder = report.get('cal_reminder') or ''
            need(reminder.startswith('MARK later late_ms='), 'calendar: the reminder of the run before: %r' % reminder)
        else:
            need(wait(lambda: said('cal_changed') == 'content://com.android.calendar', 5), 'calendar: the app was not told of a change: %r' % said('cal_changed'))
        stderr = output.get('stderr', '')
        need('MARK' not in stderr and 'someone@example.com' not in stderr, 'calendar %s: what is in an event is in the engine\'s log' % name)
        need(proc.returncode == 0, 'the calendar %s run ended with %r' % (name, proc.returncode))
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        (out / ('calendar-%s.stderr.log' % name)).write_text(output.get('stderr', ''), encoding='utf-8')
        (files / 'calendar').unlink(missing_ok=True)


class Tray:
    """An app in the background as Windows and the manager know it: the engine's window for its icon, the icon itself,
    and the events that open and end the app (engine/src/background.cpp; AppBackground in AndroDos.Core)."""
    ICON_MESSAGE, SELECT, KEY_SELECT, CONTEXT_MENU, END_SESSION = 0x8001, 0x400, 0x401, 0x7B, 0x16

    def __init__(self, dialogs, home):
        from ctypes import wintypes
        self.w, self.dialogs, self.user = wintypes, dialogs, dialogs.user
        self.kernel, self.shell = ctypes.WinDLL('kernel32', use_last_error=True), ctypes.WinDLL('shell32')
        self.kernel.OpenEventW.restype, self.kernel.OpenEventW.argtypes = wintypes.HANDLE, [wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR]
        self.kernel.OpenProcess.restype, self.kernel.OpenProcess.argtypes = wintypes.HANDLE, [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        self.kernel.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
        self.kernel.SetEvent.argtypes = self.kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        self.user.GetMenuItemCount.argtypes = [wintypes.HMENU]
        self.user.GetMenuStringW.argtypes = [wintypes.HMENU, wintypes.UINT, wintypes.LPWSTR, ctypes.c_int, wintypes.UINT]

        class Icon(ctypes.Structure):  # NOTIFYICONIDENTIFIER
            _fields_ = [('size', wintypes.DWORD), ('window', wintypes.HWND), ('number', wintypes.UINT), ('guid', ctypes.c_ubyte * 16)]
        self.icon_type = Icon
        self.shell.Shell_NotifyIconGetRect.argtypes = [ctypes.POINTER(Icon), ctypes.POINTER(wintypes.RECT)]
        # FNV-1a over the UTF-16 units of the app's folder, A-Z made small.
        data, value = str(home).encode('utf-16-le'), 14695981039346656037
        for i in range(0, len(data), 2):
            unit = int.from_bytes(data[i:i + 2], 'little')
            value = ((value ^ (unit + 32 if 65 <= unit <= 90 else unit)) * 1099511628211) & 0xffffffffffffffff
        self.events = 'Local\\AndroDos.App.%d.' % value
        self.number = (value ^ (value >> 32)) & 0xffffffff or 1

    def windows(self, pid, name, visible=None):
        found = []
        def each(h, _):
            owner = self.w.DWORD()
            self.user.GetWindowThreadProcessId(h, ctypes.byref(owner))
            if (pid is None or owner.value == pid) and self.dialogs.class_name(h) == name and visible in (None, bool(self.user.IsWindowVisible(h))):
                found.append(h)
            return True
        self.user.EnumWindows(self.dialogs.proc_type(each), 0)
        return found

    def window(self, engine):
        return next(iter(self.windows(engine, 'AndroDosBackground')), None)

    def place(self, engine):
        """Where Windows has the icon; None when it has none."""
        window, area = self.window(engine), self.w.RECT()
        icon = self.icon_type(ctypes.sizeof(self.icon_type), window, self.number)
        if not window or self.shell.Shell_NotifyIconGetRect(ctypes.byref(icon), ctypes.byref(area)) < 0:
            return None
        return [area.left, area.top, area.right, area.bottom]

    def send(self, engine, event, x=0, y=0):
        """What Explorer posts for the icon (NOTIFYICON_VERSION_4)."""
        return self.user.PostMessageW(self.window(engine), self.ICON_MESSAGE, (y << 16) | x, ((self.number & 0xffff) << 16) | event)

    def event(self, name, act=None):
        """None without the event (no such app runs), else act's result, or whether it is set."""
        handle = self.kernel.OpenEventW(0x100002, False, self.events + name)  # SYNCHRONIZE | EVENT_MODIFY_STATE
        if not handle:
            return None
        try:
            return bool(self.kernel.SetEvent(handle)) if act == 'set' else self.kernel.WaitForSingleObject(handle, 0) == 0
        finally:
            self.kernel.CloseHandle(handle)


def open_taskbar(tray, record, need):
    """Without a taskbar there is no icon, and an app without an icon is not kept (as BACKGROUND-HOST.md says)."""
    explorer = None
    if not tray.windows(None, 'Shell_TrayWnd'):
        explorer = subprocess.Popen([str(Path(os.environ['SystemRoot']) / 'explorer.exe')])
        wait(lambda: tray.windows(None, 'Shell_TrayWnd'), 60)
        time.sleep(5)
    record['taskbar'] = {'found': bool(tray.windows(None, 'Shell_TrayWnd')), 'started_here': explorer is not None}
    need(record['taskbar']['found'], 'this Windows has no taskbar: the background cannot be tested here')
    return explorer


# What Android's own decoder made of the sounds on Linux (frames, SHA-256 of the 16-bit samples): the reference tool of
# art/framework/windows/mediacodec over the files of art/framework/sounds-inputs.lock.json.
SOUND_PCM = {'Cesium': (91283, '4638485408137ea48e4aaa5e115650935be2e1b0072fed258109bac46e37add2'),
             'Titan': (48982, '40e3d2da5e31b0a889ab6e397aa4bf8e02d42a821c7ade92d66155d538c68480'),
             'Europa': (42000, '2092fa32f41df3ee8d93085567f96452beaeb304ada2d2e1651394646c2de3fc'),
             'Helium': (100328, '209800e59368bd33f30282f2812bb391526e9bab494ec9b0cfac1ff819040b3a')}
SOUND_CHECKS = ['sounds_defaults', 'sounds_lists', 'sounds_allowed', 'sounds_channels', 'sounds_ringtone', 'sounds_player', 'sounds_asked',
                'sounds_picked', 'sounds_chosen', *('sounds_screen%d' % n for n in range(1, 5)), 'alarm_rang1', 'alarm_stopped', 'alarm_rang2', 'alarm_over']


def alarms_run(engine, runtime, apk, framework, root, files, dialogs, ui, out, result, need):
    """The device's sounds, the pages of Settings about them, and an alarm that rings while the app is hidden (SOUNDS-HOST.md)."""
    home = root / APP_ID
    record = result['sounds'] = {}
    tray, choice = Tray(dialogs, home), home / 'background.txt'
    for flag in ('textures', 'devices', 'notices', 'clips', 'backs', 'away', 'sound', 'background', 'apps.txt'):
        (files / flag).unlink(missing_ok=True)
    (files / 'sounds').write_text('')
    (home / 'notifications.txt').write_bytes(b'notifications=allowed\n')
    choice.write_bytes(b'close=background\n')
    given = Path(tempfile.mkdtemp(prefix='AndroDos sounds '))
    explorer = open_taskbar(tray, record, need)
    proc, output, readers = start(engine, runtime, apk, framework, root, extra={'ANDRODOS_NOTIFICATIONS_TEST': str(given), 'ANDRODOS_UI_LANGUAGES': 'en-US'})
    said = lambda key: pick.read_report(files / 'apps.txt').get(key)
    alive = lambda: proc.poll() is None

    def toast(title):
        """The number and the XML of the notification with this title."""
        for file in given.glob('*.xml'):
            try:
                text = file.read_text(encoding='utf-8')
                if title in text:
                    return file.stem, xml.etree.ElementTree.fromstring(text)
            except (OSError, xml.etree.ElementTree.ParseError):  # replaced at this moment
                pass
        return None

    def rings(number):
        """The user closes the window, and the alarm comes."""
        window = ui.window(5)
        if not window or not alive():
            need(False, 'alarm %d: no window to close' % number)
            return None
        ui.close(window)
        need(wait(lambda: not app_windows(dialogs) and tray.event('hidden') or not alive(), 30) and alive(), 'alarm %d: the window was not hidden' % number)
        need(wait(lambda: said('alarm_rang%d' % number) or not alive(), 60) and said('alarm_rang%d' % number) == 'ok', 'alarm %d: %r' % (number, said('alarm_rang%d' % number)))
        need(not app_windows(dialogs), 'alarm %d: a window opened by itself' % number)
        shown = toast('MARK alarm %d' % number)
        need(shown, 'alarm %d: no notification' % number)
        if shown:
            need(shown[1].get('scenario') == 'alarm' and [a.get('content') for a in shown[1].iter('action')] == ['MARK stop']
                 and shown[1].find('audio') is not None and shown[1].find('audio').get('silent') == 'true',
                 'alarm %d: the notification: %s' % (number, xml.etree.ElementTree.tostring(shown[1], encoding='unicode')))
        return shown

    try:
        need(ui.window(420), 'sounds: no app window')
        need(wait(lambda: all(toast('MARK ' + name) for name in ('own', 'mute', 'plain')) or not alive(), 60), 'the three notifications did not come')
        keys = record['keys'] = {name: (toast('MARK ' + name) or [None])[0] for name in ('own', 'mute', 'plain')}
        need(wait(lambda: said('sounds_screen1') or not alive(), 180), 'the sound picker did not open')
        time.sleep(1)
        if alive() and ui.window(5):
            (out / 'sound-picker.bmp').write_bytes(ui.capture(ui.window(5)))
        need(wait(lambda: said('sounds_screen4') or not alive(), 60), 'the sound page did not come back')
        if alive() and ui.window(5):
            (out / 'sound-page.bmp').write_bytes(ui.capture(ui.window(5)))
            ui.key(ui.window(5), VK_ESCAPE)
        need(wait(lambda: said('sounds_ready') or not alive(), 60) and said('sounds_ready'), 'Escape did not leave the sound page')
        time.sleep(2)
        shown = rings(1)
        if shown:
            (given / ('click-%s-0' % shown[0])).write_text('')  # the notification's Stop
            need(wait(lambda: said('alarm_stopped') or not alive(), 30) and wait(lambda: not toast('MARK alarm 1'), 15), 'the button did not stop the alarm')
            need(not app_windows(dialogs), 'the button opened the window')
        need(tray.event('open', 'set') and wait(lambda: app_windows(dialogs) or not alive(), 30), 'the hidden app cannot be opened')
        time.sleep(2)
        if rings(2):
            need(tray.event('open', 'set'), 'the ringing app cannot be opened')
            need(wait(lambda: said('alarm_over') or not alive(), 30) and said('alarm_screen') == '2', 'the alarm\'s screen did not open: %r' % said('alarm_screen'))
            need(app_windows(dialogs) and wait(lambda: not toast('MARK alarm 2'), 15), 'the alarm did not end')
        report = record['report'] = pick.read_report(files / 'apps.txt')
        for check in SOUND_CHECKS:
            need(report.get(check) == 'ok', '%s: %r' % (check, report.get(check)))
        need(tray.event('close', 'set'), 'the running app cannot be closed')
        proc.wait(timeout=180)
        for reader in readers:
            reader.join(30)
        need(proc.returncode == 0, 'the sounds run ended with %r' % proc.returncode)
        stderr = output.get('stderr', '')
        fields = lambda line: dict(part.split('=', 1) for part in line.split() if '=' in part)
        lines = [l[l.index('ANDRODOS_'):].strip() for l in stderr.splitlines() if 'ANDRODOS_' in l]
        played = record['played'] = [fields(l) for l in lines if l.startswith('ANDRODOS_PLAYER_AUDIO ')]
        tracks = record['tracks'] = [fields(l) for l in lines if l.startswith('ANDRODOS_AUDIO_TRACK ')]
        for title in ('Europa', 'Titan', 'Cesium'):  # the channel's own, the default notification's and the first default alarm's
            need(any((row['frames'], row['sha256']) == (str(SOUND_PCM[title][0]), SOUND_PCM[title][1]) for row in played), '%s was not played as Android decodes it: %r' % (title, played))
        need(sum(int(row['frames']) >= SOUND_PCM['Helium'][0] for row in played if row['rate'] == '48000') >= 2, 'the chosen alarm did not ring to its end twice: %r' % played)
        need(sum(int(row['frames']) for row in tracks) >= sum(frames for frames, _ in SOUND_PCM.values()), 'the output took less than was played: %r' % tracks)
        own = record['notification_sounds'] = [fields(l) for l in lines if l.startswith('ANDRODOS_NOTIFICATION_SOUND ')]
        need([(row['key'], row['playing']) for row in own] == [(keys['own'], 'true')], 'the notifications that the host played a sound for: %r' % own)
        shows = [fields(l) for l in lines if l.startswith('ANDRODOS_NOTIFICATIONS ') and ' show ' in l]
        windows = record['windows_sounds'] = {name: next((row.get('sound') for row in shows if row.get('key') == key), None) for name, key in keys.items()}
        need(windows == {'own': '0', 'mute': '0', 'plain': '1'}, 'the sounds that Windows was asked for: %r' % windows)
        need('MARK' not in stderr, 'a notification\'s text is in the engine\'s log')
    finally:
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        (out / 'sounds.stderr.log').write_text(output.get('stderr', ''), encoding='utf-8')
        (files / 'sounds').unlink(missing_ok=True)
        choice.unlink(missing_ok=True)
        shutil.rmtree(given, ignore_errors=True)
        if explorer is not None and explorer.poll() is None:
            explorer.kill()


def background_run(engine, runtime, apk, framework, root, files, dialogs, ui, out, result, need):
    """The last runs: the user closes the window of an app that goes on, also of a minimised one."""
    home = root / APP_ID
    record = result['background'] = {}
    tray, choice = Tray(dialogs, home), home / 'background.txt'
    need(not choice.exists(), 'a choice about the background that nobody made')
    for flag in ('textures', 'devices', 'notices', 'clips', 'backs', 'away', 'sound'):
        (files / flag).unlink(missing_ok=True)
    (home / 'notifications.txt').write_bytes(b'notifications=allowed\n')
    given = Path(tempfile.mkdtemp(prefix='AndroDos background '))
    explorer = open_taskbar(tray, record, need)

    def said(key):
        return pick.read_report(files / 'apps.txt').get(key)

    @contextlib.contextmanager
    def app(name, how='', mode='auto'):
        """A run of the app with the choice on, to the first look at its screen."""
        choice.write_bytes(b'close=background\n')  # as AppBackground.Set writes it
        (files / 'background').write_text(how)
        for flag in ('apps.txt', 'no-screen'):
            (files / flag).unlink(missing_ok=True)
        proc, output, readers = start(engine, runtime, apk, framework, root, extra={'ANDRODOS_NOTIFICATIONS_TEST': str(given), 'ANDRODOS_UI_LANGUAGE': 'he'}, window=mode)
        process = None
        try:
            window = ui.window(240)
            need(window and wait(lambda: said('bg_resumes') == '1' or proc.poll() is not None, 60) and said('bg_resumes') == '1', name + ': the app did not start')
            owner = tray.w.DWORD()
            if window:
                dialogs.user.GetWindowThreadProcessId(window, ctypes.byref(owner))
                process = tray.kernel.OpenProcess(0x100000, False, owner.value)  # SYNCHRONIZE
            need(tray.event('open') is not None and tray.event('hidden') is False and not tray.place(proc.pid), name + ': in the background with its window open')
            yield proc, output
            need(wait(lambda: proc.poll() is not None, 60), name + ': the engine did not end')
            for reader in readers:
                reader.join(30)
            need(proc.returncode == 0, '%s: ended with %r' % (name, proc.returncode))
            need(process and tray.kernel.WaitForSingleObject(process, 5000) == 0, name + ': the app\'s process is left')
            need(tray.event('open') is None and tray.event('hidden') is None, name + ': its names are left')
        finally:
            if process:
                tray.kernel.CloseHandle(process)
            if proc.poll() is None:
                proc.kill()
                proc.wait()
            for reader in readers:
                reader.join(30)
            (out / ('background-%s.stderr.log' % name)).write_text(output.get('stderr', ''), encoding='utf-8')

    def hide(proc, what, times, close=ui.close):
        window = ui.window(5)
        if not window or proc.poll() is not None:
            need(False, what + ': no window to close')
            return False
        close(window)
        hidden = wait(lambda: said('bg_stops') == str(times) or proc.poll() is not None, 30) and proc.poll() is None
        need(hidden and wait(lambda: not app_windows(dialogs), 5), what + ': the X did not hide the window, or ended the app (exit %r)' % proc.poll())
        need(tray.event('hidden') and tray.place(proc.pid), what + ': no icon, or not known as hidden')
        return bool(hidden)

    def area_of(window):
        area = tray.w.RECT()
        return [area.left, area.top, area.right, area.bottom] if window and dialogs.user.GetWindowRect(window, ctypes.byref(area)) else None

    def iconic():
        return any(dialogs.user.IsIconic(h) for h in app_windows(dialogs))

    def minimise(proc, what, times):
        """As the taskbar does it: the app is stopped, has its window there, and is not in the background."""
        dialogs.user.PostMessageW(ui.window(5), 0x0112, 0xF020, 0)  # WM_SYSCOMMAND SC_MINIMIZE
        need(wait(lambda: iconic() and said('bg_stops') == str(times) or proc.poll() is not None, 30) and iconic(), what + ': not minimised')
        need(tray.event('hidden') is False and not tray.place(proc.pid), what + ': minimised it is known as hidden')

    def back(proc, what, times):
        """The same screen as it was, and no icon."""
        need(wait(lambda: (app_windows(dialogs) and said('bg_resumes') == str(times)) or proc.poll() is not None, 30) and app_windows(dialogs) and not iconic(), what + ' did not open the window')
        need(wait(lambda: not tray.place(proc.pid) and tray.event('hidden') is False, 10), what + ': the icon stayed')
        now = pick.read_report(files / 'apps.txt')
        need(now.get('bg_kept') == now.get('bg_typed') and now.get('bg_created') == '1' and 'bg_destroys' not in now, '%s: not the same screen: %r' % (what, now))
        time.sleep(2)  # the next X is another one

    def reminder():
        for file in given.glob('*.xml'):
            try:
                if 'MARK reminder' in file.read_text(encoding='utf-8'):
                    return file.stem
            except OSError:  # replaced at this moment
                pass
        return None

    def menu(proc):
        """The icon's menu by the keyboard: its entries, then the last of them."""
        tray.send(proc.pid, tray.CONTEXT_MENU, 200, 200)
        if not wait(lambda: tray.windows(proc.pid, '#32768', True), 15):
            need(False, 'the icon\'s menu did not open')
            return
        shown, words = tray.windows(proc.pid, '#32768', True)[0], []
        handle = dialogs.user.SendMessageW(shown, 0x01E1, 0, None)  # MN_GETHMENU
        for i in range(max(dialogs.user.GetMenuItemCount(handle), 0)):
            text = ctypes.create_unicode_buffer(64)
            dialogs.user.GetMenuStringW(handle, i, text, 64, 0x400)  # MF_BYPOSITION
            words.append(text.value.replace('&', ''))
        record['menu'] = words
        need(words == ['פתח', 'סגור'], 'the icon\'s menu: %r' % words)
        area = tray.w.RECT()
        if dialogs.user.GetWindowRect(shown, ctypes.byref(area)):
            (out / 'background-menu.bmp').write_bytes(screen(ui, [area.left, area.top, area.right, area.bottom]))
        for key in (0x26, 0x0D):  # Up: from nothing to the last; Enter
            dialogs.user.PostMessageW(shown, 0x100, key, 1)
            time.sleep(0.3)
        need(wait(lambda: not dialogs.user.IsWindow(shown) or not dialogs.user.IsWindowVisible(shown), 10), 'the menu stayed open')

    def dot(proc, what, on, taskbar=False):
        """The dot for a notification that waits (BACKGROUND-HOST.md): the event that AndroDos reads, and the icons."""
        need(wait(lambda: tray.event('notice') is on or proc.poll() is not None, 15) and tray.event('notice') is on, '%s: the dot is %r' % (what, tray.event('notice')))
        time.sleep(3)
        if on:
            bar = (tray.windows(None, 'Shell_TrayWnd') or [None])[0]
            area = area_of(bar)
            if area:
                where, picture = 'taskbar' if taskbar else 'icon', screen(ui, area)
                (out / ('background-dot-%s.bmp' % where)).write_bytes(picture)
                record.setdefault('dot_red', {})[where] = reds(picture)

    dialogs.user.GetWindowRect.argtypes = [tray.w.HWND, ctypes.POINTER(tray.w.RECT)]
    dialogs.user.IsIconic.argtypes = [tray.w.HWND]
    try:
        with app('icon') as (proc, output):
            if hide(proc, 'the first X', 1):
                record['icon_at'] = tray.place(proc.pid)
                need(wait(lambda: said('bg_alarms') == '1' or proc.poll() is not None, 60) and said('bg_exact_alarms') == '1', 'no alarm in the background')
                record['while_hidden'] = pick.read_report(files / 'apps.txt')
                need(said('bg_refused') == 'ok' and not app_windows(dialogs), 'a screen opened by itself: %r' % said('bg_refused'))
                need(reminder(), 'no notification from the background')
                dot(proc, 'a notification in the background', True)
                need(wait(lambda: said('bg_trims') == '20,40', 15), 'the memory calls: %r' % said('bg_trims'))
                need(int(said('bg_importance') or 0) >= 300, 'the app thinks that it is on the screen: %r' % said('bg_importance'))
                # Explorer started anew: the icon is added again.
                dialogs.user.RegisterWindowMessageW.restype = tray.w.UINT
                dialogs.user.RegisterWindowMessageW.argtypes = [tray.w.LPCWSTR]
                dialogs.user.PostMessageW(tray.window(proc.pid), dialogs.user.RegisterWindowMessageW('TaskbarCreated'), 0, 0)
                time.sleep(1)
                need(tray.place(proc.pid), 'no icon after the taskbar was made anew')
                tray.send(proc.pid, tray.SELECT)
                back(proc, 'a click on the icon', 2)
                dot(proc, 'opened by its icon', False)
            if hide(proc, 'the second X', 2):
                need(wait(lambda: said('bg_alarms') == '2' or proc.poll() is not None, 60) and reminder(), 'no second notification')
                dot(proc, 'the same notification anew', True)
                (given / ('click-%s' % reminder())).write_text('')
                back(proc, 'a click on the notification', 3)
                need(wait(lambda: said('bg_clicked') == 'ok', 10), 'the click did not reach the app: %r' % said('bg_clicked'))
            if hide(proc, 'the third X', 3):
                second, second_output, second_readers = start(engine, runtime, apk, framework, root)
                need(wait(lambda: second.poll() is not None, 60), 'the second launch did not end')
                if second.poll() is None:
                    second.kill()
                    second.wait()
                for reader in second_readers:
                    reader.join(30)
                record['second_launch'] = {'exit': second.returncode, 'stdout': second_output.get('stdout', '')[-300:]}
                need(second.returncode == 0 and '"opened_running_app":true' in second_output.get('stdout', ''), 'the second launch: %r' % record['second_launch'])
                back(proc, 'a second launch', 4)
            # Minimised to the taskbar: the dot is on its button there. Dismissed, it goes. (A screen that a minimised app
            # starts waits for its user, WINDOW-HOST.md; here the first one is looked for.)
            (files / 'no-screen').write_text('')
            minimise(proc, 'minimised with a notification', 4)
            if wait(lambda: reminder() or proc.poll() is not None, 60) and reminder():
                dot(proc, 'a notification while minimised', True, taskbar=True)
                (given / ('dismiss-%s' % reminder())).write_text('')
                dot(proc, 'the notification dismissed', False)
            else:
                need(False, 'no notification while minimised')
            need(tray.event('open', 'set'), 'the app minimised with a notification cannot be opened')
            back(proc, 'opened after the dot', 5)
            if hide(proc, 'the fourth X', 5):
                menu(proc)
        lines = record['lines'] = [l.strip()[:200] for l in output.get('stderr', '').splitlines() if 'ANDRODOS_BACKGROUND' in l or 'ANDRODOS_ACTIVITY_REFUSED' in l]
        need(sum('hidden icon=1' in l for l in lines) == 4 and sum(l.endswith('BACKGROUND shown') for l in lines) == 3, 'the log: %r' % lines)
        need(any('close by=icon' in l for l in lines) and any('reason=background' in l for l in lines) and not any('did not answer' in l for l in lines), 'the log: %r' % lines)
        marks = [dict(part.split('=') for part in l.split('ANDRODOS_BACKGROUND ')[1].split()) for l in lines if 'ANDRODOS_BACKGROUND notice=' in l]
        need(any(m == {'notice': '1', 'icon': '1', 'taskbar_buttons': '0'} for m in marks) and any(m['notice'] == '1' and int(m['taskbar_buttons']) > 0 for m in marks),
             'the dot on the icon and on the taskbar button: %r' % marks)
        # And in the picture of the taskbar: its red, which was not there while the window was away.
        need(record['dot_red'].get('taskbar', 0) >= record['dot_red'].get('icon', 0) + 12, 'the dot is not to be seen on the taskbar: %r' % record['dot_red'])
        need('MARK' not in output.get('stderr', '') and SHOWN_NAME not in output.get('stderr', ''), 'a text or the app\'s name is in the engine\'s log')

        # The manager's part, the memory after a minute, and the choice taken back while the app runs.
        with app('manager') as (proc, output):
            dialogs.user.ShowWindow(ui.window(5), 3)  # SW_MAXIMIZE
            time.sleep(1)
            large = area_of(ui.window(5))
            if hide(proc, 'the X before the memory is measured', 1):
                time.sleep(62)
                need(proc.poll() is None and not app_windows(dialogs), 'the app did not stay in the background for a minute')
                need(tray.event('open', 'set'), 'the running app cannot be opened')
                back(proc, 'the manager', 2)
                record['maximised'] = [large, area_of(ui.window(5))]
                need(record['maximised'][0] == record['maximised'][1], 'the maximised window came back as %r' % record['maximised'])
            choice.unlink()
            window = ui.window(5)
            if window:
                ui.close(window)
        stderr = output.get('stderr', '')
        record['memory'] = [dict(part.split('=') for part in l[l.index('_MEMORY') + 7:].split()) for l in stderr.splitlines() if 'ANDRODOS_BACKGROUND_MEMORY' in l]
        need([row.get('after_s') for row in record['memory']] == ['5', '60'] and all(int(row['app_working_set_mb']) > 0 for row in record['memory']), 'the memory: %r' % record['memory'])
        need(stderr.count('ANDRODOS_BACKGROUND hidden') == 1 and 'BACKGROUND close' not in stderr, 'the X with the choice taken back did not simply end the app')

        # The other way off the screen, and from one to the other: one stop, one return.
        with app('minimised', 'quiet', 'fullscreen') as (proc, output):
            minimise(proc, 'minimised first', 1)
            need(wait(lambda: said('bg_trims') == '20', 5), 'minimised: the memory calls: %r' % said('bg_trims'))
            if hide(proc, 'the X of a minimised window', 1):
                need(wait(lambda: said('bg_trims') == '20,40', 15) and said('bg_stops') == '1', 'minimised, then closed: %r' % pick.read_report(files / 'apps.txt'))
                need(tray.event('open', 'set'), 'the app closed while minimised cannot be opened')
                back(proc, 'opened after it was minimised', 2)
            minimise(proc, 'minimised again', 2)
            need(tray.event('open', 'set'), 'the minimised app cannot be opened')
            back(proc, 'opened from the taskbar', 3)
            # What the bar of a full-screen window sends for its Close (full_screen_bar.h).
            if hide(proc, 'Close in full screen', 3, lambda h: dialogs.user.PostMessageW(h, 0x0112, 0xF060, 0)):
                need(tray.event('close', 'set'), 'the running app cannot be closed')
        lines = record['minimised'] = [l.strip()[:200] for l in output.get('stderr', '').splitlines() if 'ANDRODOS_BACKGROUND' in l or 'ANDRODOS_WINDOW_TASK' in l]
        need(sum('hidden icon=1' in l for l in lines) == 2 and sum(l.endswith('BACKGROUND shown') for l in lines) == 1, 'minimised, the log: %r' % lines)

        # A sign-in that comes back from the user's browser (BACKGROUND-HOST.md, "A link that comes back"): the manager's
        # part is played here. The waiting screen gets the address, and never sees itself come back without one.
        with app('link', 'browser') as (proc, output):
            need(wait(lambda: said('link_state') == 'waiting' or proc.poll() is not None, 60) and said('link_state') == 'waiting', 'the sign-in did not start: %r' % said('link_state'))
            need(said('link_browser') == 'ok', 'an app that looks for a browser finds: %r' % said('link_browser'))
            time.sleep(2)

            def link(what, address, state, shown=True):
                (home / 'link.txt').write_bytes(address.encode() + b'\n')  # as AppLinks.Give writes it
                need(tray.event('link', 'set'), what + ': the app takes no links')
                need(wait(lambda: said('link_state') == state or proc.poll() is not None, 30) and said('link_state') == state, '%s: %r' % (what, said('link_state')))
                need(not (home / 'link.txt').exists(), what + ': the address is left on the disk')
                need(not shown or wait(lambda: app_windows(dialogs) and not iconic() and not tray.event('hidden'), 15), what + ': the app did not come forward')
                time.sleep(2)

            link('a link with the window open', 'com.androdos.appsfixture://signed-in?code=MARK1', 'got MARK1')
            dialogs.user.PostMessageW(ui.window(5), 0x0112, 0xF020, 0)
            need(wait(iconic, 15), 'the app that signs in was not minimised')
            time.sleep(3)
            link('a link while minimised', 'com.androdos.appsfixture://signed-in?code=MARK2', 'got MARK2')
            ui.close(ui.window(5))
            need(wait(lambda: tray.event('hidden') and not app_windows(dialogs), 30), 'the app that signs in was not hidden')
            time.sleep(3)
            link('a link while hidden', 'com.androdos.appsfixture://signed-in?code=MARK3', 'got MARK3')
            link('a web address', 'https://signed-in.example/?code=MARK4', 'got MARK3')
            link('an address no screen takes', 'com.androdos.appsfixture://other?code=MARK5', 'got MARK3')
            need(tray.event('close', 'set'), 'the app that signed in cannot be closed')
        stderr = output.get('stderr', '')
        lines = record['link'] = [l.strip()[:200] for l in stderr.splitlines() if 'ANDRODOS_BACKGROUND link=' in l or 'ANDRODOS_LINK' in l]
        need(sum('link=taken' in l for l in lines) == 4 and sum('link=refused' in l for l in lines) == 1 and
             [l for l in lines if 'ANDRODOS_LINK' in l] == ['ANDRODOS_LINK started=true'] * 3 + ['ANDRODOS_LINK started=false'], 'the links, the log: %r' % lines)
        need('MARK' not in stderr, 'an address is in the log')

        with app('hangs', 'hang') as (proc, output):
            if hide(proc, 'the X of an app that hangs', 1):
                need(wait(lambda: said('bg_hangs') == 'ok', 15), 'the app does not hang')
                time.sleep(1)
                need(tray.event('close', 'set'), 'the running app cannot be closed')
        need('ended=the app did not answer' in output.get('stderr', '') and '"closed_unanswered":true' in output.get('stdout', ''), 'an app that hangs was not ended by the engine')

        with app('session') as (proc, output):
            if hide(proc, 'the X before the end of the session', 1):
                dialogs.user.PostMessageW(tray.window(proc.pid), tray.END_SESSION, 1, 0)
        choice.unlink(missing_ok=True)
        stuck_run(engine, runtime, apk, framework, root, files, dialogs, tray, ui, out, record, need)
        need('close by=session' in output.get('stderr', '') and 'did not answer' not in output.get('stderr', ''), 'the end of the session did not close the app')
    finally:
        choice.unlink(missing_ok=True)
        shutil.rmtree(given, ignore_errors=True)
        if explorer is not None and explorer.poll() is None:
            explorer.kill()


def stuck_run(engine, runtime, apk, framework, root, files, dialogs, tray, ui, out, record, need):
    """An app whose provider never returns: no window, and no code of it that could answer (RunWatch)."""
    (files / 'background').write_text('quiet')
    (files / 'stuck').write_text('')
    (files / 'apps.txt').unlink(missing_ok=True)
    runs = []

    def run():
        runs.append(start(engine, runtime, apk, framework, root))
        return runs[-1][0]

    try:
        first, began = run(), time.time()
        need(wait(lambda: tray.event('stuck') is not None or first.poll() is not None, 60) and tray.event('stuck') is False, 'stuck: known as stuck at its start')
        need(wait(lambda: tray.event('stuck') or first.poll() is not None, 200, 1) and first.poll() is None, 'stuck: an app without a window is not known as stuck')
        record['stuck_after_s'] = round(time.time() - began)
        need(record['stuck_after_s'] >= 55 and not app_windows(dialogs) and tray.event('open') is None, 'stuck: after %r s, or it has a window' % record['stuck_after_s'])
        (files / 'stuck').unlink()
        second = run()  # its user opens it again
        need(wait(lambda: first.poll() is not None, 60) and first.returncode == 0, 'stuck: a second launch did not end it (exit %r)' % first.poll())
        need(ui.window(240) and wait(lambda: pick.read_report(files / 'apps.txt').get('bg_resumes') == '1', 60), 'stuck: the second launch did not open the app')
        time.sleep(11)  # a look of the watch
        need(tray.event('stuck') is False and second.poll() is None, 'an app with its window is known as stuck')
        need(tray.event('end', 'set'), 'a running app cannot be ended')
        need(wait(lambda: second.poll() is not None, 30) and second.returncode == 0 and not app_windows(dialogs), 'the app was not ended (exit %r)' % second.poll())
        need(tray.event('end') is None and tray.event('stuck') is None, 'stuck: its names are left')
    finally:
        (files / 'stuck').unlink(missing_ok=True)
        for proc, output, readers in runs:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
            for reader in readers:
                reader.join(30)
        for name, (_, output, _) in zip(('first', 'second'), runs):
            (out / ('stuck-%s.stderr.log' % name)).write_text(output.get('stderr', ''), encoding='utf-8')
    if len(runs) == 2:
        need('ANDRODOS_APP_STUCK no window' in runs[0][1].get('stderr', '') and 'ended the previous run, which was stuck' in runs[1][1].get('stderr', ''), 'stuck: the logs do not say so')
        need('ended=the user ended it' in runs[1][1].get('stderr', '') and 'ANDRODOS_APP_STUCK' not in runs[1][1].get('stderr', ''), 'the second run: its log')


def reds(picture):
    """How many pixels of a 24-bit BMP have the red of the notification dot (background_text.cpp, kDot)."""
    width, height = (int.from_bytes(picture[at:at + 4], 'little') for at in (18, 22))
    stride = (width * 3 + 3) & ~3
    return sum(all(abs(a - b) < 12 for a, b in zip(picture[at:at + 3], (37, 48, 217)))
               for y in range(height) for at in range(54 + y * stride, 54 + y * stride + width * 3, 3))


def screen(ui, area):
    """A part of the desktop as the user sees it, as a 24-bit BMP (for a person to look at)."""
    left, top, width, height = area[0], area[1], area[2] - area[0], area[3] - area[1]
    ui.gdi.BitBlt.argtypes = [ui.w.HDC] + [ctypes.c_int] * 4 + [ui.w.HDC, ctypes.c_int, ctypes.c_int, ui.w.DWORD]
    desktop = ui.user.GetDC(None)
    memory = ui.gdi.CreateCompatibleDC(desktop)
    bitmap = ui.gdi.CreateCompatibleBitmap(desktop, width, height)
    before = ui.gdi.SelectObject(memory, bitmap)
    try:
        ui.gdi.BitBlt(memory, 0, 0, width, height, desktop, left, top, 0x40CC0020)  # SRCCOPY|CAPTUREBLT
        stride = (width * 3 + 3) & ~3
        header = (ctypes.c_uint32 * 10)(40, width, height, 1 | (24 << 16), 0, stride * height, 0, 0, 0, 0)
        pixels = ctypes.create_string_buffer(stride * height)
        info = bytes(header)
        ui.gdi.GetDIBits(memory, bitmap, 0, height, pixels, header, 0)
        return b'BM' + (54 + len(pixels.raw)).to_bytes(4, 'little') + b'\0\0\0\0' + (54).to_bytes(4, 'little') + info + pixels.raw
    finally:
        ui.gdi.SelectObject(memory, before)
        ui.gdi.DeleteObject(bitmap)
        ui.gdi.DeleteDC(memory)
        ui.user.ReleaseDC(None, desktop)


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
            for check in ('texture_canvas', 'texture_gl', 'flutter_image'):
                need(textures.get(check) == 'ok', '%s: %r %r' % (check, textures.get(check), textures.get(check + '_thread')))
            shown = ui.window(5)
            if shown and second.poll() is None:
                image = ui.capture(shown, True)  # as the desktop composed it: the frames are a GPU swap chain's
                (out / 'textures.bmp').write_bytes(image)
                width, height = ui.size(shown)
                colours = result['texture_colours'] = [split.bmp_pixel(image, width // 2, height * part // 6) for part in (1, 3, 5)]
                need(all(split.close_to(*pair, 8) for pair in zip(colours, ((255, 0, 0), (0, 255, 0), (0, 0, 255)))), 'the TextureViews and the engine\'s frames show %r' % colours)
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
        # 0.2.0.10 left is replaced by it at the next run.
        same = result['one_apk'] = {'first': placed.is_file() and os.path.samefile(placed, stored)}
        placed.unlink(missing_ok=True)
        shutil.copy(stored, placed)
        devices_run(engine, native / 'runtime', apk, framework, root, files, dialogs, ui, out, result, need)
        same.update(after_a_copy=placed.is_file() and os.path.samefile(placed, stored), names=os.stat(stored).st_nlink, unchanged=sha(stored) == row['sha256'])
        need(same['first'] and same['after_a_copy'] and same['unchanged'], 'the APK is on the disk twice, or changed: %r' % same)
        notices_run(engine, native / 'runtime', apk, framework, root, files, dialogs, ui, out, result, need)
        clips_run(engine, native / 'runtime', apk, framework, root, files, ui, out, result, need)
        for languages, chosen, direction in BACK_RUNS:
            back_run(engine, native / 'runtime', apk, framework, root, files, dialogs, ui, out, result, need, languages, chosen, direction)
        for mode, languages, gpu in AWAY_RUNS:
            away_run(engine, native / 'runtime', apk, framework, root, files, dialogs, ui, out, result, need, mode, languages, gpu)
        for gpu in (None, 'warp'):
            pad_run(engine, native / 'runtime', apk, framework, root, files, ui, out, result, need, gpu)
        media_run(engine, native / 'runtime', apk, framework, root, files, ui, out, result, need)
        names_run(engine, native / 'runtime', apk, framework, root, files, ui, out, result, need)
        for closing in (True, False):
            faults_run(engine, native / 'runtime', apk, framework, root, files, ui, out, result, need, closing)
        for test in ('lost', 'late'):
            sound_run(engine, native / 'runtime', apk, framework, root, files, ui, out, result, need, test)
        for again in (False, True):
            calendar_run(engine, native / 'runtime', apk, framework, root, files, ui, out, result, need, again)
        background_run(engine, native / 'runtime', apk, framework, root, files, dialogs, ui, out, result, need)
        alarms_run(engine, native / 'runtime', apk, framework, root, files, dialogs, ui, out, result, need)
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
