"""The manual keyboard pass (docs/ui/ACCESSIBILITY-MANUAL-PASS.he.md) with a real screen reader, on Windows.

The product's own Setup is installed. NVDA runs with its Hebrew interface and a silent voice, and writes every word it says
and every key it gets to its log. Only real keys are pressed, no pointer: each step of the pass is done, what NVDA said is
kept, and the words that the pass asks for must be among it. A step that fails does not hide the next ones.

What it cannot tell: how a voice pronounces the words, and what a person finds pleasant. Narrator is not run.
"""
import argparse, ctypes, hashlib, importlib.util, json, os, platform, re, shutil, subprocess, tempfile, time, urllib.request, winreg
from ctypes import wintypes as wt
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# The current release; Setup from its makers, whose update service states the same file (SHA-1 62a2e7af…).
NVDA = {'version': '2026.3.3', 'sha256': '30825468ff67afa161c7be0ba28560faa5a93a16a99f7e374a0f966612aeeb8e',
        'urls': ['https://download.nvaccess.org/releases/2026.3.3/nvda_2026.3.3.exe', 'https://github.com/nvaccess/nvda/releases/download/release-2026.3.3/nvda_2026.3.3.exe']}
NVDA_SETTINGS = '''[general]
	language = he
	saveConfigurationOnExit = False
	askToExit = False
	playStartAndExitSounds = False
	showWelcomeDialogAtStartup = False
[update]
	autoCheck = False
	askedAllowUsageStats = True
	allowUsageStats = False
[speech]
	synth = silence
'''
APPS = ['org.billthefarmer.editor', 'net.gsantner.markor']
user = ctypes.WinDLL('user32', use_last_error=True)
user.GetForegroundWindow.restype = wt.HWND
KEYS = {'tab': 0x09, 'enter': 0x0D, 'shift': 0x10, 'ctrl': 0x11, 'alt': 0x12, 'esc': 0x1B, 'space': 0x20, 'left': 0x25, 'up': 0x26, 'right': 0x27, 'down': 0x28,
        'insert': 0x2D, 'delete': 0x2E, 'menu': 0x5D, 'comma': 0xBC, 'f24': 0x87}
EXTENDED = {'left', 'up', 'right', 'down', 'insert', 'delete', 'menu'}


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'scripts' / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


apps_run = load('app_windows_run', 'app-windows-run.py')


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def one(key, up):
    code = KEYS.get(key) or ord(key.upper())
    user.keybd_event(code, user.MapVirtualKeyW(code, 0), (1 if key in EXTENDED else 0) | (2 if up else 0), 0)


def press(chord):
    keys = chord.split('+')
    for key in keys:
        one(key, False)
        time.sleep(0.02)
    for key in reversed(keys):
        one(key, True)
        time.sleep(0.02)


class KeyInput(ctypes.Structure):
    _fields_ = [('vk', wt.WORD), ('scan', wt.WORD), ('flags', wt.DWORD), ('time', wt.DWORD), ('extra', ctypes.c_size_t), ('pad', ctypes.c_ubyte * 8)]


class Input(ctypes.Structure):
    _fields_ = [('type', wt.DWORD), ('key', KeyInput)]


def write(text):
    for letter in text:
        for up in (0, 2):
            data = Input(1, KeyInput(0, ord(letter), 4 | up, 0, 0))
            require(user.SendInput(1, ctypes.byref(data), ctypes.sizeof(Input)) == 1, 'SendInput')
        time.sleep(0.03)


def plain(text):
    """Letters and digits only, so that marks of direction and kinds of quotes do not matter."""
    return ' '.join(re.sub(r'[^\w]+', ' ', text.lower()).split())


class Reader:
    """NVDA and what it said."""

    def __init__(self, folder, log):
        self.log, self.at, self.rest = log, 0, ''
        settings = folder / 'settings'
        settings.mkdir()
        (settings / 'nvda.ini').write_text(NVDA_SETTINGS, encoding='utf-8')
        setup, errors = folder / 'nvda.exe', []
        for url in NVDA['urls']:
            try:
                urllib.request.urlretrieve(url, setup)
                break
            except Exception as error:
                errors.append(str(error))
        require(setup.is_file() and hashlib.sha256(setup.read_bytes()).hexdigest() == NVDA['sha256'], 'NVDA is not the pinned file: %r' % errors)
        portable = folder / 'portable'
        made = subprocess.run([str(setup), '--create-portable-silent', '--portable-path=' + str(portable)], timeout=300).returncode
        self.exe = portable / 'nvda.exe'
        for _ in range(100):
            if self.exe.is_file() and made == 0:
                break
            time.sleep(1)
        require(self.exe.is_file(), 'NVDA was not unpacked: %r' % made)
        time.sleep(3)
        # 12: everything said and every key
        self.process = subprocess.Popen([str(self.exe), '--minimal', '--disable-addons', '--config-path=' + str(settings), '--log-file=' + str(log), '--log-level=12'])
        for _ in range(120):
            if log.is_file() and 'NVDA initialized' in log.read_text(encoding='utf-8', errors='replace'):
                break
            time.sleep(1)
        else:
            raise RuntimeError('NVDA did not start')
        self.heard()

    def heard(self):
        """What was said since the last question, one line for each time NVDA spoke."""
        with open(self.log, encoding='utf-8', errors='replace', newline='') as f:
            f.seek(self.at)
            text = self.rest + f.read()
            self.at = f.tell()
        whole, _, self.rest = text.rpartition('\n')
        said = []
        for line in whole.splitlines():
            if line.startswith('Speaking ['):
                line = re.sub(r'\w+Command\([^()]*\)', '', line)
                parts = [a or b for a, b in re.findall(r"'((?:[^'\\]|\\.)*)'|\"((?:[^\"\\]|\\.)*)\"", line)]
                parts = [p.replace('\\n', ' ').replace("\\'", "'").replace('\\xa0', ' ').strip() for p in parts]
                if any(parts):
                    said.append(', '.join(p for p in parts if p))
        return said

    def listen(self, words=(), seconds=6.0, quiet=0.7):
        """Until every word was heard and it is quiet, or the time is over."""
        said, end, last = [], time.time() + seconds, time.time()
        while time.time() < end:
            new = self.heard()
            if new:
                said += new
                last = time.time()
            have = plain(' '.join(said))
            if said and time.time() - last > quiet and all(plain(w) in have for w in words):
                break
            time.sleep(0.05)
        return said


def window_of(pid):
    found = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def each(window, _):
        owner = wt.DWORD()
        user.GetWindowThreadProcessId(window, ctypes.byref(owner))
        if owner.value == pid and user.IsWindowVisible(window):
            found.append(window)
        return True
    user.EnumWindows(each, 0)
    return found[0] if found else None


def in_front(pid):
    owner = wt.DWORD()
    user.GetWindowThreadProcessId(wt.HWND(user.GetForegroundWindow()), ctypes.byref(owner))
    return owner.value == pid


class Pass:
    def __init__(self, reader, out):
        self.reader, self.out, self.steps, self.pid = reader, out, [], 0

    def picture(self, name):
        from PIL import ImageGrab
        ImageGrab.grab(all_screens=True).save(self.out / (name + '.png'))

    def step(self, name, work):
        """work gives the lines heard; it raises when something that the pass asks for did not happen."""
        row = {'step': name, 'passed': False, 'heard': []}
        self.steps.append(row)
        self.now = row['heard']
        try:
            work()
            row['passed'] = True
        except Exception as error:
            row['error'] = '%s: %s' % (type(error).__name__, error)
            try:
                self.picture('failed-%02d' % len(self.steps))
            except Exception:
                pass
            # A window that the step left open is not the next step's.
            for _ in range(3):
                press('esc')
                time.sleep(0.3)
        print(('ok   ' if row['passed'] else 'FAIL ') + name + ('' if row['passed'] else ': ' + row['error']), flush=True)

    def expect(self, *words, seconds=6.0):
        said = self.reader.listen(words, seconds)
        self.now += said
        have = plain(' '.join(said))
        missing = [w for w in words if plain(w) not in have]
        require(not missing, 'not heard: %r; heard: %r' % (missing, said[-6:]))
        return said

    def key(self, chord, *words, seconds=6.0):
        self.reader.heard()
        self.now.append('<%s>' % chord)
        press(chord)
        return self.expect(*words, seconds=seconds) if words else self.quiet()

    def quiet(self, seconds=1.5):
        said = self.reader.listen((), seconds, 0.4)
        self.now += said
        return said

    def tab_to(self, *words, back=False, most=70):
        for _ in range(most):
            said = self.key('shift+tab' if back else 'tab')
            have = plain(' '.join(said))
            require(in_front(self.pid), 'Tab left the window')
            if all(plain(w) in have for w in words):
                return said
        raise RuntimeError('Tab did not come to %r' % (words,))

    def seen(self, field):
        """The text in a field is drawn in a colour that stands out from the field."""
        from PIL import ImageGrab
        script = ("Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes; $A = [System.Windows.Automation.AutomationElement]; "
                  "$p = New-Object System.Windows.Automation.PropertyCondition($A::ProcessIdProperty, %d); $i = New-Object System.Windows.Automation.PropertyCondition($A::AutomationIdProperty, '%s'); "
                  "$r = $A::RootElement.FindFirst('Children', $p).FindFirst('Descendants', $i).Current.BoundingRectangle; '{0} {1} {2} {3}' -f [int]$r.Left, [int]$r.Top, [int]$r.Right, [int]$r.Bottom") % (self.pid, field)
        at = subprocess.run(['powershell', '-NoProfile', '-Command', script], capture_output=True, text=True, timeout=60).stdout.split()
        require(len(at) == 4, 'no field ' + field)
        left, top, right, bottom = map(int, at)
        box = ImageGrab.grab((left + 8, top + 8, right - 8, bottom - 8), all_screens=True).convert('L')
        shades = box.histogram()
        ground = max(range(256), key=shades.__getitem__)
        ink = sum(n for shade, n in enumerate(shades) if abs(shade - ground) > 110)
        self.now.append('(%s: ground %d, %d points of ink)' % (field, ground, ink))
        require(ink > 60, 'the text in %s is not seen: ground %d, %d points stand out' % (field, ground, ink))

    def where(self, *words):
        """NVDA is asked what has the focus."""
        return self.key('insert+tab', *words)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--product', required=True, help='the folder with the one AndroDos-Setup-*.exe that people download')
    p.add_argument('--output', required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows', 'Windows required')
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=True)
    setups = list(Path(a.product).resolve().glob('AndroDos-Setup-*.exe'))
    require(len(setups) == 1, 'Expected one Setup: %r' % setups)
    version = re.search(r'Setup-(.+)-x64', setups[0].name).group(1)
    pinned = {row['id']: row for lock in ('app-matrix.lock.json', 'app-probes.lock.json')
              for row in json.loads((ROOT / 'art/framework' / lock).read_text(encoding='utf-8'))['apps']}
    work = Path(tempfile.mkdtemp(prefix='AndroDos-reader-'))
    files = {}
    for app in APPS:
        files[app] = work / pinned[app]['file']
        apps_run.fetch(pinned[app], files[app])
    result = {'passed': False, 'windows': platform.platform(), 'setup': {'file': setups[0].name, 'sha256': hashlib.sha256(setups[0].read_bytes()).hexdigest()},
              'reader': 'NVDA ' + NVDA['version'], 'steps': []}
    root = work / 'library'
    root.mkdir()
    (root / 'desktop-ui.json').write_text(json.dumps({'Language': 'he', 'FirstRunCompleted': True, 'AutoUpdatesEnabled': False, 'CompatibilityListEnabled': True,
                                                      'LastSeenVersion': version}), encoding='utf-8')
    (root / 'settings.json').write_text(json.dumps({'BlockAds': False}), encoding='utf-8')
    exe, reader, manager = Path(os.environ['LOCALAPPDATA']) / 'Programs/AndroDos/AndroDos.exe', None, None
    scale = r'Software\Microsoft\Accessibility'

    def start():
        process = subprocess.Popen([str(exe), '--root', str(root)])
        for _ in range(300):
            if window_of(process.pid):
                break
            time.sleep(0.2)
        window = window_of(process.pid)
        require(window, 'the manager has no window')
        for _ in range(20):
            if in_front(process.pid):
                break
            press('f24')  # Windows lets a program bring a window to the front only right after a key; F24 does nothing anywhere
            user.SetForegroundWindow(wt.HWND(window))
            time.sleep(0.2)
        require(in_front(process.pid), 'the window is not in front')
        return process

    try:
        code = subprocess.run([str(setups[0]), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'], timeout=900).returncode
        require(code == 0 and exe.is_file(), 'Setup failed: %r' % code)
        user.SetCursorPos(0, 0)
        reader = Reader(work, out / 'nvda.log')
        t = Pass(reader, out)
        result['steps'] = t.steps
        manager = start()
        t.pid = manager.pid

        t.step('1 opening', lambda: t.expect('אפליקציות', 'כפתור בחירה', 'מסומן', seconds=15))

        def install(file):
            t.key('ctrl+2')
            t.tab_to('בחר קובץ מהמחשב')
            t.key('enter')
            time.sleep(2)
            t.quiet()
            write(str(file))
            t.key('enter', 'חתימת ה־APK אומתה', seconds=60)
            t.tab_to('התקן אפליקציה לספרייה')
            t.key('enter', 'נוספה לספרייה', 'מצב', seconds=120)

        def first():
            t.key('ctrl+o')
            time.sleep(2)
            t.key('esc')
            install(files[APPS[0]])
        t.step('9 installing a file', first)
        t.step('9 installing another file', lambda: install(files[APPS[1]]))

        def tour():
            t.key('ctrl+1')
            stops, begin = [], None
            for _ in range(90):
                said = t.key('tab')
                require(in_front(manager.pid), 'Tab left the window')
                require(said, 'a stop where nothing is said, after %r' % stops[-1:])
                line = ' '.join(said)
                if line == begin:
                    break
                begin = begin or line
                stops.append(line)
                if len(stops) in (1, 9, 16, 22):
                    t.picture('focus-%02d' % len(stops))
            else:
                raise RuntimeError('Tab does not come back')
            result['tour'] = stops
            require(len(stops) > 12, 'only %d stops' % len(stops))
            whole, at = [plain(x) for x in stops], -1
            for word in ('חיפוש אפליקציות', 'מיון', 'תצוגת', 'פתח פרטים עבור'):
                found = next((i for i, x in enumerate(whole) if plain(word) in x and i > at), None)
                require(found is not None, 'the order: no %r after stop %d' % (word, at))
                at = found
            back = [' '.join(t.key('shift+tab')) for _ in range(3)]
            require(back[1] == stops[-1] or back[0] == stops[-1], 'Shift+Tab goes another way: %r, the last stop is %r' % (back, stops[-1]))
        t.step('2 Tab through the window and back', tour)

        def home():
            t.key('ctrl+1')

        def title():
            home()
            t.tab_to('פתח פרטים עבור', 'Editor')
        t.step("3 an app's name", title)

        def pin():
            home()
            t.tab_to('הצמד לראש הרשימה את', 'Editor')
            t.key('space', 'הוצמדה לראש הרשימה', seconds=8)
            t.where('Editor', 'לחוץ')
            t.key('space', 'ההצמדה של')
            t.where('הצמד לראש הרשימה את', 'Editor', 'לא לחוץ')
        t.step('4 pinning', pin)

        def mark():
            home()
            t.tab_to('סימון תאימות עבור', 'Editor')
            t.key('enter')
            require(t.key('down') and t.key('down'), 'a line of the menu says nothing')
            t.key('esc')
            t.where('סימון תאימות עבור', 'Editor')
        t.step('5 the mark menu', mark)

        def details():
            title()
            t.key('enter', 'חזרה לאפליקציות')
            for _ in range(5):
                require(t.key('tab'), 'a stop where nothing is said')
            t.picture('details')
            t.key('esc')
            t.where('פתח פרטים עבור', 'Editor')
        t.step('6 details and Esc', details)

        def remove():
            title()
            t.key('enter')
            t.tab_to('הסר מהספרייה')
            t.key('enter', 'להסיר את', 'ביטול')
            t.key('enter')
            t.where('הסר מהספרייה')
            t.key('esc')
            t.where('פתח פרטים עבור', 'Editor')
        t.step('7 removing, not confirmed', remove)

        def search():
            t.key('ctrl+f', 'חיפוש אפליקציות')
            t.reader.heard()
            write('אאא')
            t.expect('לא נמצאו אפליקציות', seconds=8)
            t.key('ctrl+a')
            t.key('delete')
        t.step('8 searching for what is not there', search)

        def sort():
            home()
            t.tab_to('מיון')
            t.key('enter')
            t.key('down')
            t.key('down')
            t.key('enter', 'הרשימה מסודרת לפי', seconds=8)
        t.step('14a the order', sort)

        def icons():
            home()
            t.tab_to('תצוגת')
            t.key('left')
            said = t.where()
            if plain('תצוגת סמלים') not in plain(' '.join(said)):
                t.key('right')
                t.where('תצוגת סמלים')
            t.key('space')
            t.tab_to('אפליקציות מותקנות סמלים', 'Markor')  # the newest is first
            t.picture('icons')
            t.key('left', 'Editor')
            t.key('right', 'Markor')
            t.key('left', 'Editor')
            require(t.key('menu'), 'the menu says nothing')
            require(t.key('down'), 'a line of the menu says nothing')
            t.key('esc')
            t.where('Editor')
            t.key('ctrl+1')
            t.tab_to('תצוגת סמלים')
            t.key('right')
            t.where('תצוגת כרטיסים')
            t.key('space')
        t.step('14b the icons', icons)

        def store():
            t.key('ctrl+4')
            t.tab_to('פתח את החנות')
            t.key('enter', 'מומלצות', seconds=300)
            t.key('ctrl+4')
            t.tab_to('חיפוש אפליקציות בחנות')
            write('Aegis')
            time.sleep(2)
            t.quiet()
            t.tab_to('התקנה', 'Aegis')
            t.key('enter')
            t.quiet()
            t.picture('store-question')
            if plain('התקנה') not in plain(' '.join(t.where())):
                t.tab_to('התקן', most=10)
            t.key('enter')
            said = t.expect('הותקנה', seconds=300)
            result['store_progress'] = said
        t.step('10 installing from the store', store)

        def settings():
            t.key('ctrl+comma')
            t.where('הגדרות')
            field = ' '.join(t.tab_to('נתיב תיקיית מנוע'))
            require('AndroDos Engine' in field and plain('טרם נבחרה') not in plain(field), 'the folder is chosen, and is said to be: ' + field)
            t.tab_to('ציור תוכנה')
            t.key('space')
            t.where('ציור תוכנה', 'מסומן')
        t.step('11 settings, graphics', settings)

        def theme():
            t.key('ctrl+comma')
            t.tab_to('כהה')
            t.key('space')
            t.where('כהה')
            t.picture('dark')
        t.step('11 settings, theme', theme)

        def statement():
            t.key('ctrl+1')
            t.tab_to('הצהרת נגישות')
            t.key('enter', 'הצהרת נגישות')
            t.key('down')
            t.key('down')
            t.picture('statement')
            t.key('esc')
            t.where('הצהרת נגישות')
        t.step('12 the accessibility statement', statement)

        def report():
            t.key('ctrl+1')
            t.key('ctrl+r', 'דיווח תקלה')
            t.where('אפליקציה לדיווח', 'Aegis')  # by name
            t.key('down', 'Editor')
            t.key('up', 'Aegis')
            said = [' '.join(t.where())] + [' '.join(t.key('tab')) for _ in range(9)]
            t.picture('report')
            require(all(said), 'a stop where nothing is said: %r' % said)
            require(sum('תיבת סימון' in x for x in said) >= 1, 'no check box heard: %r' % said)
            t.key('esc')
        t.step('13 the report window', report)

        # For the eyes: the pictures are looked at by whoever releases.
        def contrast():
            show_contrast(True)
            time.sleep(4)
            t.key('ctrl+f')
            write('Editor')
            time.sleep(1)
            t.seen('AppsSearchBox')
            t.picture('contrast-search')
            t.key('ctrl+a')
            t.key('delete')
            t.key('ctrl+comma')
            t.seen('EnginePathBox')
            for name, key in (('apps', 'ctrl+1'), ('store', 'ctrl+4'), ('settings', 'ctrl+comma')):
                t.key(key)
                t.key('tab')
                t.picture('contrast-' + name)
            t.key('ctrl+r')
            t.picture('contrast-report')
            t.key('esc')
        def contrast_first():
            nonlocal manager
            manager.terminate()
            manager.wait(30)
            manager = start()
            t.pid = manager.pid
            time.sleep(3)
            t.key('ctrl+comma')
            t.seen('EnginePathBox')
            t.picture('contrast-started')
        try:
            t.step('15 high contrast, turned on while AndroDos is open', contrast)
            t.step('15 high contrast, before AndroDos opens', contrast_first)
        finally:
            show_contrast(False)
            time.sleep(3)

        def large():
            nonlocal manager
            manager.terminate()
            manager.wait(30)
            with winreg.CreateKey(winreg.HKEY_CURRENT_USER, scale) as key:
                winreg.SetValueEx(key, 'TextScaleFactor', 0, winreg.REG_DWORD, 200)
            manager = start()
            t.pid = manager.pid
            time.sleep(3)
            for name, key in (('apps', 'ctrl+1'), ('store', 'ctrl+4'), ('settings', 'ctrl+comma'), ('install', 'ctrl+2')):
                t.key(key)
                t.key('tab')
                t.picture('large-' + name)
            t.key('ctrl+r')
            t.picture('large-report')
            t.key('esc')
        try:
            t.step('16 text of 200%', large)
        finally:
            with winreg.CreateKey(winreg.HKEY_CURRENT_USER, scale) as key:
                winreg.SetValueEx(key, 'TextScaleFactor', 0, winreg.REG_DWORD, 100)
        inside = [x for s in t.steps for x in s['heard'] if re.search(r'\w \{ \w+ = ', x)]
        require(not inside, 'NVDA reads the inside of the program: %r' % inside[:2])
        result['passed'] = all(s['passed'] for s in t.steps)
    finally:
        for process in (manager, reader and reader.process):
            if process and process.poll() is None:
                process.kill()
        (out / 'report.json').write_text(json.dumps(result, indent=1, ensure_ascii=False) + '\n', encoding='utf-8')
        shutil.rmtree(work, ignore_errors=True)
    require(result['passed'], 'Not as the pass asks: ' + ', '.join(s['step'] for s in result['steps'] if not s['passed']))


class HighContrast(ctypes.Structure):
    _fields_ = [('size', wt.UINT), ('flags', wt.DWORD), ('scheme', wt.LPWSTR)]


def show_contrast(on):
    state = HighContrast(ctypes.sizeof(HighContrast), 0, None)
    require(user.SystemParametersInfoW(0x42, state.size, ctypes.byref(state), 0), 'SPI_GETHIGHCONTRAST')
    state.flags = state.flags | 1 if on else state.flags & ~1
    require(user.SystemParametersInfoW(0x43, state.size, ctypes.byref(state), 3), 'SPI_SETHIGHCONTRAST')


if __name__ == '__main__':
    main()
