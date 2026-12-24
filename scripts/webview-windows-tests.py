"""WebView on Windows (art/framework/WEBVIEW-HOST.md): the provider over
Microsoft Edge WebView2, loaded by the original WebViewFactory, inside the
app's AppContainer through run-app, driven from outside as a user does.

Runs of the signed WebView fixture (samples/art-webview), each a separate
run-app process:

- runtime-too-old (only on a host whose installed runtime is below the
  engine's minimum, the windows-2022 image): the app runs and ends cleanly,
  the engine admits no WebView2, and the one user line says to update.
  The runtime is then updated as a user's Windows would (Microsoft's
  Evergreen installer, signature checked) and the update is recorded.
- no-runtime: the same with the engine told that no runtime is installed
  (ANDRODOS_WEBVIEW_TEST=no-runtime, a test-only fault of the engine's
  detection).
- run 1 (no internetClient) and run 2 (internetClient) over one persistent
  profile and data directory: milestone 1's call log (FEATURE_WEBVIEW, the
  webviewupdate service, the provider package's code and resources, the
  library loader's natives, create(WebViewDelegate) reached through the
  original WebViewFactory), and milestone 2: the page from the app's assets
  with Hebrew text drawn in the activity's window (its pixels read back from
  the window), JavaScript to Java on the JavaBridge thread, Java to
  JavaScript, a click and Hebrew typed into an <input> through the window's
  input path, shouldInterceptRequest for file:///android_asset and content://,
  WebViewClient and WebChromeClient callbacks, the "; wv" user agent,
  X-Requested-With, back navigation, cookies and localStorage surviving the
  second run, example.com refused without internetClient and loaded with it,
  and the engine's job: widened to WebView2 only, every WebView2 process in
  the app's AppContainer, and (run 1, ANDRODOS_WEBVIEW_TEST=spawn-foreign) a
  child that is not WebView2, started from the app, killed by the engine.
- two runs, in Hebrew and in English, go back and forward over a page
  (WEBVIEW-HOST.md, "Back and Forward"): sideways wheel input of Windows
  itself over WebView2's own window (SendInput's MOUSEEVENTF_HWHEEL, in steps
  smaller than a wheel's notch, as a touchpad's), a page element that scrolls
  sideways and one that takes the wheel keep it, events a page makes do
  nothing, Escape after a click in the page, the mouse's side buttons, the
  title bar's Back button, and a page with JavaScript off. A touchpad itself
  is not in a CI machine.
"""
import argparse, ctypes, hashlib, importlib.util, json, os, platform, re, shutil, subprocess, tempfile, threading, time, urllib.error, urllib.parse, urllib.request, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('framework_windows_tests', ROOT / 'scripts/framework-windows-tests.py')
tests = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tests)
require, sha = tests.require, tests.sha

APP_ID = 'com.androdos.webviewfixture'
REDIRECTS = 'https://www.iana.org/domains/example'  # sends a browser elsewhere, since 24 December 2026 over http and back


def redirects(url):
    """The addresses that a page's server sends a browser to, one after the other, as this PC sees them now."""
    class Stay(urllib.request.HTTPRedirectHandler):
        def redirect_request(self, *_):
            return None

    way = []
    while len(way) < 6:
        try:
            urllib.request.build_opener(Stay).open(urllib.request.Request(url, method='HEAD', headers={'User-Agent': 'Mozilla/5.0'}), timeout=30)
            return way
        except urllib.error.HTTPError as error:
            if error.code not in (301, 302, 303, 307, 308):
                raise
            url = urllib.parse.urljoin(url, error.headers['Location'])
            way.append(url)
    raise RuntimeError('no end of redirects: %r' % way)
MINIMUM = (156, 0, 0, 0)
RUNTIME_GUID = '{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}'
BOOTSTRAPPER = 'https://go.microsoft.com/fwlink/p/?LinkId=2124703'
STANDALONE = 'https://go.microsoft.com/fwlink/?linkid=2124701'
INSTALL_LINE = 'install=https://go.microsoft.com/fwlink/p/?LinkId=2124703'
HEBREW = '\u05e9\u05dc\u05d5\u05dd'
COLORS = {'red': (255, 0, 0), 'blue': (0, 128, 255), 'green': (0, 192, 0), 'white': (255, 255, 255)}
# Points of the fixture page (assets/index.html), relative to the WebView.
POINTS = {'red': (120, 80), 'blue': (600, 120), 'green': (30, 175), 'white': (30, 255)}


def version_tuple(text):
    try:
        parts = tuple(int(x) for x in text.split('.'))
        return parts if len(parts) == 4 else None
    except (AttributeError, ValueError):
        return None


def reg_value(root, path, name):
    import winreg
    for view in (winreg.KEY_WOW64_32KEY, winreg.KEY_WOW64_64KEY):
        try:
            with winreg.OpenKey(root, path, 0, winreg.KEY_READ | view) as key:
                return str(winreg.QueryValueEx(key, name)[0])
        except OSError:
            continue
    return None


def runtime_facts():
    import winreg
    base = Path(os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)')) / 'Microsoft' / 'EdgeWebView' / 'Application'
    versions = sorted((p.name for p in base.iterdir() if p.is_dir() and version_tuple(p.name)), key=version_tuple) if base.is_dir() else []
    facts = {'machine_pv': reg_value(winreg.HKEY_LOCAL_MACHINE, r'SOFTWARE\Microsoft\EdgeUpdate\Clients\%s' % RUNTIME_GUID, 'pv'),
             'machine_location': reg_value(winreg.HKEY_LOCAL_MACHINE, r'SOFTWARE\Microsoft\EdgeUpdate\Clients\%s' % RUNTIME_GUID, 'location'),
             'user_pv': reg_value(winreg.HKEY_CURRENT_USER, r'Software\Microsoft\EdgeUpdate\Clients\%s' % RUNTIME_GUID, 'pv'),
             'folder': str(base), 'folder_versions': versions,
             'system32_webview_folder_present': (Path(os.environ['SystemRoot']) / 'System32' / 'Microsoft-Edge-WebView').exists()}
    best = [version_tuple(v) for v in [facts['machine_pv'], facts['user_pv']] + versions if version_tuple(v or '')]
    facts['best'] = '.'.join(map(str, max(best))) if best else None
    return facts


def authenticode(path):
    """'Status|Signer subject' from Get-AuthenticodeSignature. PowerShell 7
    first: Windows PowerShell started from a PowerShell 7 step inherits its
    PSModulePath and may fail to load Microsoft.PowerShell.Security (the
    windows-2022 image answered '|'), so it runs without that variable. What
    each one answered is kept when none gives a status."""
    script = "$s = Get-AuthenticodeSignature -LiteralPath '%s'; \"$($s.Status)|$($s.SignerCertificate.Subject)\"" % path
    answers = []
    for shell in ('pwsh', 'powershell'):
        env = dict(os.environ)
        if shell == 'powershell':
            env.pop('PSModulePath', None)
        try:
            result = subprocess.run([shell, '-NoProfile', '-NonInteractive', '-Command', script], capture_output=True, text=True, timeout=120, env=env)
        except (OSError, subprocess.SubprocessError) as error:
            answers.append('%s: %s' % (shell, error))
            continue
        out = result.stdout.strip()
        if out and not out.startswith('|'):
            return out
        answers.append('%s: %r %s' % (shell, out, ' '.join(result.stderr.split())[:400]))
    return 'no status: ' + ' ; '.join(answers)


def update_runtime(work):
    """As a user's Windows updates it: Microsoft's Evergreen WebView2 installer
    (signature checked), first the bootstrapper, then the standalone one."""
    record = {'before': runtime_facts(), 'attempts': []}
    for name, url in [('bootstrapper', BOOTSTRAPPER), ('standalone-x64', STANDALONE)]:
        setup = work / ('MicrosoftEdgeWebView2-%s.exe' % name)
        attempt = {'installer': name}
        try:
            urllib.request.urlretrieve(url, setup)
            attempt['sha256'] = sha(setup)
            attempt['authenticode'] = authenticode(setup)
            if not attempt['authenticode'].startswith('Valid|') or 'O=Microsoft Corporation' not in attempt['authenticode']:
                attempt['refused'] = 'not a valid Microsoft signature'
            else:
                started = time.time()
                result = subprocess.run([str(setup), '/silent', '/install'], capture_output=True, text=True, timeout=900)
                attempt.update(exit_code=result.returncode, seconds=round(time.time() - started, 1))
        except Exception as error:
            attempt['error'] = '%s: %s' % (type(error).__name__, error)
        finally:
            setup.unlink(missing_ok=True)
        attempt['after'] = runtime_facts()['best']
        record['attempts'].append(attempt)
        if version_tuple(attempt['after'] or '') and version_tuple(attempt['after']) >= MINIMUM:
            break
    record['after'] = runtime_facts()
    return record


def bmp_pixel(bmp, x, y):
    width = int.from_bytes(bmp[18:22], 'little', signed=True)
    height = int.from_bytes(bmp[22:26], 'little', signed=True)
    if x < 0 or y < 0 or x >= width or y >= abs(height):
        return None
    stride = (width * 3 + 3) & ~3
    row = abs(height) - 1 - y if height > 0 else y
    at = 54 + row * stride + x * 3
    b, g, r = bmp[at], bmp[at + 1], bmp[at + 2]
    return (r, g, b)


def close_to(pixel, color, tolerance=10):
    return pixel is not None and all(abs(a - b) <= tolerance for a, b in zip(pixel, color))


class Screen:
    """The window's client area as the desktop shows it (BitBlt from the screen)."""
    def __init__(self, ui):
        from ctypes import wintypes
        self.ui = ui
        # The same library objects ProductRunUser typed (handles are 64-bit).
        self.user = ui.user
        self.gdi = ui.gdi
        self.user.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
        self.gdi.BitBlt.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wintypes.HDC, ctypes.c_int, ctypes.c_int, wintypes.DWORD]
        self.wintypes = wintypes

    def capture(self, h):
        width, height = self.ui.size(h)
        origin = self.wintypes.POINT(0, 0)
        self.user.ClientToScreen(h, ctypes.byref(origin))
        screen = self.user.GetDC(None)
        dc = self.gdi.CreateCompatibleDC(screen)
        bitmap = self.gdi.CreateCompatibleBitmap(screen, width, height)
        old = self.gdi.SelectObject(dc, bitmap)
        try:
            self.gdi.BitBlt(dc, 0, 0, width, height, screen, origin.x, origin.y, 0x00CC0020)
            stride = (width * 3 + 3) & ~3
            header = (ctypes.c_uint32 * 10)(40, width, height, 1 | (24 << 16), 0, stride * height, 0, 0, 0, 0)
            pixels = ctypes.create_string_buffer(stride * height)
            require(self.gdi.GetDIBits(dc, bitmap, 0, height, pixels, header, 0) == height, 'GetDIBits')
            data = pixels.raw
            return b'BM' + (14 + 40 + len(data)).to_bytes(4, 'little') + b'\0\0\0\0' + (54).to_bytes(4, 'little') + bytes(header) + data, (origin.x, origin.y)
        finally:
            self.gdi.SelectObject(dc, old)
            self.gdi.DeleteObject(bitmap)
            self.gdi.DeleteDC(dc)
            self.user.ReleaseDC(None, screen)


def read_files(files):
    lines = {}
    path = files / 'webview.txt'
    if path.is_file():
        for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
            if '=' in line:
                key, value = line.split('=', 1)
                lines.setdefault(key, []).append(value)
    return lines


def first(lines, key):
    values = lines.get(key)
    return values[0] if values else None


def wait_for(condition, timeout, step=0.5):
    end = time.time() + timeout
    while time.time() < end:
        if condition():
            return True
        time.sleep(step)
    return condition()


def webview_processes():
    out = subprocess.run(['powershell', '-NoProfile', '-Command',
                          "Get-CimInstance Win32_Process -Filter \"Name='msedgewebview2.exe'\" | Select-Object ProcessId,ExecutablePath,CommandLine | ConvertTo-Json -Compress"],
                         capture_output=True, text=True, timeout=120).stdout.strip()
    if not out:
        return []
    value = json.loads(out)
    return value if isinstance(value, list) else [value]


def check_pixels(bmp, gx, gy):
    found = {}
    for name, (x, y) in POINTS.items():
        found[name] = bmp_pixel(bmp, gx + x, gy + y)
    found['header'] = bmp_pixel(bmp, gx + 5, max(0, gy - 5))
    ok = all(close_to(found[name], COLORS[name]) for name in POINTS) and found['header'] is not None and not close_to(found['header'], COLORS['blue'])
    return ok, {k: list(v) if v else None for k, v in found.items()}


def run_fixture(name, engine, runtime, apk, framework, root, out, ui, screen, internet=False, test=None, interact=True):
    """One run-app process of the fixture over its persistent profile and data."""
    files = root / APP_ID / 'first/user/0' / APP_ID / 'files'  # /data/user/0/<id> in the app
    for stale in ['webview.txt', 'done.txt', 'geometry.txt', 'transparent-seen']:
        (files / stale).unlink(missing_ok=True)
    env = dict(os.environ)
    for variable in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST', 'ANDRODOS_WEBVIEW_TEST'):
        env.pop(variable, None)
    if test:
        env['ANDRODOS_WEBVIEW_TEST'] = test
    started = time.time()
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(apk), str(framework), sha(framework), str(root), APP_ID] + (['--internet'] if internet else ['--block-ads']),
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
    output = {}
    readers = [threading.Thread(target=lambda key, stream: output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
               for key, stream in [('stdout', proc.stdout), ('stderr', proc.stderr)]]
    for reader in readers:
        reader.start()
    record = {'run': name, 'internet': internet, 'test': test}
    try:
        h = ui.window(300)
        require(h, name + ': no app window')
        record['window_seconds'] = round(time.time() - started, 1)
        geometry = files / 'geometry.txt'
        if interact:
            require(wait_for(lambda: geometry.is_file() and first(read_files(files), 'loaded') is not None, 240),
                    name + ': the page did not report its load: %r' % read_files(files))
            gx, gy, gw, gh = map(int, geometry.read_text().split())
            record['geometry'] = [gx, gy, gw, gh]
            time.sleep(3)
            # The page as the window shows it: as the desktop composed the
            # window (PrintWindow with PW_RENDERFULLCONTENT) and from the screen.
            composed = ui.capture(h, True)
            (out / (name + '-page-composed.bmp')).write_bytes(composed)
            record['pixels_composed_ok'], record['pixels_composed'] = check_pixels(composed, gx, gy)
            try:
                shot, origin = screen.capture(h)
                (out / (name + '-page-screen.bmp')).write_bytes(shot)
                record['screen_origin'] = list(origin)
                record['pixels_screen_ok'], record['pixels_screen'] = check_pixels(shot, gx, gy)
            except Exception as error:
                record['pixels_screen_ok'] = False
                record['pixels_screen_error'] = str(error)
            record['processes_while_running'] = len(webview_processes())
            # A click on the page's button through the window (the Android
            # input path: a touch on the WebView), then the <input> and Hebrew
            # typed with the keyboard layout's characters (WM_CHAR).
            ui.click(h, gx + 60, gy + 175)
            record['clicked_seen'] = wait_for(lambda: first(read_files(files), 'clicked') is not None, 30)
            ui.click(h, gx + 100, gy + 260)
            time.sleep(2)
            ui.type(h, HEBREW)
            record['typed_seen'] = wait_for(lambda: HEBREW in (read_files(files).get('typed') or []), 30)
            time.sleep(1)
            typed = ui.capture(h, True)
            (out / (name + '-typed-composed.bmp')).write_bytes(typed)
            # A confirm() the app left to Android's dialog: over the page, answered with Escape (Back).
            record['js_default_seen'] = wait_for(lambda: first(read_files(files), 'js_default') is not None or (files / 'done.txt').is_file(), 200) \
                and first(read_files(files), 'js_default') is not None
            if record['js_default_seen']:
                gx, gy, gw, gh = map(int, geometry.read_text().split())
                during = page_seen(ui, screen, h, gx, gy, gw, gh, out / (name + '-dialog'))
                ui.key(h, 0x1B)
                time.sleep(2)
                record['dialog_over_page'] = [during, page_seen(ui, screen, h, gx, gy, gw, gh, out / (name + '-dialog-closed'))]
            # A page without a background, in another screen of the same window.
            wait_for(lambda: first(read_files(files), 'transparent') is not None or (files / 'done.txt').is_file(), 200)
            where = first(read_files(files), 'transparent')
            if where:
                x, y = map(int, where.split())
                # The activity's window went while another covered it (HostTask): this is its new one.
                h = ui.window(60)
                require(h, name + ': no window after the other activity')
                for kind, capture in (('composed', lambda: ui.capture(h, True)), ('screen', lambda: screen.capture(h)[0])):
                    try:
                        shot = capture()
                        (out / (name + '-transparent-' + kind + '.bmp')).write_bytes(shot)
                        record['transparent_' + kind] = bmp_pixel(shot, x, y)
                        # The views over it: the one that moved with the page, the place it left, the one that draws by itself, beside it.
                        gx, gy = x - ui.size(h)[0] // 2, max(0, y - ui.size(h)[1] // 2)
                        record['over_' + kind] = [bmp_pixel(shot, gx + a, gy + b) for a, b in ((80, 90), (80, 30), (80, 190), (200, 190))]
                    except Exception as error:
                        record['transparent_%s_error' % kind] = str(error)
                (files / 'transparent-seen').write_text('seen')
            record['done'] = wait_for(lambda: (files / 'done.txt').is_file(), 200)
        else:
            record['done'] = wait_for(lambda: (files / 'done.txt').is_file(), 180)
            if geometry.is_file():
                gx, gy, gw, gh = map(int, geometry.read_text().split())
                record['geometry'] = [gx, gy, gw, gh]
                # The window (1280x800) is larger than the hosts' screen
                # (1024x768), and the desktop's picture of a window can lack
                # what lies outside the screen. No web page is shown here, so
                # the whole window is read as it paints itself (GDI); the
                # desktop's picture is checked where the screen reaches.
                shot = ui.capture(h)
                composed = ui.capture(h, True)
                for _ in range(20):  # the window opens with an animation: the pictures are taken when it stands still
                    time.sleep(0.5)
                    before, shot, composed = shot, ui.capture(h), ui.capture(h, True)
                    if shot == before:
                        break
                (out / (name + '-placeholder.bmp')).write_bytes(shot)
                (out / (name + '-placeholder-composed.bmp')).write_bytes(composed)
                # The placeholder: the view's light grey, with text drawn on it.
                inside = [bmp_pixel(shot, gx + x, gy + y) for x in range(10, max(11, gw - 10), 5) for y in range(10, 70, 2)]
                record['placeholder_grey'] = bmp_pixel(shot, gx + gw // 2, gy + gh - 20)
                record['placeholder_text_pixels'] = sum(1 for p in inside if p and max(p) < 128)
                record['placeholder_composed_grey'] = bmp_pixel(composed, gx + 100, gy + 300)
        h = ui.window(5) or h
        if proc.poll() is None:
            ui.close(h)
        proc.wait(timeout=180)
    except Exception as error:
        record['error'] = '%s: %s' % (type(error).__name__, error)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
    record['exit'] = proc.returncode
    stderr = output.get('stderr', '')
    (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
    (out / (name + '.stdout.log')).write_text(output.get('stdout', ''), encoding='utf-8')
    try:
        record['proof'] = json.loads(output.get('stdout', '') or 'null')
    except ValueError:
        record['proof'] = None
    record['lines'] = [l for l in stderr.splitlines() if l.startswith(('ANDRODOS_WEBVIEW', 'ANDRODOS_APP_END', 'ANDRODOS_APP_FAILURE', 'ANDRODOS_ACTIVITY_RESULT', 'ANDRODOS_ADS'))]
    record['host_calls'] = [c.strip() for l in stderr.splitlines() if l.startswith('ANDRODOS_ACTIVITY_HOST_CALLS=') for c in l.split('=', 1)[1].strip('[]').split(',')]
    record['files'] = read_files(files)
    time.sleep(3)
    record['processes_left'] = [p for p in webview_processes() if str(root).lower() in str(p.get('CommandLine') or '').lower()]
    return record


def back_fixture(engine, runtime, apk, framework, root, out, ui, languages, direction, failures):
    """Back and Forward over a page, with Windows' own mouse and keyboard input."""
    from ctypes import wintypes
    name = languages.split(';')[0]
    files = root / APP_ID / 'first/user/0' / APP_ID / 'files'
    files.mkdir(parents=True, exist_ok=True)
    for stale in ['webview.txt', 'done.txt', 'geometry.txt', 'scripts-off']:
        (files / stale).unlink(missing_ok=True)
    (files / 'backs').write_text('')
    env = {**{k: v for k, v in os.environ.items() if k not in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST', 'ANDRODOS_WEBVIEW_TEST', 'ANDRODOS_NAVIGATION_DIRECTION')},
           'ANDRODOS_UI_LANGUAGES': languages}
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(apk), str(framework), sha(framework), str(root), APP_ID],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
    output = {}
    readers = [threading.Thread(target=lambda key, stream: output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
               for key, stream in [('stdout', proc.stdout), ('stderr', proc.stderr)]]
    for reader in readers:
        reader.start()
    record = {'run': 'back-' + name, 'direction': direction, 'steps': {}}
    user = ctypes.WinDLL('user32', use_last_error=True)
    user.mouse_event.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, ctypes.c_size_t]
    user.keybd_event.argtypes = [wintypes.BYTE, wintypes.BYTE, wintypes.DWORD, ctypes.c_size_t]
    user.SetWindowPos.argtypes = [wintypes.HWND, wintypes.HWND] + [ctypes.c_int] * 4 + [wintypes.UINT]
    user.SetForegroundWindow.argtypes = [wintypes.HWND]
    user.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
    user.WindowFromPoint.restype, user.WindowFromPoint.argtypes = wintypes.HWND, [wintypes.POINT]
    user.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user.FindWindowW.restype, user.FindWindowW.argtypes = wintypes.HWND, [wintypes.LPCWSTR, wintypes.LPCWSTR]
    user.SetThreadDpiAwarenessContext.restype, user.SetThreadDpiAwarenessContext.argtypes = ctypes.c_void_p, [ctypes.c_void_p]
    aware = user.SetThreadDpiAwarenessContext(ctypes.c_void_p(-4))
    last = lambda key: (read_files(files).get(key) or [None])[-1]
    state = lambda: (int(last('backs') or 0), int(last('forwards') or 0), last('page'))

    def need(ok, what):
        if not ok:
            failures.append('back-%s: %s' % (name, what))

    def step(what, act, backs, forwards, page):
        """One act of the user; the keys the app got of it, and the page that shows after it."""
        before = state()
        act()
        want = (before[0] + backs, before[1] + forwards, page)
        wait_for(lambda: state() == want and want != before or proc.poll() is not None, 10 if want != before else 1.5, 0.2)
        time.sleep(0.7)  # a second one would have come
        record['steps'][what] = got = list(state())
        need(tuple(got) == want, '%s: (backs, forwards, page) %r, not %r' % (what, got, want))

    try:
        h = ui.window(300)
        require(h and wait_for(lambda: last('ready') or proc.poll() is not None, 240) and last('ready'), 'the pages did not load: %r' % read_files(files))
        user.SetWindowPos(h, wintypes.HWND(-1), 0, 0, 0, 0, 0x3)  # HWND_TOPMOST, SWP_NOSIZE|SWP_NOMOVE: nothing between the pointer and the page
        user.SetForegroundWindow(h)
        time.sleep(1)
        x, y = map(int, last('web').split())
        numbers = list(map(int, last('places').split()))
        places = {key: (x + numbers[2 * i], y + numbers[2 * i + 1]) for i, key in enumerate(('plain', 'wide', 'own'))}

        def pointer(where):
            p = wintypes.POINT(*places[where])
            user.ClientToScreen(h, ctypes.byref(p))
            user.SetCursorPos(p.x, p.y)
            time.sleep(0.3)
            return p

        def swipe(where, delta, count):
            def act():
                pointer(where)
                for _ in range(count):
                    user.mouse_event(0x1000, 0, 0, delta & 0xffffffff, 0)  # MOUSEEVENTF_HWHEEL
                    time.sleep(0.012)
            return act

        def click(down, up, data=0):
            def act():
                pointer('plain')
                user.mouse_event(down, 0, 0, data, 0)
                time.sleep(0.1)
                user.mouse_event(up, 0, 0, data, 0)
            return act

        def key(code):
            def act():
                user.keybd_event(code, 0, 0, 0)
                time.sleep(0.05)
                user.keybd_event(code, 0, 2, 0)
            return act

        under = ctypes.create_unicode_buffer(64)
        user.GetClassNameW(user.WindowFromPoint(pointer('plain')), under, 64)
        record['under_the_pointer'] = under.value
        need(under.value.startswith('Chrome_'), 'the pointer is over %r, not over the page' % under.value)
        need(state() == (0, 0, '3'), 'before any input: %r' % (state(),))  # the page's own events did nothing
        # window.chrome.webview is there in every WebView2, whatever the settings: it is not ours.
        need(set(read_files(files).get('visible') or []) == {'undefined 0'}, 'the page sees %r' % read_files(files).get('visible'))
        # Fingers to the right turn the wheel to the left: negative.
        back, forward = (30, -30) if direction == 'rtl' else (-30, 30)
        step('swipe back', swipe('plain', back, 14), 1, 0, '2')
        step('swipe forward', swipe('plain', forward, 14), 0, 1, '3')
        step('a wheel tilted once', swipe('plain', 120 if back > 0 else -120, 1), 0, 0, '3')
        step('a short swipe', swipe('plain', back, 4), 0, 0, '3')
        step('over what scrolls sideways', swipe('wide', 30, 14), 0, 0, '3')
        need(int(last('scrolled') or 0) > 0, 'the element did not scroll: %r' % last('scrolled'))
        step('over what takes the wheel, left', swipe('own', 30, 14), 0, 0, '3')
        step('over what takes the wheel, right', swipe('own', -30, 14), 0, 0, '3')
        step('a click in the page', click(0x2, 0x4), 0, 0, '3')
        step('Escape after the click', key(0x1B), 1, 0, '2')
        need('Escape' not in (read_files(files).get('page_key') or []), 'the page got the Escape that is Back')
        step('the mouse\'s forward button', click(0x80, 0x100, 2), 0, 1, '3')
        step('the mouse\'s back button', click(0x80, 0x100, 1), 1, 0, '2')
        button = user.FindWindowW('AndroDosBackButton', None)
        need(button, 'no Back button in the title bar')
        if button:
            step('the button in the title bar', lambda: ui.user.PostMessageW(button, 0xF5, 0, 0), 1, 0, '1')  # BM_CLICK
        (files / 'scripts-off').write_text('')
        need(wait_for(lambda: last('page') == 'off', 30), 'the page without JavaScript did not load')
        time.sleep(2)
        step('swipe back, JavaScript off', swipe('plain', back, 14), 1, 0, '1')
        record['files'] = read_files(files)
        if proc.poll() is None:
            ui.close(h)
        proc.wait(timeout=180)
        need(proc.returncode == 0, 'exit %r' % proc.returncode)
    except Exception as error:
        failures.append('back-%s: %s: %s' % (name, type(error).__name__, error))
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        (files / 'backs').unlink(missing_ok=True)
        (out / ('back-%s.stderr.log' % name)).write_text(output.get('stderr', ''), encoding='utf-8')
        record['lines'] = [l for l in output.get('stderr', '').splitlines() if l.startswith(('ANDRODOS_PAGE_NAVIGATION', 'ANDRODOS_BACK', 'ANDRODOS_NAVIGATION'))]
        if aware:
            user.SetThreadDpiAwarenessContext(ctypes.c_void_p(aware))
    return record


def page_seen(ui, screen, h, gx, gy, gw, gh, file):
    """Where the page's own blue is in the window: how much of its middle, and in its lower corner."""
    seen = []
    for kind, capture in (('composed', lambda: ui.capture(h, True)), ('screen', lambda: screen.capture(h)[0])):
        try:
            shot = capture()
            Path(str(file) + '-' + kind + '.bmp').write_bytes(shot)
            middle = [bmp_pixel(shot, gx + gw // 2 + x, gy + gh // 2 + y) for x in range(-60, 61, 10) for y in range(-20, 21, 10)]
            corner = bmp_pixel(shot, gx + gw - 10, gy + gh - 10)
            seen.append({'kind': kind, 'middle': sum(1 for p in middle if p and close_to(p, (0, 128, 255), 12)) / len(middle),
                         'corner': bool(corner and close_to(corner, (0, 128, 255), 12))})
        except Exception as error:
            seen.append({'kind': kind, 'error': str(error)})
    return seen


def common_checks(record, failures):
    """What every run must show, WebView or not."""
    proof = record.get('proof') or {}
    def check(ok, what):
        if not ok:
            failures.append('%s: %s' % (record['run'], what))
    check(not record.get('error'), 'driver error %s' % record.get('error'))
    check(record.get('exit') == 0 and proof.get('passed') is True and proof.get('app_ran_and_closed') is True, 'the app did not run and close cleanly')
    check(proof.get('appcontainer') == 1 and proof.get('host_read') == -5, 'not isolated in its AppContainer')
    check(record.get('done') is True, 'the fixture did not finish its run')
    check(not record.get('processes_left'), 'WebView2 processes left after the app: %r' % record.get('processes_left'))
    check(first(record['files'], 'webview_created') == 'android.webkit.WebView', 'new WebView(context) did not return a WebView')
    check(first(record['files'], 'destroyed') == 'true', 'WebView.destroy did not run')
    return check


def unavailable_checks(record, reason, failures, version=None):
    check = common_checks(record, failures)
    proof = record.get('proof') or {}
    w = proof.get('webview') or {}
    line = 'ANDRODOS_WEBVIEW=unavailable reason=%s%s %s' % (reason, (' version=' + version) if version else '', INSTALL_LINE)
    check(line in record['lines'], 'the user line %r is missing: %r' % (line, record['lines']))
    check(w.get('requested') is False and w.get('widened') is False and w.get('job_process_limit') == 1, 'the job left one process: %r' % w)
    check(w.get('runtime_status') == 'unavailable' and w.get('runtime_reason') == reason, 'engine runtime decision %r' % w)
    check(not any(l.startswith('ANDRODOS_WEBVIEW_JOB widened') for l in record['lines']), 'job widened without a runtime')
    unavailable = first(record['files'], 'unavailable') or ''
    check(('AndroDos WebView unavailable: ' + reason) in unavailable, 'the app was not told through onReceivedError: %r' % unavailable)
    check(record.get('placeholder_composed_grey') and close_to(tuple(record['placeholder_composed_grey']), (244, 244, 244), 6),
          'the desktop did not show the placeholder: %r' % (record.get('placeholder_composed_grey'),))
    check(record.get('placeholder_text_pixels', 0) > 20 and record.get('placeholder_grey') and close_to(tuple(record['placeholder_grey']), (244, 244, 244), 6),
          'the WebView did not show the install message: %r %r' % (record.get('placeholder_grey'), record.get('placeholder_text_pixels')))


def subsequence(items, wanted):
    at = 0
    for item in items:
        if at < len(wanted) and item.startswith(wanted[at]):
            at += 1
    return at == len(wanted)


def webview_checks(record, number, runtime_version, failures):
    check = common_checks(record, failures)
    proof = record.get('proof') or {}
    w = proof.get('webview') or {}
    files = record['files']
    lines = record['lines']
    major = (runtime_version or '0').split('.')[0]
    # Milestone 1: the original WebViewFactory path, with its call log.
    check(any(l.startswith('ANDRODOS_WEBVIEW_LOADER nativeReserveAddressSpace bytes=1073741824') for l in lines),
          'the zygote preparation did not reach nativeReserveAddressSpace')
    check(any(l.startswith('ANDRODOS_WEBVIEW_LOADER nativeLoadWithRelroFile lib=AndroDosWebView2.dll path=/system/app/AndroDosWebView/lib/x86_64/AndroDosWebView2.dll relro=/data/misc/shared_relro/libwebviewchromium64.relro natives=3 result=0')
              for l in lines), 'WebViewLibraryLoader did not load the provider library')
    create = [l for l in lines if l.startswith('ANDRODOS_WEBVIEW_PROVIDER create ')]
    check(len(create) == 1, 'create(WebViewDelegate) not called exactly once: %r' % create)
    if create:
        c = create[0]
        check(' entry=com.android.webview.chromium.WebViewChromiumFactoryProviderForT ' in c and ' delegate=android.webkit.WebViewDelegate ' in c
              and ' package=com.androdos.webview@1 ' in c and ' multiprocess=true ' in c, 'provider entry: %s' % c)
        check(re.search(r' resources=\[package_id=0x[0-9a-f]+ name=AndroDos WebView\] ', c) is not None, 'provider resources not in the app\'s AssetManager: %s' % c)
        chain = c.split(' caller=', 1)[1].split(' <- ') if ' caller=' in c else []
        check(subsequence(chain, ['com.android.webview.chromium.WebViewChromiumFactoryProviderForT.create', 'java.lang.reflect.Method.invoke',
                                  'android.webkit.WebViewFactory.getProvider', 'android.webkit.WebView.getFactory',
                                  'android.webkit.WebView.ensureProviderCreated', 'android.webkit.WebView.<init>',
                                  'com.androdos.webviewfixture.WebViewActivity.onCreate']),
              'create was not reached through the original WebViewFactory: %r' % chain)
    check(subsequence(record['host_calls'], ['package.hasSystemFeature android.software.webview -> true',
                                             'webviewupdate.waitForAndGetProvider -> com.androdos.webview status=success',
                                             'activity.addPackageDependency com.androdos.webview',
                                             'package.getPackageInfo com.androdos.webview flags=0x']),
          'host call log: %r' % [c for c in record['host_calls'] if 'webview' in c.lower()])
    check(any(l.startswith('ANDRODOS_WEBVIEW_PROVIDER package=com.androdos.webview apk=system/app/AndroDosWebView/AndroDosWebView.apk signatures=') for l in lines),
          'the host did not read the provider package')
    # The engine's job: widened for WebView2 only; every admitted process in the app's AppContainer.
    check(any(l.startswith('ANDRODOS_WEBVIEW_RUNTIME status=ok ') for l in lines), 'engine runtime line')
    check(('ANDRODOS_WEBVIEW=available version=' + str(runtime_version)) in ' '.join(lines), 'available line')
    check('ANDRODOS_WEBVIEW_JOB_REQUEST granted=1' in ' '.join(lines), 'job request not granted')
    check(w.get('requested') is True and w.get('widened') is True and w.get('job_process_limit') == 16, 'job not widened to 16: %r' % w)
    check(w.get('allowed_processes', 0) >= 3 and w.get('allowed_in_app_container') == w.get('allowed_processes'), 'WebView2 processes not all in the AppContainer: %r' % w)
    shutdown = [l for l in lines if l.startswith('ANDRODOS_WEBVIEW_SHUTDOWN ')]
    check(shutdown and shutdown[-1].startswith('ANDRODOS_WEBVIEW_SHUTDOWN completed=1 browser_exited=1'), 'WebView2 did not close before the app ended: %r' % shutdown)
    if record.get('test') == 'spawn-foreign':
        # The app starts cmd.exe (suspended) once its job admits WebView2. The
        # engine must end it: either CreateProcessW returned and the child
        # ended with the engine's exit code, or the engine ended it before
        # CreateProcessW had set it up (CreateProcessW fails with
        # ERROR_ACCESS_DENIED). Either way the engine recorded exactly one
        # kill, of cmd.exe, and no other process (no WebView2 one) was killed.
        spawned = [l for l in lines if l.startswith('ANDRODOS_WEBVIEW_TEST spawned=')]
        ok = re.match(r'ANDRODOS_WEBVIEW_TEST spawned=1 pid=(\d+) ended=1 exit=0x4144574b ms=\d+ image=.*\\cmd\.exe$', spawned[0], re.I) if spawned else None
        early = re.match(r'ANDRODOS_WEBVIEW_TEST spawned=0 error=5 ms=\d+ image=.*\\cmd\.exe$', spawned[0], re.I) if spawned else None
        check(len(spawned) == 1 and (ok or early), 'the foreign child was not ended by the engine: %r' % spawned)
        killed = w.get('killed', [])
        check(len(killed) == 1 and str(killed[0].get('image', '')).lower().endswith('\\cmd.exe')
              and (not ok or killed[0].get('pid') == int(ok.group(1))), 'engine kill record: %r' % killed)
        if killed:
            check(any(l.startswith('ANDRODOS_WEBVIEW_JOB killed pid=%s ' % killed[0].get('pid')) and 'reason=not-webview2' in l for l in lines),
                  'the engine kill was not logged: %r' % killed)
    else:
        check(not w.get('killed'), 'unexpected kills: %r' % w.get('killed'))
    # Milestone 2: the page, its scripts and the app's clients.
    check(first(files, 'loaded') == 'https://appassets.androdos.test/android_asset/index.html', 'page location %r' % first(files, 'loaded'))
    check((first(files, 'loaded_thread') or '').startswith('JavaBridge background'), 'JavaScript interface not on the JavaBridge thread: %r' % first(files, 'loaded_thread'))
    ua = first(files, 'page_user_agent') or ''
    check('; wv) AppleWebKit/537.36 (KHTML, like Gecko) Version/4.0 Chrome/%s.0.0.0' % major in ua and 'Linux; Android 16;' in ua, 'user agent %r' % ua)
    check(first(files, 'user_agent') == ua and first(files, 'default_user_agent') == ua, 'WebSettings user agent differs from the page\'s')
    check(first(files, 'page_title') == 'AndroDos WebView fixture' and 'AndroDos WebView fixture' in (files.get('title') or []), 'title')
    check(first(files, 'progress') == '100', 'onProgressChanged never reached 100')
    console = first(files, 'console') or ''
    check(console.startswith('console: hello 42 level=LOG line=') and 'source=file:///android_asset/index.html' in console, 'console %r' % console)
    check(first(files, 'page_started') == 'file:///android_asset/index.html' and first(files, 'page_finished') == 'file:///android_asset/index.html',
          'page callbacks with the Android URL: %r %r' % (first(files, 'page_started'), first(files, 'page_finished')))
    check(first(files, 'storage') == ('null' if number == 1 else 'persist-%d' % (number - 1)), 'localStorage across runs: %r' % first(files, 'storage'))
    data = first(files, 'data') or ''
    check(data == '{"from":"shouldInterceptRequest","run":%d,"text":"%s"}' % (number, HEBREW), 'asset intercepted by the app: %r' % data)
    # docs/ADS.md: the first run blocks ads and has no network; the log, which only AndroDos writes, says which names it refused. The second one lets them.
    blocked = {n: any(l.startswith('ANDRODOS_ADS not-found=%s ' % n) for l in lines) for n in ('pagead2.googlesyndication.com', 'googleads.g.doubleclick.net', 'ms.applovin.com')}
    got = [first(files, k) for k in ('ads', 'ads_frame', 'ads_worker')]
    if number == 1:
        check(all(blocked.values()) and got[0] in ('403', 'error') and got[1] == 'load' and got[2] in ('403', 'error'), 'ads in the page: %r, log %r' % (got, blocked))
    else:
        check(not any(blocked.values()) and got[0] in ('200', 'error'), 'ads allowed in the page: %r, log %r' % (got, blocked))
    check(first(files, 'intercept_asset_thread') == 'WebViewIO', 'shouldInterceptRequest thread %r' % first(files, 'intercept_asset_thread'))
    check(first(files, 'content') == 'loaded 3x2' and (first(files, 'intercept_content') or '').startswith('content://com.androdos.webviewfixture.data/pixel.png'),
          'content:// through shouldInterceptRequest: %r' % first(files, 'content'))
    check((first(files, 'clicked') or '').startswith('trusted=true '), 'click in the page: %r' % first(files, 'clicked'))
    check(HEBREW in (files.get('typed') or []), 'Hebrew typed into the page: %r' % files.get('typed'))
    check(first(files, 'phase2') == 'typed', 'phase 2 trigger %r' % first(files, 'phase2'))
    check(first(files, 'evaluate') == '"AndroDos WebView fixture|42|%s WebView|%s"' % (HEBREW, HEBREW) and first(files, 'evaluate_main_thread') == 'true',
          'evaluateJavascript %r' % first(files, 'evaluate'))
    check(first(files, 'support_features') == '[ALGORITHMIC_DARKENING, DOCUMENT_START_SCRIPT:1]', 'AndroidX features %r' % first(files, 'support_features'))
    check(first(files, 'document_start') == '"ran-true||ran|"' and 'document_start_error' not in files,
          'scripts at document start %r %r' % (first(files, 'document_start'), first(files, 'document_start_error')))
    check(first(files, 'override') == 'https://example.com/ main=true main_thread=true', 'shouldOverrideUrlLoading %r' % first(files, 'override'))
    check(first(files, 'x_requested_with') == APP_ID, 'X-Requested-With %r' % first(files, 'x_requested_with'))
    if number == 1:
        check(first(files, 'network') == 'error code=-2 description=net::ERR_NAME_NOT_RESOLVED', 'example.com without internetClient: %r' % first(files, 'network'))
        check(first(files, 'cookie_set') == 'true', 'CookieManager.setCookie %r' % first(files, 'cookie_set'))
    else:
        check(first(files, 'network') is None and 'Example Domain' in (files.get('title') or []), 'example.com with internetClient: %r %r' % (files.get('network'), files.get('title')))
        way = redirects(REDIRECTS)
        # An http address that the site is known to have as https is one more redirect, the browser's own (HSTS).
        ways = [way] + ([way + ['https' + way[-1][4:]]] if way and way[-1].startswith('http:') else [])
        check(way and first(files, 'redirect') in ['url=%s asked=[%s]' % (one[-1], ', '.join(to + ' redirect=true' for to in one)) for one in ways], 'a page that redirects: %r' % first(files, 'redirect'))
        check('androdos_cm=persist-1' in (first(files, 'cookie_read') or ''), 'cookie across runs: %r' % first(files, 'cookie_read'))
    check((first(files, 'back') or '').startswith('file:///android_asset/index.html can_forward=true'), 'back navigation (goBack, then canGoForward): %r' % first(files, 'back'))
    check(first(files, 'detached_ready') == '20 attached=false' and first(files, 'detached_result') == '42',
          'a WebView outside any window did not run its page: %r %r' % (first(files, 'detached_ready'), first(files, 'detached_result')))
    check(first(files, 'detached_attached') == '"true 20" attached=true', 'the same page after its view was attached: %r' % first(files, 'detached_attached'))
    # The policy blocked the provider's own address (once), and the calls went through at the page's.
    check(first(files, 'policy_page') == 'שלום 2 connect-src', 'a JavaScript interface under a Content-Security-Policy: %r' % first(files, 'policy_page'))
    # The app's own loads never reach shouldOverrideUrlLoading, a link in the page does.
    check(first(files, 'own_loads') == 'two overridden=[]' and first(files, 'own_link') == 'overridden=[https://127.0.0.1/link]',
          'two loads of the app at once, then a link: %r %r' % (first(files, 'own_loads'), first(files, 'own_link')))
    # Under a policy that lets nothing through they went as prompts, which nobody saw.
    check(first(files, 'closed_page') == 'שלום 2 true connect-src', 'a JavaScript interface under connect-src none: %r' % first(files, 'closed_page'))
    page = 'file:///android_asset/dialogs.html'
    check(first(files, 'js_alert') == 'alert שלום url=%s main=true' % page, 'onJsAlert: %r' % first(files, 'js_alert'))
    check(first(files, 'js_answers') == '[true,true,"דנה!",null,false]', 'the answers of alert, confirm and prompt: %r' % first(files, 'js_answers'))
    check(first(files, 'js_default') == 'focus=false', 'Android\'s own dialog did not open: %r' % first(files, 'js_default'))
    check(first(files, 'js_before_unload') == 'asked url=%s main=true' % page and first(files, 'js_end') == 'left=about:blank',
          'leaving a page that asks: %r %r' % (first(files, 'js_before_unload'), first(files, 'js_end')))
    # Another activity over the page destroys its activity's window; the page itself stays, and is in the new one.
    check(close_to(record.get('transparent_composed'), (48, 160, 80), 6), 'behind a page without a background is not the screen it is in: %r %r'
          % (record.get('transparent_composed'), record.get('transparent_screen')))
    over = [(200, 30, 30), (48, 160, 80), (30, 60, 220), (48, 160, 80)]
    check(any(record.get('over_' + kind) and all(close_to(*pair, 8) for pair in zip(record['over_' + kind], over)) for kind in ('composed', 'screen')),
          'the app\'s views over a page: %r %r' % (record.get('over_composed'), record.get('over_screen')))
    # The app moves the page and hears where the page went by itself.
    check(first(files, 'app_scroll') == '500 view=500 up=true down=true' and first(files, 'page_scroll') == '200 red=40.0',
          'the page\'s place: %r %r %r' % (first(files, 'app_scroll'), first(files, 'page_scroll'), files.get('scrolled')))
    check(first(files, 'covered_page') == '"kept true visible" shown=true', 'the page after another activity covered it: %r' % first(files, 'covered_page'))
    during, after = record.get('dialog_over_page') or [[], []]
    check(any(a.get('middle') == 0 and a.get('corner') and b.get('middle') == 1 for a, b in zip(during, after)), 'the dialog over the page: %r %r' % (during, after))
    check('hidden_called' not in files, 'a method without @JavascriptInterface was callable')
    check(record.get('pixels_composed_ok') or record.get('pixels_screen_ok'), 'page pixels not in the window: %r %r' % (record.get('pixels_composed'), record.get('pixels_screen')))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'webview-provider', 'webview-bridge', 'output']:
        p.add_argument('--' + n, required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ['amd64', 'x86_64'], 'Actual Windows x64 required')
    engine = Path(a.engine).resolve()
    native = Path(a.native_build).resolve()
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
    webview_dir = fixture / 'webview'
    webview_report = json.loads((webview_dir / 'report.json').read_text())
    apk = webview_dir / 'webview-fixture.apk'
    require(webview_report['official_apk_v2_verified'] and webview_report['apk']['sha256'] == sha(apk), 'Changed signed WebView fixture APK')
    source = ROOT / 'samples/art-webview'
    require(sorted(webview_report['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)} for f in source.rglob('*') if f.is_file()], key=lambda r: r['file']),
            'Changed WebView fixture sources')
    system = native / 'runtime/system'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture_apk_sha256': webview_report['apk']['sha256'], 'minimum_runtime': '.'.join(map(str, MINIMUM)), 'runs': [], 'failures': []}
    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    ui = tests.ProductRunUser()
    screen = Screen(ui)
    root = Path(tempfile.gettempdir()) / 'AndroDos webview שלום'
    profile = 'AndroDos.App.' + APP_ID
    work = out / 'work'
    work.mkdir()
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        result['webview_provider'] = tests.stage_webview_provider(system, Path(a.webview_provider).resolve(), Path(a.webview_bridge).resolve(), framework_dir)
        result['runtime_initial'] = runtime_facts()
        save()

        def fresh():
            shutil.rmtree(root, ignore_errors=True)
            tests.delete_app_profile(profile)

        failures = result['failures']
        initial = version_tuple(result['runtime_initial']['best'] or '')
        if initial and initial < MINIMUM:
            # The image's runtime is below the minimum: the clean path, then
            # the update a user's Windows would install.
            fresh()
            record = run_fixture('runtime-too-old', engine, native / 'runtime', apk, framework, root, out, ui, screen, interact=False)
            unavailable_checks(record, 'runtime-too-old', failures, version=(record.get('proof') or {}).get('webview', {}).get('runtime_version'))
            result['runs'].append(record)
            save()
            result['runtime_update'] = update_runtime(work)
            save()
        fresh()
        record = run_fixture('no-runtime', engine, native / 'runtime', apk, framework, root, out, ui, screen, test='no-runtime', interact=False)
        unavailable_checks(record, 'no-runtime', failures)
        if not (record.get('proof') or {}).get('webview', {}).get('runtime_simulated_missing'):
            failures.append('no-runtime: not the engine\'s simulated detection')
        result['runs'].append(record)
        save()
        result['runtime'] = runtime_facts()
        installed = version_tuple(result['runtime']['best'] or '')
        if not installed or installed < MINIMUM:
            failures.append('the runtime is below the minimum after the update: %r' % result['runtime'])
        fresh()
        sids = set()
        for number, internet, test in [(1, False, 'spawn-foreign'), (2, True, None)]:
            record = run_fixture('run%d' % number, engine, native / 'runtime', apk, framework, root, out, ui, screen, internet=internet, test=test)
            runtime_version = ((record.get('proof') or {}).get('webview') or {}).get('runtime_version')
            webview_checks(record, number, runtime_version, failures)
            sids.add((record.get('proof') or {}).get('profile_sid'))
            result['runs'].append(record)
            save()
        for languages, direction in [('he-IL;en-US', 'rtl'), ('en-US', 'ltr')]:
            result['runs'].append(back_fixture(engine, native / 'runtime', apk, framework, root, out, ui, languages, direction, failures))
            save()
        if len(sids) != 1:
            failures.append('the app SID changed between runs: %r' % sids)
        # The user data folder is under the app's data and carries only its ACL.
        data = root / APP_ID / 'first/user/0' / APP_ID / 'app_webview'
        result['user_data_folder'] = {'exists': data.is_dir(), 'ebwebview': (data / 'EBWebView').is_dir(),
                                      'acl': subprocess.run(['icacls', str(data)], capture_output=True, text=True).stdout.strip().splitlines()[:6]}
        if not result['user_data_folder']['ebwebview']:
            failures.append('WebView2 user data folder not under the app data directory')
        result['passed'] = not failures
    except Exception as error:
        result['failures'].append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
        shutil.rmtree(system, ignore_errors=True)
        shutil.rmtree(work, ignore_errors=True)
        save()
    require(result['passed'], 'WebView gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
