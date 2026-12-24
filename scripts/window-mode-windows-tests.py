"""Window modes of a run-app app (art/framework/WINDOW-HOST.md "Window
modes"), with the window fixture (samples/art-window, scripts/window-fixture.py),
driven from outside as a user does. The window is read with GetClientRect,
GetWindowRect and the window's monitor (GetDpiForMonitor, GetMonitorInfo);
what the app sees is the Configuration the fixture writes after each layout
(files/window.txt: orientation, screenWidthDp, screenHeightDp,
smallestScreenWidthDp, densityDpi, its view's size).

Sizes are dp: pixels = dp x DPI / 96 (rounded), the display density's
formula (density 160 x DPI / 96), kept inside the monitor's work area with
the window's frame (AdjustWindowRectExForDpi); the app's dp are its window's
pixels / (density / 160). The runner's display is first raised to its
largest resolution (this session only, restored after) so the modes' sizes
fit; where they still do not, the clamped size is required and recorded.

Runs, each requiring the engine's proof (AppContainer, the app ran and
closed) and no engine fault:
- phone (unlocked app, --window phone): the client area is 412x915 dp,
  centred inside the work area; the app sees portrait with screenWidthDp,
  screenHeightDp and smallestScreenWidthDp of that window. Then the window
  is moved and resized from outside (SetWindowPos), the app must see the new
  size, and after the window is closed the engine must keep the placement
  (DATA_ROOT/APP_ID/window-placement.txt, mode phone);
- restore (the same app and data, --window phone): the window opens at the
  size and position given in the run before, the app sees it, the engine
  says restored=1;
- tablet (the same app and data, --window tablet): the phone placement is
  not used (another mode); 1280x800 dp, landscape;
- auto-portrait (portrait-locked app, --window auto): the engine picks phone
  (reason portrait-locked), 412x915 dp, portrait;
- auto-free (unlocked app, --window auto): a phone too (reason default);
- auto-landscape (landscape-locked app, --window auto): the phone on its
  side, 915x412 dp, landscape;
- regular (unlocked app, --window regular): 1280x800 dp at full size as
  before modes, landscape;
- fullscreen (unlocked app, --window fullscreen): a borderless window over
  the whole monitor; the app sees the monitor's size;
- resize and resize-gpu (the fixture with a surface of its own, --window
  phone; GDI, then ANDRODOS_GPU=warp): the window is maximised and restored
  while the app is late with its pictures for the new size. Every picture of
  the window in that time has its square square (one factor for width and
  height), and after it the square has the new size's exact one. Pictures count
  from 100 ms after the change: before the window's first present at a new size
  the desktop itself may stretch the last one (WINDOW-HOST.md).
"""
import argparse, ctypes, importlib.util, json, os, platform, re, shutil, struct, subprocess, tempfile, threading, time
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('framework_windows_tests', ROOT / 'scripts/framework-windows-tests.py')
tests = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tests)
spec = importlib.util.spec_from_file_location('fidelity_windows_tests', ROOT / 'scripts/fidelity-windows-tests.py')
fidelity = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fidelity)
spec = importlib.util.spec_from_file_location('app_windows_run', ROOT / 'scripts/app-windows-run.py')
app_run = importlib.util.module_from_spec(spec)
spec.loader.exec_module(app_run)
require, sha = tests.require, tests.sha

PHONE, TABLET, REGULAR = (412, 915), (1280, 800), (1280, 800)
WS_OVERLAPPEDWINDOW, WS_POPUP, WS_CAPTION = 0x00CF0000, 0x80000000, 0x00C00000
FAULTS = re.compile(r'c0000374|ANDRODOS_(ENGINE_FAULT|ART_CRASH|ENGINE_CRASH)', re.I)
MODE_LINE = re.compile(r'ANDRODOS_WINDOW_MODE requested=(?P<requested>\w+) mode=(?P<mode>\w+) reason=(?P<reason>[\w-]+) '
                       r'size=(?P<width>\d+)x(?P<height>\d+) windows_dpi=(?P<dpi>\d+) restored=(?P<restored>[01]) clamped=(?P<clamped>[01])')
PLACEMENT = re.compile(r'^androdos-window-placement 1 mode=(?P<mode>\w+) x=(?P<x>-?\d+) y=(?P<y>-?\d+) width=(?P<width>\d+) '
                       r'height=(?P<height>\d+) dpi=(?P<dpi>\d+)\n$')

user = ctypes.WinDLL('user32', use_last_error=True)
user.MonitorFromWindow.restype = ctypes.c_void_p
user.MonitorFromWindow.argtypes = [wintypes.HWND, wintypes.DWORD]
user.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user.GetWindowLongW.argtypes = [wintypes.HWND, ctypes.c_int]
user.SetWindowPos.argtypes = [wintypes.HWND, wintypes.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wintypes.UINT]
user.AdjustWindowRectExForDpi.argtypes = [ctypes.POINTER(wintypes.RECT), wintypes.DWORD, wintypes.BOOL, wintypes.DWORD, wintypes.UINT]
user.IsWindow.argtypes = [wintypes.HWND]
user.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]


class MONITORINFO(ctypes.Structure):
    _fields_ = [('size', wintypes.DWORD), ('monitor', wintypes.RECT), ('work', wintypes.RECT), ('flags', wintypes.DWORD)]


user.GetMonitorInfoW.argtypes = [ctypes.c_void_p, ctypes.POINTER(MONITORINFO)]


def rect(r):
    return [r.left, r.top, r.right, r.bottom]


def window_rect(h):
    r = wintypes.RECT()
    require(user.GetWindowRect(h, ctypes.byref(r)), 'GetWindowRect')
    return rect(r)


def monitor(h):
    info = MONITORINFO()
    info.size = ctypes.sizeof(info)
    require(user.GetMonitorInfoW(ctypes.c_void_p(user.MonitorFromWindow(h, 2)), ctypes.byref(info)), 'GetMonitorInfo')
    return {'monitor': rect(info.monitor), 'work': rect(info.work)}


def frame(dpi, style=WS_OVERLAPPEDWINDOW):
    """The frame a client area gets with this style at this DPI (width, height, left, top)."""
    r = wintypes.RECT(0, 0, 0, 0)
    require(user.AdjustWindowRectExForDpi(ctypes.byref(r), style, False, 0, dpi), 'AdjustWindowRectExForDpi')
    return r.right - r.left, r.bottom - r.top, -r.left, -r.top


def pixels(dp, dpi):
    return (dp * dpi + 48) // 96


def expected_client(dp, dpi, work, clamp):
    """The engine's size for a mode: dp x DPI / 96, kept inside the work area with the frame."""
    width, height = pixels(dp[0], dpi), pixels(dp[1], dpi)
    clamped = False
    if clamp:
        fw, fh, _, _ = frame(dpi)
        most = (max(1, work[2] - work[0] - fw), max(1, work[3] - work[1] - fh))
        clamped = width > most[0] or height > most[1]
        width, height = min(width, most[0]), min(height, most[1])
    return [width, height], clamped


def f32(value):
    return struct.unpack('f', struct.pack('f', value))[0]


def app_dp(px, density):
    """What the engine gives the app: (int) (pixels / (density / 160f)), in Java's float."""
    return int(f32(px / f32(density / 160)))


def read_report(path):
    if not path.is_file():
        return None
    rows = {}
    for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
        if '=' in line:
            key, value = line.split('=', 1)
            rows[key] = value
    return rows if rows.get('end') == '1' else None


def wait_report(path, client, density, timeout):
    """The app's report for a window of `client` pixels (the latest one seen if none matches in time)."""
    want = {'screen_width_dp': str(app_dp(client[0], density)), 'screen_height_dp': str(app_dp(client[1], density))}
    end, report = time.time() + timeout, None
    while time.time() < end:
        report = read_report(path) or report
        if report and all(report.get(k) == v for k, v in want.items()):
            return report
        time.sleep(0.5)
    return report


class Engine:
    """One run-app process with a window mode, its stderr read as it comes."""
    def __init__(self, engine, runtime, apk, framework, root, app_id, mode, gpu=None):
        env = dict(os.environ)
        for variable in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST'):
            env.pop(variable, None)
        if gpu:
            env['ANDRODOS_GPU'] = gpu
        self.lines, self.stdout = [], ''
        self.proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(apk), str(framework), sha(framework), str(root), app_id,
                                      '--window', mode], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8',
                                     errors='replace', env=env)
        self.readers = [threading.Thread(target=self.read_errors, daemon=True), threading.Thread(target=self.read_output, daemon=True)]
        for reader in self.readers:
            reader.start()

    def read_errors(self):
        for line in self.proc.stderr:
            self.lines.append(line.rstrip('\n'))

    def read_output(self):
        self.stdout = self.proc.stdout.read()

    def finish(self):
        if self.proc.poll() is None:
            self.proc.kill()
        self.proc.wait()
        for reader in self.readers:
            reader.join(30)
        return '\n'.join(self.lines)


SQUARE = re.compile(r'ANDRODOS_WINDOW_FIT=(\d+)x(\d+) in (\d+)x(\d+) at=(\d+),(\d+) size=(\d+)x(\d+) by=(gpu|gdi)')
RESIZED = re.compile(r'ANDRODOS_WINDOW_RESIZED=(\d+)x(\d+) from=(\d+)x(\d+) frame=(\d+)x(\d+) ms=(\d+) held=([01]) by=(\w+)')


def square(bmp):
    """The resize fixture's square (blue, with a green one in it) in a capture: its
    width and height through the middle of the window, and the window's size."""
    width, height = struct.unpack_from('<ii', bmp, 18)
    stride = (width * 3 + 3) & ~3

    def inside(x, y):
        b, g, r = bmp[54 + y * stride + x * 3:54 + y * stride + x * 3 + 3]
        return max(b, g) > 127 and r < 128
    x, y = width // 2, height // 2
    if not inside(x, y):
        return [0, 0, width, height]
    left, right, low, high = x, x, y, y
    while left > 0 and inside(left - 1, y):
        left -= 1
    while right < width - 1 and inside(right + 1, y):
        right += 1
    while low > 0 and inside(x, low - 1):
        low -= 1
    while high < height - 1 and inside(x, high + 1):
        high += 1
    return [right - left + 1, high - low + 1, width, height]


def exact(seen):
    side = min(seen[2], seen[3]) // 2
    return abs(seen[0] - side) <= 1 and abs(seen[1] - side) <= 1


def even(seen):
    """One factor for both directions, to a pixel at each edge."""
    return seen[0] > 0 and abs(seen[0] - seen[1]) <= max(3, max(seen[:2]) // 50)


def resize(c):
    """Maximised and restored while the app is late."""
    h, need, ui, gpu = c['h'], c['need'], c['ui'], c['gpu']

    def look():
        return square(ui.capture(h, composed=gpu))

    def settle(seconds):
        end = time.time() + seconds
        seen = look()
        while not exact(seen) and time.time() < end:
            time.sleep(0.2)
            seen = look()
        return seen
    c['record']['steps'] = steps = []
    first = settle(60)
    if not need(exact(first), 'the first picture: %r' % first):
        return
    before, caught = first, 0
    for what, command in (('maximised', 3), ('restored', 9)):
        asked = time.time()
        user.ShowWindow(h, command)
        returned, pictures = time.time(), []
        while time.time() - returned < 2:
            time.sleep(0.1 if not pictures else 0.02)
            at = round(time.time() - returned, 3)
            pictures.append([at] + look())
            if len(pictures) > 5 and exact(pictures[-1][1:]) and at > 1:
                break
        last = settle(20)
        steps.append({'step': what, 'call_seconds': round(returned - asked, 3), 'pictures': pictures, 'last': last})
        need(last[2:] != before[2:], '%s: the window kept its size %r' % (what, last[2:]))
        stretched = [p for p in pictures if not even(p[1:])]
        need(not stretched, '%s: a stretched picture (seconds, square, window): %r' % (what, stretched[:4]))
        need(exact(last), '%s: the picture for the new size: %r' % (what, last))
        caught += sum(1 for p in pictures if not exact(p[1:]))
        before = last
    need(before[2:] == first[2:], 'restored to %r, it was %r' % (before[2:], first[2:]))
    c['record']['old_pictures_seen'] = caught
    need(caught > 0, 'no picture was caught between the sizes: %r' % steps)


def check_resize(record, stderr, failures):
    """What the engine says it did (its log, after the run)."""
    fits = [list(map(int, m.groups()[:8])) + [m.group(9)] for m in SQUARE.finditer(stderr)]
    changes = [m.groups() for m in RESIZED.finditer(stderr)]
    record.update({'fits': fits, 'changes': changes})
    by = 'gpu' if record['run'].endswith('gpu') else 'gdi'
    if not any(f[8] == by for f in fits):
        failures.append('%s: no picture was fitted by %s: %r' % (record['run'], by, fits))
    if any(abs(f[6] * f[1] - f[7] * f[0]) > max(f[0], f[1]) for f in fits):
        failures.append('%s: a fit with two factors: %r' % (record['run'], fits))
    if len(changes) < 2 or any(int(c[6]) > 2500 for c in changes):
        failures.append('%s: the changes of size %r' % (record['run'], changes))


def run(name, engine, runtime, fixture, framework, out, ui, failures, app, mode, root, fresh, check):
    """One run of `app` (portrait, landscape or free) in `mode` over the data in `root`; `check(context)` adds the run's checks."""
    gpu = 'warp' if name.endswith('-gpu') else None
    row = fixture['apps'][app]
    app_id = row['package']
    profile = 'AndroDos.App.' + app_id
    if fresh:
        shutil.rmtree(root, ignore_errors=True)
        tests.delete_app_profile(profile)
    files = root / app_id / 'first/user/0' / app_id / 'files'
    (files / 'window.txt').unlink(missing_ok=True)
    record = {'run': name, 'app': app_id, 'mode': mode}

    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
        return ok
    process = Engine(engine, runtime, Path(fixture['dir']) / row['file'], framework, root, app_id, mode, gpu)
    try:
        h = ui.window(420)
        require(h, name + ': no app window')
        time.sleep(2)
        dpi = tests.window_monitor_dpi(h)
        density = tests.android_density(dpi)
        context = {'h': h, 'dpi': dpi, 'density': density, 'monitor': monitor(h), 'files': files, 'root': root, 'app_id': app_id,
                   'process': process, 'need': need, 'record': record, 'ui': ui, 'gpu': bool(gpu)}
        record.update({'monitor_dpi': dpi, 'density': density, 'monitor': context['monitor']})
        check(context)
        try:
            (out / (name + '.bmp')).write_bytes(ui.capture(ui.window(5) or h, composed=bool(gpu)))
        except Exception as error:
            record['capture'] = str(error)
        if process.proc.poll() is None:
            ui.close(ui.window(5) or h)
        process.proc.wait(timeout=180)
    except Exception as error:
        record['error'] = '%s: %s' % (type(error).__name__, error)
        failures.append('%s: %s' % (name, record['error']))
    finally:
        stderr = process.finish()
    (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
    record['exit'] = process.proc.returncode
    try:
        record['proof'] = json.loads(process.stdout or 'null')
    except ValueError:
        record['proof'] = None
    proof = record['proof'] or {}
    need(record['exit'] == 0 and proof.get('passed') is True and proof.get('app_ran_and_closed') is True,
         'run failed: exit %r proof %r' % (record['exit'], proof.get('passed')))
    need(proof.get('appcontainer') == 1 and proof.get('profile') == profile and proof.get('window_mode') == mode,
         'proof %r' % {k: proof.get(k) for k in ('appcontainer', 'profile', 'window_mode')})
    faults = [l[:200] for l in stderr.splitlines() if FAULTS.search(l)][:5]
    need(not faults, 'faults in the log: %r' % faults)
    modes = [m.groupdict() for m in MODE_LINE.finditer(stderr)]
    record['mode_line'] = modes[0] if modes else None
    need(len(modes) == 1, 'expected one ANDRODOS_WINDOW_MODE line, got %r' % modes)
    record['placement_lines'] = [l[l.index('ANDRODOS_WINDOW_PLACEMENT'):] for l in stderr.splitlines() if 'ANDRODOS_WINDOW_PLACEMENT' in l]
    if name.startswith('resize'):
        check_resize(record, stderr, failures)
    placement = root / app_id / 'window-placement.txt'
    record['placement_file'] = placement.read_text(encoding='utf-8') if placement.is_file() else None
    return record


def require_window(c, dp, clamp, portrait, what):
    """The client area against the mode's size at the monitor's DPI, and what the app sees."""
    need, record, h = c['need'], c['record'], c['h']
    client = list(c['ui'].size(h))
    expected, clamped = expected_client(dp, c['dpi'], c['monitor']['work'], clamp)
    record.update({'client': client, 'expected_client': expected, 'clamped': clamped, 'window_rect': window_rect(h)})
    need(client == expected, '%s: client area %r, expected %r (%r dp at %d DPI%s)' % (what, client, expected, list(dp), c['dpi'],
                                                                                     ', clamped to the work area' if clamped else ''))
    if clamp:
        outer, work = record['window_rect'], c['monitor']['work']
        need(outer[0] >= work[0] and outer[1] >= work[1] and outer[2] <= work[2] and outer[3] <= work[3],
             '%s: window %r outside the work area %r' % (what, outer, work))
    report = wait_report(c['files'] / 'window.txt', client, c['density'], 120)
    record['app'] = report
    require_app(c, report, client, portrait, what)
    return client


def require_app(c, report, client, portrait, what):
    need, density = c['need'], c['density']
    if not need(report is not None, '%s: the app wrote no window report' % what):
        return
    width_dp, height_dp = app_dp(client[0], density), app_dp(client[1], density)
    # (Its view's size and display metrics are recorded: system bar insets, if any, are the window manager's.)
    want = {'orientation': '1' if portrait else '2', 'screen_width_dp': str(width_dp), 'screen_height_dp': str(height_dp),
            'smallest_screen_width_dp': str(min(width_dp, height_dp)), 'density_dpi': str(density)}
    wrong = {k: (report.get(k), v) for k, v in want.items() if report.get(k) != v}
    need(not wrong, '%s: the app\'s Configuration differs (seen, expected): %r' % (what, wrong))


def require_mode(c, requested, mode, reason, restored):
    # The engine's line is in its log after the run; checked by the caller from record['mode_line'].
    c['record']['expected_mode_line'] = {'requested': requested, 'mode': mode, 'reason': reason, 'restored': restored}


def check_mode_line(record, failures):
    line, want = record.get('mode_line'), record.get('expected_mode_line')
    if not want:
        return
    if not line or any(line[k] != v for k, v in want.items()):
        failures.append('%s: engine window mode line %r, expected %r' % (record['run'], line, want))
    elif record.get('client') and [int(line['width']), int(line['height'])] != record['client']:
        failures.append('%s: engine size %sx%s, the window %r' % (record['run'], line['width'], line['height'], record['client']))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'angle', 'output']:
        p.add_argument('--' + n, required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ['amd64', 'x86_64'], 'Actual Windows x64 required')
    # Per-monitor aware (v2), as the engine's windows: sizes and DPIs as they are.
    user.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
    engine = Path(a.engine).resolve()
    native = Path(a.native_build).resolve()
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    framework_dir = Path(a.framework).resolve()
    manifest = json.loads((framework_dir / 'report.json').read_text())
    framework = framework_dir / manifest['output']['file']
    require(sha(framework) == manifest['output']['sha256'], 'Changed Framework candidate')
    resources = Path(a.resource_fixture).resolve()
    resource_report = json.loads((resources / 'report.json').read_text())
    font_apk = resources / 'resource-fixture.apk'
    require(resource_report['official_apk_v2_verified'] and resource_report['apk']['sha256'] == sha(font_apk), 'Changed signed resource APK')
    window_dir = resources / 'window'
    fixture = json.loads((window_dir / 'report.json').read_text())
    require(fixture['official_apk_v2_verified'], 'Unverified window fixture')
    for row in fixture['apps'].values():
        require(sha(window_dir / row['file']) == row['sha256'], 'Changed signed window fixture APK: ' + row['file'])
    fixture['dir'] = str(window_dir)
    system = native / 'runtime/system'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'primary_dpi': fidelity.primary_dpi(), 'fixture': {k: {'package': v['package'], 'sha256': v['sha256'],
              'manifest_screen_orientation': v.get('manifest_screen_orientation')} for k, v in fixture['apps'].items()}, 'runs': [], 'failures': []}

    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    ui = tests.ProductRunUser()
    scale = fidelity.DisplayScale()
    base = Path(tempfile.gettempdir()) / 'AndroDos window modes שלום'
    shutil.rmtree(base, ignore_errors=True)
    failures = result['failures']
    try:
        # The modes' sizes should fit: the runner's largest resolution for this session.
        result['resolution'] = scale.raise_resolution()
        time.sleep(3)
        shutil.rmtree(system, ignore_errors=True)
        tests.stage_system_fonts(system, font_apk)
        tests.stage_system_bionic(system, Path(a.bionic).resolve())
        moved = {}

        def phone(c):
            require_mode(c, 'phone', 'phone', 'chosen', '0')
            client = require_window(c, PHONE, True, True, 'phone')
            work, outer = c['monitor']['work'], c['record']['window_rect']
            fw, fh, _, _ = frame(c['dpi'])
            # A new phone window is centred in the work area.
            centre = (work[0] + (work[2] - work[0] - client[0] - fw) // 2, work[1] + (work[3] - work[1] - client[1] - fh) // 2)
            c['need']((outer[0], outer[1]) == centre, 'phone: window at %r, expected centred at %r' % (outer[:2], centre))
            # The user's size and position, given from outside (another program's SetWindowPos).
            target = [min(pixels(360, c['dpi']), client[0]), min(pixels(640, c['dpi']), client[1])]
            at = (work[0] + 37, work[1] + 23)
            require(user.SetWindowPos(c['h'], None, at[0], at[1], target[0] + fw, target[1] + fh, 0x0014), 'SetWindowPos')  # NOZORDER|NOACTIVATE
            time.sleep(2)
            resized = list(c['ui'].size(c['h']))
            moved.update({'client': resized, 'outer': window_rect(c['h']), 'dpi': c['dpi']})
            c['record']['moved'] = dict(moved, requested=target, at=list(at))
            c['need'](resized == target and moved['outer'][:2] == list(at), 'phone: the window took %r at %r, asked %r at %r'
                      % (resized, moved['outer'][:2], target, list(at)))
            # The app sees the new size through IWindow.resized and relayout.
            report = wait_report(c['files'] / 'window.txt', resized, c['density'], 60)
            c['record']['app_after_resize'] = report
            require_app(c, report, resized, resized[0] < resized[1], 'phone after the resize')

        def restore(c):
            require_mode(c, 'phone', 'phone', 'chosen', '1')
            client = list(c['ui'].size(c['h']))
            outer = window_rect(c['h'])
            c['record'].update({'client': client, 'window_rect': outer})
            c['need'](client == moved.get('client') and outer[:2] == moved.get('outer', [None, None])[:2],
                      'restore: client %r at %r, expected the size and position given before %r at %r'
                      % (client, outer[:2], moved.get('client'), moved.get('outer', [None, None])[:2]))
            report = wait_report(c['files'] / 'window.txt', client, c['density'], 120)
            c['record']['app'] = report
            require_app(c, report, client, client[0] < client[1], 'restore')

        def tablet(c):
            require_mode(c, 'tablet', 'tablet', 'chosen', '0')
            require_window(c, TABLET, True, False, 'tablet')

        def auto_portrait(c):
            require_mode(c, 'auto', 'phone', 'portrait-locked', '0')
            require_window(c, PHONE, True, True, 'auto-portrait')
            report = c['record'].get('app') or {}
            c['need'](report.get('requested_orientation') == report.get('portrait_constant') == '1',
                      'auto-portrait: the activity\'s requested orientation %r' % report.get('requested_orientation'))

        def auto_free(c):
            require_mode(c, 'auto', 'phone', 'default', '0')
            require_window(c, PHONE, True, True, 'auto-free')

        def auto_landscape(c):
            require_mode(c, 'auto', 'landscape', 'landscape-locked', '0')
            require_window(c, PHONE[::-1], True, False, 'auto-landscape')

        def regular(c):
            require_mode(c, 'regular', 'regular', 'chosen', '0')
            require_window(c, REGULAR, False, False, 'regular')

        def fullscreen(c):
            require_mode(c, 'fullscreen', 'fullscreen', 'chosen', '0')
            screen = c['monitor']['monitor']
            client = list(c['ui'].size(c['h']))
            outer = window_rect(c['h'])
            style = user.GetWindowLongW(c['h'], -16) & 0xFFFFFFFF
            c['record'].update({'client': client, 'window_rect': outer, 'style': hex(style)})
            c['need'](outer == screen and client == [screen[2] - screen[0], screen[3] - screen[1]],
                      'fullscreen: window %r client %r, expected the monitor %r' % (outer, client, screen))
            c['need'](style & WS_POPUP and not style & WS_CAPTION, 'fullscreen: style %s has a frame' % hex(style))
            report = wait_report(c['files'] / 'window.txt', client, c['density'], 120)
            c['record']['app'] = report
            require_app(c, report, client, client[0] < client[1], 'fullscreen')

        plan = [('phone', 'free', 'phone', base / 'free', True, phone),
                ('restore', 'free', 'phone', base / 'free', False, restore),
                ('tablet', 'free', 'tablet', base / 'free', False, tablet),
                ('auto-portrait', 'portrait', 'auto', base / 'portrait', True, auto_portrait),
                ('auto-free', 'free', 'auto', base / 'free-auto', True, auto_free),
                ('auto-landscape', 'landscape', 'auto', base / 'landscape', True, auto_landscape),
                ('regular', 'free', 'regular', base / 'free-regular', True, regular),
                ('fullscreen', 'free', 'fullscreen', base / 'free-fullscreen', True, fullscreen),
                ('resize', 'surface', 'phone', base / 'surface', True, resize),
                ('resize-gpu', 'surface', 'phone', base / 'surface', False, resize)]
        for name, app, mode, root, fresh, check in plan:
            if name == 'resize':  # the app draws with OpenGL; the runs before go without
                result['angle'] = app_run.stage_angle(Path(a.angle).resolve(), native / 'runtime')
            record = run(name, engine, native / 'runtime', fixture, framework, out, ui, failures, app, mode, root, fresh, check)
            check_mode_line(record, failures)
            placement = PLACEMENT.match(record.get('placement_file') or '')
            proof = record.get('proof') or {}
            if name == 'phone':
                # The engine kept what the user gave the window, for this mode.
                want = {'mode': 'phone', 'x': str(moved.get('outer', [0])[0]), 'y': str(moved.get('outer', [0, 0])[1]),
                        'width': str(moved.get('client', [0])[0]), 'height': str(moved.get('client', [0, 0])[1]), 'dpi': str(moved.get('dpi'))}
                if not placement or placement.groupdict() != want:
                    failures.append('phone: kept placement %r, expected %r' % (record.get('placement_file'), want))
                if proof.get('window_placement_saved') is not True or proof.get('window_placement_offered') is not False:
                    failures.append('phone: proof placement saved %r offered %r' % (proof.get('window_placement_saved'), proof.get('window_placement_offered')))
                result['kept_placement'] = record.get('placement_file')
            elif name in ('restore', 'tablet'):
                # Not moved this run: the kept phone placement stays as it was; offered only in phone mode.
                if record.get('placement_file') != result.get('kept_placement'):
                    failures.append('%s: the kept placement changed: %r' % (name, record.get('placement_file')))
                if proof.get('window_placement_offered') is not (name == 'restore') or proof.get('window_placement_saved') is not False:
                    failures.append('%s: proof placement offered %r saved %r' % (name, proof.get('window_placement_offered'), proof.get('window_placement_saved')))
            elif name.startswith('resize'):
                pass  # maximised and restored from outside: that is the user's placement
            elif record.get('placement_file') is not None or record.get('placement_lines'):
                failures.append('%s: a placement was kept for a window nobody moved: %r' % (name, record.get('placement_lines')))
            result['runs'].append(record)
            save()
            print(json.dumps({'run': name, 'failures': [f for f in failures if f.startswith(name + ':')]}, ensure_ascii=False), flush=True)
        result['passed'] = not failures and len(result['runs']) == len(plan)
    except Exception as error:
        failures.append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        for app in fixture['apps'].values():
            tests.delete_app_profile('AndroDos.App.' + app['package'])
        shutil.rmtree(base, ignore_errors=True)
        shutil.rmtree(system, ignore_errors=True)
        for library in ('libEGL.dll', 'libGLESv2.dll'):
            (native / 'runtime' / library).unlink(missing_ok=True)
        scale.restore_resolution()
        save()
    require(result['passed'], 'Window modes gate failed:\n' + '\n'.join(failures))


if __name__ == '__main__':
    main()
