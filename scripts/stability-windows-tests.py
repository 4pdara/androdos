"""Stability of the installed engine (docs/STABILITY.md, whose thresholds are
the constants below): the Setup of this run is installed, as a user does, and
real pinned apps are opened, used from outside with ordinary window messages
and closed.

- launches: each app is opened, clicked and closed 20 times in a row over the
  same data; every run must end cleanly.
- soak: in one Text Editor process, for --minutes: text is typed and the time
  until it is seen on the screen is measured (the window is read back until
  clearly more pixels changed than a blinking caret changes), then deleted;
  the window is minimized, restored and resized from time to time. Private
  memory and handles of the app's process are sampled; the trend after the
  warm-up is held to the thresholds. The run must then close cleanly.

Shorter runs than two hours scale nothing: the trend is stated for two hours.
"""
import argparse, ctypes, importlib.util, json, os, platform, re, shutil, statistics, subprocess, tempfile, threading, time
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'scripts' / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


tests, apps_run = load('framework_windows_tests', 'framework-windows-tests.py'), load('app_windows_run', 'app-windows-run.py')
require, sha = tests.require, tests.sha

LAUNCHES = 20
HANG_SECONDS = 5
MEDIAN_MS, P95_MS = 100, 250
WARMUP_MINUTES = 15
TREND_HOURS = 2
MEMORY_PART, MEMORY_BYTES = 0.10, 32 * 1024 * 1024
HANDLE_PART, HANDLE_COUNT = 0.10, 50
APPS = ['org.billthefarmer.editor', 'net.gsantner.markor', 'org.fossify.clock']
SOAK = 'org.billthefarmer.editor'
FAULTS = re.compile(r'c0000374|ANDRODOS_(ENGINE_FAULT|ART_CRASH|ENGINE_CRASH)|FATAL EXCEPTION', re.I)

user, kernel, psapi = (ctypes.WinDLL(n, use_last_error=True) for n in ('user32', 'kernel32', 'psapi')) if platform.system() == 'Windows' else (None,) * 3


class Counters(ctypes.Structure):
    _fields_ = [('cb', wintypes.DWORD), ('faults', wintypes.DWORD)] + [(n, ctypes.c_size_t) for n in
                ('peak_ws', 'ws', 'q1', 'q2', 'q3', 'q4', 'pagefile', 'peak_pagefile', 'private')]


def usage(handle):
    c, count = Counters(cb=ctypes.sizeof(Counters)), wintypes.DWORD()
    require(psapi.GetProcessMemoryInfo(wintypes.HANDLE(handle), ctypes.byref(c), c.cb) and kernel.GetProcessHandleCount(wintypes.HANDLE(handle), ctypes.byref(count)), 'Reading the app process')
    return c.private, count.value


def child_of(pid):
    text = subprocess.run(['powershell', '-NoProfile', '-Command', "(Get-CimInstance Win32_Process -Filter \"ParentProcessId=%d and Name='AndroDos.Engine.exe'\").ProcessId" % pid],
                          capture_output=True, text=True).stdout.split()
    require(len(text) == 1, 'One app process expected: %r' % text)
    kernel.OpenProcess.restype = wintypes.HANDLE
    handle = kernel.OpenProcess(0x1000 | 0x0400, False, int(text[0]))
    require(handle, 'Opening the app process')
    return handle


def answers(window):
    result = ctypes.c_size_t()
    user.SendMessageTimeoutW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM, wintypes.UINT, wintypes.UINT, ctypes.c_void_p]
    return bool(user.SendMessageTimeoutW(window, 0, 0, 0, 2, HANG_SECONDS * 1000, ctypes.byref(result)))


def changed(a, b):
    """Pixels that differ between two captures of one size (24-bit rows)."""
    if len(a) != len(b):
        return 10 ** 9
    if a == b:
        return 0
    x, y = memoryview(a)[54:], memoryview(b)[54:]
    count, row = 0, 3 * 4096
    for i in range(0, len(x), row):
        if x[i:i + row] != y[i:i + row]:
            p, q = bytes(x[i:i + row]), bytes(y[i:i + row])
            count += sum(p[k:k + 3] != q[k:k + 3] for k in range(0, len(p), 3))
    return count


class App:
    def __init__(self, engine, apk, root, app_id):
        self.started, self.lines = time.time(), []
        framework = next((engine / 'framework').glob('*.jar'))
        self.proc = subprocess.Popen([str(engine / 'engine/AndroDos.Engine.exe'), 'run-app', str(engine / 'runtime'), str(apk), str(framework), sha(framework), str(root), app_id],
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace')
        self.stdout = ''
        self.readers = [threading.Thread(target=self.read_errors, daemon=True), threading.Thread(target=self.read_output, daemon=True)]
        for reader in self.readers:
            reader.start()

    def read_errors(self):
        for line in self.proc.stderr:
            self.lines.append(line.rstrip('\n'))

    def read_output(self):
        self.stdout = self.proc.stdout.read()

    def drawn(self, timeout):
        end = time.time() + timeout
        while time.time() < end and self.proc.poll() is None:
            if any('ANDRODOS_FIRST_FRAME' in line for line in self.lines):
                return True
            time.sleep(0.1)
        return False

    def finish(self, ui):
        window = ui.window(5) if self.proc.poll() is None else None
        if window:
            ui.close(window)
        try:
            self.proc.wait(timeout=120)
            closed = True
        except subprocess.TimeoutExpired:
            closed = False
            self.proc.kill()
            self.proc.wait()
        for reader in self.readers:
            reader.join(30)
        try:
            proof = json.loads(self.stdout or 'null') or {}
        except ValueError:
            proof = {}
        problems = [] if closed else ['did not close within 120 seconds']
        if closed and not (self.proc.returncode == 0 and proof.get('passed') is True and proof.get('app_ran_and_closed') is True):
            problems.append('exit %r, proof %r' % (self.proc.returncode, proof.get('passed')))
        problems += [line[:200] for line in self.lines if FAULTS.search(line)][:3]
        return problems


def trend(samples, hours):
    """The least-squares growth over `hours`, and the mean level."""
    xs, ys = [s[0] for s in samples], [s[1] for s in samples]
    mx, my = statistics.fmean(xs), statistics.fmean(ys)
    spread = sum((x - mx) ** 2 for x in xs)
    return (sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / spread * hours * 3600 if spread else 0.0), my


def launches(engine, apks, ui, out, result, failures):
    for app_id in APPS:
        root = Path(tempfile.mkdtemp(prefix='AndroDos stability '))
        tests.delete_app_profile('AndroDos.App.' + app_id)
        record = {'app': app_id, 'clean': 0, 'first_frame_seconds': [], 'start_times': [], 'problems': []}
        result['launches'].append(record)
        for number in range(1, LAUNCHES + 1):
            app = App(engine, apks[app_id], root, app_id)
            if app.drawn(420):
                record['first_frame_seconds'].append(round(time.time() - app.started, 1))
                window = ui.window(10)
                if window:
                    width, height = ui.size(window)
                    ui.click(window, width // 2, height // 2)
                time.sleep(2)
                problems = app.finish(ui)
            else:
                problems = app.finish(ui) + ['no first frame']
            record['start_times'].append(tests.start_record('\n'.join(app.lines))['start_times'])
            if problems:
                record['problems'].append({'run': number, 'problems': problems})
                (out / ('%s-%02d.stderr.log' % (app_id, number))).write_text('\n'.join(app.lines), encoding='utf-8')
            else:
                record['clean'] += 1
        tests.delete_app_profile('AndroDos.App.' + app_id)
        shutil.rmtree(root, ignore_errors=True)
        if record['clean'] != LAUNCHES:
            failures.append('%s: %d of %d runs ended cleanly: %r' % (app_id, record['clean'], LAUNCHES, record['problems'][:3]))
        # Measured, not judged: the first start makes the runtime all runs share, the others use it.
        first, later = record['first_frame_seconds'][:1], record['first_frame_seconds'][1:]
        record['start_seconds'] = {'first': first[0] if first else None, 'later_median': statistics.median(later) if later else None}
        print(json.dumps({'launches': app_id, 'clean': record['clean'], 'start_seconds': record['start_seconds'],
            'start_times': record['start_times'][:3]}), flush=True)


def soak(engine, apk, minutes, ui, out, result, failures):
    root = Path(tempfile.mkdtemp(prefix='AndroDos soak '))
    tests.delete_app_profile('AndroDos.App.' + SOAK)
    record = result['soak'] = {'app': SOAK, 'minutes': minutes}
    app = App(engine, apk, root, SOAK)
    latencies, samples, unseen, silent = [], [], 0, 0
    try:
        require(app.drawn(420), 'no first frame')
        window = ui.window(30)
        width, height = ui.size(window)
        # The app opens its file for reading; the pencil in its bar turns
        # editing on (the first of its four buttons, 168 dp from the end).
        time.sleep(3)
        reading = ui.capture(window)
        ui.click(window, width - 168, 32)
        time.sleep(3)
        ui.click(window, width // 2, height // 2)
        time.sleep(2)
        (out / 'soak-editing.bmp').write_bytes(ui.capture(window))
        require(changed(reading, ui.capture(window)) > 50, 'the app did not turn editing on')
        handle = child_of(app.proc.pid)
        started, step = time.time(), 0
        while time.time() - started < minutes * 60:
            require(app.proc.poll() is None, 'the app ended by itself')
            window = ui.window(HANG_SECONDS)
            require(window, 'the window disappeared')
            silent += not answers(window)
            before = ui.capture(window)
            at = time.perf_counter()
            ui.type(window, 'MWMW')
            seen = None
            while time.perf_counter() - at < HANG_SECONDS:
                shot = ui.capture(window)
                now = time.perf_counter()
                if changed(before, shot) > 150:
                    seen = (now - at) * 1000
                    break
            if step == 0:
                (out / 'soak-typed.bmp').write_bytes(ui.capture(window))
            if seen is None:
                unseen += 1
                (out / ('soak-unseen-%d.bmp' % unseen)).write_bytes(ui.capture(window))
                require(unseen < 5, 'typed text was not seen five times')
            else:
                latencies.append(seen)
            for _ in range(4):
                ui.key(window, 0x08)
            step += 1
            if step % 60 == 0:
                user.ShowWindow(window, 6)
                time.sleep(1)
                user.ShowWindow(window, 9)
                time.sleep(1)
            if step % 90 == 0:
                wide = (step // 90) % 2
                user.SetWindowPos(window, None, 0, 0, 900 if wide else 1100, 640 if wide else 760, 0x0002 | 0x0004 | 0x0010)
            if step % 5 == 0:
                samples.append((time.time() - started, *usage(handle)))
            time.sleep(1)
        record['cycles'] = step
    except Exception as error:
        failures.append('soak: %s: %s' % (type(error).__name__, error))
    problems = app.finish(ui)
    if problems:
        failures.append('soak: %r' % problems)
    (out / 'soak.stderr.log').write_text('\n'.join(app.lines), encoding='utf-8')
    (out / 'soak-samples.json').write_text(json.dumps({'samples': samples, 'latencies_ms': [round(x, 1) for x in latencies]}))
    tests.delete_app_profile('AndroDos.App.' + SOAK)
    shutil.rmtree(root, ignore_errors=True)
    record.update(unseen=unseen, window_did_not_answer=silent)
    if unseen or silent:
        failures.append('soak: %d typed texts not seen and %d unanswered messages within %d seconds' % (unseen, silent, HANG_SECONDS))
    if len(latencies) > 20:
        ordered = sorted(latencies)
        record.update(median_ms=round(statistics.median(ordered), 1), p95_ms=round(ordered[int(len(ordered) * 0.95)], 1), max_ms=round(ordered[-1], 1), measured=len(ordered))
        if record['median_ms'] > MEDIAN_MS or record['p95_ms'] > P95_MS:
            failures.append('soak: response %s ms median, %s ms at 95%%' % (record['median_ms'], record['p95_ms']))
    else:
        failures.append('soak: too few responses measured')
    steady = [s for s in samples if s[0] >= WARMUP_MINUTES * 60]
    if minutes >= 2 * WARMUP_MINUTES and len(steady) > 50:
        for name, index, part, least in (('private_bytes', 1, MEMORY_PART, MEMORY_BYTES), ('handles', 2, HANDLE_PART, HANDLE_COUNT)):
            growth, level = trend([(s[0], s[index]) for s in steady], TREND_HOURS)
            limit = max(level * part, least)
            record[name] = {'level': round(level), 'trend_two_hours': round(growth), 'limit': round(limit), 'last': steady[-1][index], 'highest': max(s[index] for s in steady)}
            if growth > limit:
                failures.append('soak: %s grows by %d in two hours, more than %d' % (name, growth, limit))
    else:
        failures.append('soak: too short to state a trend')
    print(json.dumps({'soak': record}), flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    which = p.add_mutually_exclusive_group(required=True)
    which.add_argument('--installer', help='the folder with AndroDos-Engine-Setup-*.exe')
    which.add_argument('--product', help="the folder with the one AndroDos-Setup-*.exe that people download; it installs the manager and its engine")
    p.add_argument('--minutes', type=int, required=True)
    p.add_argument('--output', required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows', 'Windows required')
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=True)
    setups = sorted(Path(a.installer or a.product).resolve().glob('AndroDos-Engine-Setup-*.exe'), key=lambda f: tuple(map(int, re.search(r'Setup-([\d.]+)-x64', f.name).group(1).split('.'))))
    require(setups, 'No engine Setup')
    if a.product:
        engine_setup, setups = setups[-1], [f for f in Path(a.product).resolve().glob('AndroDos-Setup-*.exe')]
        require(len(setups) == 1, 'Expected one Setup: %r' % setups)
    pinned = {}
    for lock in ('app-matrix.lock.json', 'app-probes.lock.json'):
        for row in json.loads((ROOT / 'art/framework' / lock).read_text(encoding='utf-8'))['apps']:
            pinned.setdefault(row['id'], row)
    work = Path(tempfile.mkdtemp(prefix='AndroDos stability apks '))
    apks = {}
    for app_id in APPS:
        apks[app_id] = work / pinned[app_id]['file']
        apps_run.fetch(pinned[app_id], apks[app_id])
    engine = Path(os.environ['LOCALAPPDATA']) / 'Programs/AndroDos Engine'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'), 'processors': os.cpu_count(),
              'setup': {'file': setups[-1].name, 'sha256': sha(setups[-1])}, 'apps': {k: sha(v) for k, v in apks.items()},
              'thresholds': {'launches': LAUNCHES, 'hang_seconds': HANG_SECONDS, 'median_ms': MEDIAN_MS, 'p95_ms': P95_MS, 'warmup_minutes': WARMUP_MINUTES,
                             'memory': [MEMORY_PART, MEMORY_BYTES], 'handles': [HANDLE_PART, HANDLE_COUNT]}, 'launches': [], 'failures': []}
    ui = tests.ProductRunUser()
    try:
        code = subprocess.run([str(setups[-1]), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'], timeout=900).returncode
        require(code == 0 and (engine / 'engine/AndroDos.Engine.exe').is_file(), 'Setup failed: %r' % code)
        if a.product:
            # The engine inside is the pinned one beside it in the same run, and the manager is installed with it.
            name = subprocess.run(['powershell', '-NoProfile', '-Command', "(Get-ItemProperty 'HKCU:\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\*' | Where-Object DisplayName -like 'AndroDos*').DisplayName"],
                                        capture_output=True, text=True).stdout.split('\n')
            result['installed'] = sorted(x.strip() for x in name if x.strip())
            result['engine_setup'] = {'file': engine_setup.name, 'sha256': sha(engine_setup)}
            require('AndroDos Engine ' + re.search(r'Setup-([\d.]+)-x64', engine_setup.name).group(1) in result['installed'], 'Installed: %r' % result['installed'])
            require((Path(os.environ['LOCALAPPDATA']) / 'Programs/AndroDos/AndroDos.exe').is_file(), 'The manager is not installed')
        soak(engine, apks[SOAK], a.minutes, ui, out, result, result['failures'])
        launches(engine, apks, ui, out, result, result['failures'])
        result['passed'] = not result['failures']
    finally:
        (out / 'report.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
        shutil.rmtree(work, ignore_errors=True)
    require(result['passed'], 'Stability thresholds missed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
