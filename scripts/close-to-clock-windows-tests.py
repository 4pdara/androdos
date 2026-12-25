"""What X does in the manager (Settings, "Closing the window"), on Windows as a user meets it.

1. At first X closes AndroDos.
2. The setting is turned on by its own switch; then X hides the window, AndroDos goes on and its icon is in the
   notification area (asked of Windows itself, with a picture).
3. The icon's click opens the window and the icon goes.
4. Hidden again, starting AndroDos once more opens the same window.
5. Hidden again, "Close AndroDos" in the icon's menu, chosen by the keyboard, closes it: no process and no icon.
6. Hidden, it closes when Windows or a Setup asks for that (WM_QUERYENDSESSION, WM_ENDSESSION).
"""
import argparse, ctypes, json, platform, shutil, subprocess, sys, tempfile, time
from ctypes import wintypes as wt
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import setup_windows  # noqa: E402

user, shell = ctypes.WinDLL('user32'), ctypes.WinDLL('shell32')
user.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
user.FindWindowW.restype = wt.HWND
CALLBACK = 0x8000 + 0x0A1  # ClockIcon.cs
UIA = r'''
param([int]$Process, [string]$Id)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$A = [System.Windows.Automation.AutomationElement]
$owned = New-Object System.Windows.Automation.PropertyCondition($A::ProcessIdProperty, $Process)
$named = New-Object System.Windows.Automation.PropertyCondition($A::AutomationIdProperty, $Id)
$end = (Get-Date).AddSeconds(60)
do {
  foreach ($window in $A::RootElement.FindAll([System.Windows.Automation.TreeScope]::Children, $owned)) {
    $found = $window.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $named)
    if ($found -and $found.Current.IsEnabled) {
      $pattern = $null
      if ($found.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$pattern)) { $pattern.Toggle() }
      else { $found.GetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern).Select() }
      exit 0
    }
  }
  Start-Sleep -Milliseconds 300
} while ((Get-Date) -lt $end)
exit 3
'''


class IconId(ctypes.Structure):
    _fields_ = [('size', wt.DWORD), ('window', wt.HWND), ('id', wt.UINT), ('item', ctypes.c_byte * 16)]


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def wait(condition, seconds=20):
    end = time.time() + seconds
    while time.time() < end:
        value = condition()
        if value:
            return value
        time.sleep(0.2)
    return None


def main_window(process):
    """The manager's window, also while it is hidden."""
    found = []

    def each(window, _):
        owner = wt.DWORD()
        user.GetWindowThreadProcessId(window, ctypes.byref(owner))
        title = ctypes.create_unicode_buffer(256)
        user.GetWindowTextW(window, title, 256)
        if owner.value == process.pid and title.value.startswith('AndroDos') and not user.GetWindow(window, 4):
            name = ctypes.create_unicode_buffer(256)
            user.GetClassNameW(window, name, 256)
            if name.value.startswith('HwndWrapper'):
                found.append(window)
        return True
    user.EnumWindows(setup_windows.ENUM(each), 0)
    return found[0] if found else None


class UniqueProcess(ctypes.Structure):
    _fields_ = [('process', wt.DWORD), ('started', wt.FILETIME)]


def end_as_windows(process):
    """Windows' own Restart Manager asks the program to end, as at the end of a session and before an update (WM_QUERYENDSESSION
    and WM_ENDSESSION to its windows), without force. 0: it ended; 351: it refused, or did not answer."""
    manager, kernel = ctypes.WinDLL('rstrtmgr'), ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.GetProcessTimes.argtypes = [wt.HANDLE] + [ctypes.POINTER(wt.FILETIME)] * 4
    one, unused = UniqueProcess(process=process.pid), [wt.FILETIME() for _ in range(3)]
    require(kernel.GetProcessTimes(int(process._handle), ctypes.byref(one.started), *map(ctypes.byref, unused)), 'when AndroDos started is not known')
    session, key = wt.DWORD(), ctypes.create_unicode_buffer(33)
    error = manager.RmStartSession(ctypes.byref(session), 0, key)
    require(error == 0, 'the Restart Manager did not start: %d' % error)
    try:
        error = manager.RmRegisterResources(session, 0, None, 1, ctypes.byref(one), 0, None)
        require(error == 0, 'the Restart Manager did not take AndroDos: %d' % error)
        return manager.RmShutdown(session, 0, None)
    finally:
        manager.RmEndSession(session)


def icon(window):
    """The place Windows has for the icon; None: there is no icon."""
    r, which = wt.RECT(), IconId(ctypes.sizeof(IconId), window, 1)
    return [r.left, r.top, r.right, r.bottom] if shell.Shell_NotifyIconGetRect(ctypes.byref(which), ctypes.byref(r)) == 0 else None


class IconData(ctypes.Structure):
    _fields_ = [('size', wt.DWORD), ('window', wt.HWND), ('id', wt.UINT), ('flags', wt.UINT), ('message', wt.UINT), ('icon', wt.HANDLE),
                ('tip', wt.WCHAR * 128), ('state', wt.DWORD), ('mask', wt.DWORD), ('info', wt.WCHAR * 256), ('version', wt.UINT),
                ('title', wt.WCHAR * 64), ('info_flags', wt.DWORD), ('item', ctypes.c_byte * 16), ('balloon', wt.HANDLE)]


def known(window):
    """Whether Windows holds the icon at all: a change of nothing succeeds only on an icon that is there. An icon that Windows
    keeps behind the arrow may have no place of its own (icon() is None) and is still there for its user."""
    data = IconData(size=ctypes.sizeof(IconData), window=window, id=1)
    return bool(shell.Shell_NotifyIconW(1, ctypes.byref(data)))


def behind_the_arrow(path):
    """A picture with the icons behind the arrow open, as a user opens them by the keyboard: Win+B, Enter."""
    from PIL import ImageGrab
    for keys in ((0x5B, 0x42), (0x0D,)):
        for key in keys:
            user.keybd_event(key, 0, 0, 0)
        for key in reversed(keys):
            user.keybd_event(key, 0, 2, 0)
        time.sleep(1)
    ImageGrab.grab(all_screens=True).save(path)
    for _ in range(2):
        user.keybd_event(0x1B, 0, 0, 0)
        user.keybd_event(0x1B, 0, 2, 0)
        time.sleep(0.3)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--desktop', required=True)
    p.add_argument('--version', required=True)
    p.add_argument('--output', required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows', 'Windows required')
    exe, out = str(Path(a.desktop).resolve()), Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='AndroDos clock '))
    ui, root = work / 'ui.ps1', work / 'library שלום'
    ui.write_text(UIA, encoding='utf-8-sig')
    root.mkdir()
    prefs = root / 'desktop-ui.json'
    prefs.write_text(json.dumps({'Language': 'he', 'FirstRunCompleted': True, 'AutoUpdatesEnabled': False, 'CompatibilityListEnabled': False,
                                 'LastSeenVersion': a.version}), encoding='utf-8')  # no list of changes over the window
    # The question about ads was answered.
    (root / 'settings.json').write_text(json.dumps({'BlockAds': False}), encoding='utf-8')
    result, started = {'passed': False, 'windows': platform.platform(), 'steps': []}, []

    def start():
        process = subprocess.Popen([exe, '--root', str(root)])
        started.append(process)
        window = wait(lambda: (lambda w: w if w and user.IsWindowVisible(w) else None)(main_window(process)), 60)
        require(window, 'the manager has no window')
        time.sleep(3)
        return process, window

    def press(process, control):
        r = subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(ui), '-Process', str(process.pid), '-Id', control], capture_output=True, text=True)
        require(r.returncode == 0, 'could not press %s: %s' % (control, r.stderr[-400:]))

    def hide(process, window):
        user.PostMessageW(window, 0x112, 0xF060, 0)  # WM_SYSCOMMAND, SC_CLOSE: X
        require(wait(lambda: not user.IsWindowVisible(window)), 'X did not hide the window')
        there, place = wait(lambda: known(window), 10), wait(lambda: icon(window), 5)
        if not place:
            behind_the_arrow(out / ('behind-the-arrow-%d.png' % len(result['steps'])))
        require(process.poll() is None and there, 'hidden: exit %r, icon known %r, at %r' % (process.poll(), there, place))
        return place

    def step(name, **values):
        result['steps'].append({'step': name, **values})

    try:
        manager, window = start()
        require(not known(window), 'an icon before anything was hidden')
        user.PostMessageW(window, 0x112, 0xF060, 0)
        require(wait(lambda: manager.poll() is not None), 'X did not close AndroDos while the setting is off')
        step('off: X closes', exit=manager.returncode)

        manager, window = start()
        press(manager, 'SettingsNav')
        press(manager, 'CloseToClockSwitch')
        require(wait(lambda: json.loads(prefs.read_text(encoding='utf-8')).get('CloseToClock') is True), 'the choice was not kept')
        place = hide(manager, window)
        setup_windows.bar(out / 'hidden-taskbar.png')
        step('on: X hides', icon=place)

        user.PostMessageW(window, CALLBACK, 0, 0x400 | 1 << 16)
        require(wait(lambda: user.IsWindowVisible(window)) and wait(lambda: not known(window)), 'a click on the icon did not open the window, or the icon stayed')
        step('the click opens')

        hide(manager, window)
        second = subprocess.run([exe, '--root', str(root)], timeout=60)
        require(second.returncode == 0 and wait(lambda: user.IsWindowVisible(window)) and manager.poll() is None, 'a second start did not open the window')
        step('a second start opens')

        x = hide(manager, window) or [user.GetSystemMetrics(0) - 200, user.GetSystemMetrics(1) - 40]
        user.PostMessageW(window, CALLBACK, (x[0] + 4) | (x[1] + 4) << 16, 0x7B | 1 << 16)
        menu = wait(lambda: user.FindWindowW('#32768', None), 10)
        require(menu and user.IsWindowVisible(wt.HWND(menu)), 'the icon has no menu')
        from PIL import ImageGrab
        time.sleep(0.5)
        ImageGrab.grab(all_screens=True).save(out / 'menu.png')
        for key in (0x28, 0x28, 0x0D):  # down, down, Enter: the second line
            user.keybd_event(key, 0, 0, 0)
            user.keybd_event(key, 0, 2, 0)
            time.sleep(0.2)
        require(wait(lambda: manager.poll() is not None), 'the menu did not close AndroDos')
        require(not known(window), 'the icon stayed after AndroDos closed')
        step('the menu closes', exit=manager.returncode)

        manager, window = start()
        hide(manager, window)
        ended = end_as_windows(manager)
        require(ended == 0, 'AndroDos refused to end with Windows: the Restart Manager says %d' % ended)
        require(wait(lambda: manager.poll() is not None), 'AndroDos stayed when it was asked to end')
        step('ends with Windows')
        result['passed'] = True
    except Exception as error:
        result['error'] = '%s: %s' % (type(error).__name__, error)
        try:
            from PIL import ImageGrab
            ImageGrab.grab(all_screens=True).save(out / 'failed.png')
        except Exception:
            pass
        raise
    finally:
        for process in started:
            if process.poll() is None:
                process.kill()
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
        shutil.rmtree(work, ignore_errors=True)
    print(json.dumps(result, ensure_ascii=False))


if __name__ == '__main__':
    main()
