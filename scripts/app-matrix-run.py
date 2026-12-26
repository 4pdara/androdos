"""M3 app matrix on actual Windows (docs/APP-COMPATIBILITY.md): a smoke scenario
for each pinned F-Droid app of art/framework/app-matrix.lock.json, run by the
engine's product mode (run-app) in its own AppContainer, as
scripts/app-windows-run.py runs the gate's real apps, with the same run and
the same checks (this script imports its run(); nothing of it is changed or
relaxed).

The smoke scenario of every app, in each pass (CPU drawing; with --angle also
the GPU pass, HWUI over ANGLE WARP), over a fresh profile and data directory:
  - launch; the app's window within --window-seconds, and its first frame
    (ANDRODOS_FIRST_FRAME after ANDRODOS_CLOCKS) within --first-frame-ms;
  - the window drawn: more than two colours once the content settled;
  - a click in the middle of the window and a key press (down arrow), each
    dispatched to the app's input channel;
  - closed by its window (WM_CLOSE); the engine reports the activity ran and
    closed inside the AppContainer, exits 0, with no native fault;
  - the app's paths and environment are the guest's, never the host's
    (require_guest_paths, require_guest_environment_line).
An app whose WebView started is not failed for it: its job must then have
widened for the Microsoft-signed WebView2 runtime only (every admitted process
in the app's AppContainer, none killed), as the WebView gate requires.

Every pass is classified (scripts/app-matrix-classify.py) by its first
failure. The matrix is a report, not a gate (exit 0 whatever the apps do).
With --regression only the lock's regression apps run, and every one of them
must pass every pass: the lighter required check of the gate.
With --require-regression all apps of the lock run, and those of its
regression list must pass every pass; the others stay a report.

The APKs are fetched here from f-droid.org (archive, mirror) and accepted only
with the SHA-256 the Linux job verified with apksigner (--verified); they are
deleted after their runs and never uploaded.
"""
import argparse, hashlib, importlib.util, json, os, platform, re, shutil, struct, sys, time, urllib.error, urllib.request, zipfile, zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, ROOT / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


classifier = load('app_matrix_classify', 'scripts/app-matrix-classify.py')
appwin = None  # scripts/app-windows-run.py, loaded on Windows in main()
CENTER = -1
VK_DOWN = 0x28
SMOKE = [{'name': 'click-center', 'click': [CENTER, CENTER], 'wait': 5}, {'name': 'key-down', 'key': VK_DOWN, 'wait': 5}]


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def sha(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


class SmokeUser:
    """The user of app-windows-run.py, with the matrix's window limit and a
    click at the middle of the window (whatever its size)."""

    def __init__(self, ui, window_seconds):
        self.ui = ui
        self.window_seconds = window_seconds

    def window(self, timeout):
        # run_once waits 420 s for the first window; the matrix's limit is shorter.
        return self.ui.window(min(timeout, self.window_seconds) if timeout >= 300 else timeout)

    def click(self, h, x, y, hold=0):
        if x == CENTER:
            width, height = self.ui.size(h)
            x, y = width // 2, height // 2
        return self.ui.click(h, x, y, hold)

    def __getattr__(self, name):
        return getattr(self.ui, name)


def png(bmp):
    """A 24-bit bottom-up BMP from ProductRunUser.capture as a PNG (smaller artifacts)."""
    width, height = struct.unpack_from('<ii', bmp, 18)
    stride = (width * 3 + 3) & ~3
    rows = []
    for y in (range(height - 1, -1, -1) if height > 0 else range(-height)):
        row = bmp[54 + y * stride:54 + y * stride + width * 3]
        rgb = bytearray(len(row))
        rgb[0::3], rgb[1::3], rgb[2::3] = row[2::3], row[1::3], row[0::3]
        rows.append(b'\0' + bytes(rgb))
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, abs(height), 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(b''.join(rows), 6)) + chunk(b'IEND', b'')


# The screen a 1280x800 window fits on with its frame and the taskbar.
SCREEN_ROOM = (1360, 900)

# A trickling f-droid.org connection never trips urlopen's per-operation
# timeout: each URL has an overall deadline and a minimum rate, then the next
# listed URL (archive, mirror) is tried; the last URL gets a longer deadline.
DEADLINE = 180
LAST_DEADLINE = 900
PROGRESS_WINDOW = 30
PROGRESS_BYTES = 1 << 20


class Stalled(Exception):
    pass


def copy_with_deadline(response, out, deadline):
    start = time.monotonic()
    window_start, window_bytes = start, 0
    for block in iter(lambda: response.read(1 << 16), b''):
        out.write(block)
        window_bytes += len(block)
        now = time.monotonic()
        if now - start > deadline:
            raise Stalled('not complete after %d s' % deadline)
        if now - window_start >= PROGRESS_WINDOW:
            if window_bytes < PROGRESS_BYTES:
                raise Stalled('%d bytes in %d s' % (window_bytes, now - window_start))
            window_start, window_bytes = now, 0


def unpack(app, target):
    """An APK that comes inside a larger pinned ZIP (Chromium's own builds): the ZIP is checked, then the APK takes its place."""
    archive = app.get('archive')
    if not archive:
        return
    whole = target.with_suffix('.zip')
    os.replace(target, whole)
    try:
        if whole.stat().st_size == archive['bytes'] and sha(whole) == archive['sha256']:
            with zipfile.ZipFile(whole) as z, z.open(archive['member']) as source, open(target, 'wb') as out:
                shutil.copyfileobj(source, out, 1 << 20)
        else:
            target.write_bytes(b'')
    finally:
        whole.unlink()


def fetch(app, target):
    """The pinned APK from its URLs; HTTP 429/503 are retried with a pause."""
    errors = []
    for url in app['urls']:
        for attempt in range(3):
            try:
                request = urllib.request.Request(url, headers={'User-Agent': 'androdos-ci'})
                with urllib.request.urlopen(request, timeout=60) as response, open(target, 'wb') as out:
                    copy_with_deadline(response, out, LAST_DEADLINE if url == app['urls'][-1] else DEADLINE)
                unpack(app, target)
                if target.stat().st_size == app['bytes'] and sha(target) == app['sha256']:
                    return url, errors
                errors.append('pinned size or SHA-256 mismatch from ' + url)
                break
            except Stalled as error:
                errors.append('stalled (%s) from %s' % (error, url))
                break  # the next listed URL
            except urllib.error.HTTPError as error:
                errors.append('HTTP %d from %s' % (error.code, url))
                if error.code not in (429, 500, 502, 503, 504):
                    break
            except Exception as error:
                errors.append('%s from %s' % (type(error).__name__, url))
            time.sleep(20 * (attempt + 1))
    return None, errors


def whatsapp_fetch(pin, verified, target):
    """The official APK from whatsapp.com's download page, accepted only with
    the SHA-256 the Linux job verified against WhatsApp's signing lineage."""
    request = urllib.request.Request(pin['page'], headers={'User-Agent': 'androdos-ci'})
    page = urllib.request.urlopen(request, timeout=120).read().decode('utf-8', 'replace')
    links = sorted(set(l.replace('&amp;', '&') for l in re.findall(r'https://scontent\.whatsapp\.net/[^"\'\s<>]+\.apk[^"\'\s<>]*', page)))
    require(links, 'No official APK link on the WhatsApp download page')
    with urllib.request.urlopen(urllib.request.Request(links[0], headers={'User-Agent': 'androdos-ci'}), timeout=600) as response, open(target, 'wb') as out:
        shutil.copyfileobj(response, out, 1 << 20)
    require(target.stat().st_size == verified['bytes'] and sha(target) == verified['sha256'], 'WhatsApp APK differs from the one the Linux job verified (updated meanwhile?)')


def log_value(stderr, prefix, key):
    for line in stderr.splitlines():
        if line.startswith(prefix):
            m = re.search(r'\b%s=(\d+)' % key, line)
            if m:
                return int(m.group(1))
    return None


def webview_sane(proof):
    """No WebView (the one-process job), or WebView2 started as the WebView
    gate requires: the job widened to 16, every admitted process in the
    app's AppContainer, none killed."""
    w = (proof or {}).get('webview')
    if not isinstance(w, dict):
        return False, 'no webview proof'
    if w.get('requested') is False and w.get('widened') is False and w.get('job_process_limit') == 1 and not w.get('killed') and w.get('allowed_processes') == 0:
        return True, 'none'
    if w.get('requested') is True and w.get('widened') is True and w.get('job_process_limit') == 16 and \
            w.get('allowed_in_app_container') == w.get('allowed_processes') and not w.get('killed') and not w.get('unverifiable'):
        return True, 'webview2'
    return False, json.dumps(w)[:400]


def translated(stderr):
    """The ABI of the app's native code when the ARM translator runs it (docs/ARM-TRANSLATION.md), else None."""
    found = re.search(r'^ANDRODOS_APP_ABI=(\S+) translated=1\s*$', stderr, re.M)
    return found.group(1) if found else None


def wanted_abi(abis):
    """The code of an app that the engine chooses, where it has to be translated (HostAppAbi.java)."""
    return None if not abis or 'x86_64' in abis else next((a for a in ('arm64-v8a', 'armeabi-v7a', 'armeabi') if a in abis), None)


def smoke_verdict(app_record, run, stderr, limits, image_expected, step_count=len(SMOKE), want_abi=None):
    """The smoke checks of one pass, from run_once's record and the log."""
    proof = run.get('proof') or {}
    clocks = log_value(stderr, 'ANDRODOS_CLOCKS', 'uptime_ms')
    first = log_value(stderr, 'ANDRODOS_FIRST_FRAME', 'uptime_ms')
    first_frame_ms = first - clocks if clocks is not None and first is not None else None
    dispatched = sum(1 for l in stderr.splitlines() if l.startswith('ANDRODOS_INPUT=dispatch ') and ' receiver=1 event=1' in l)
    steps = run.get('steps') or []
    web_ok, web_kind = webview_sane(proof)
    checks = {
        'window': bool(run.get('window_seconds')) and run['window_seconds'] <= limits['window_seconds'],
        'first_frame': first_frame_ms is not None and first_frame_ms <= limits['first_frame_ms'],
        'drawn': (run.get('colors') or 0) > 2,
        'steps_ok': len(steps) == step_count and not any(s.get('error') for s in steps),
        # A click is a down and an up; the key a down and an up.
        'input_ok': dispatched >= 3,
        'exit': run.get('exit') == 0,
        'no_native_fault': not run.get('crash'),
        # The user is not told of a fault after they closed the app (HostTask.endAfterFailure); this test is.
        'no_close_fault': 'ANDRODOS_CLOSE_EXCEPTION=' not in stderr,
        'proof_passed': proof.get('passed') is True,
        'app_ran_and_closed': proof.get('app_ran_and_closed') is True,
        'appcontainer': proof.get('appcontainer') == 1 and proof.get('host_read') == -5,
        'fresh_profile': proof.get('data_existing') is False and proof.get('profile_created') is True,
        'guest_paths_ok': run.get('guest_paths_ok') is True,
        'webview_ok': web_ok,
        'host_calls_ok': run.get('host_calls_ok') is True,
        'gpu_checks': (run.get('gpu') or {}).get('passed') is True,
        'boot_image_and_jit': not image_expected or (proof.get('boot_image') is True and run.get('boot_image_used') and (run.get('jit') or {}).get('passed') is True),
        'native_ok': not app_record.get('native_failures'),
        # An app without x86_64 code runs by its ARM code, and so does one that was asked to.
        'abi_ok': translated(stderr) == want_abi,
        'no_harness_error': not run.get('error') and not run.get('timeout'),
    }
    return {'passed': all(checks.values()), 'checks': checks, 'first_frame_ms': first_frame_ms,
            'first_frame_over_limit': first_frame_ms is not None and first_frame_ms > limits['first_frame_ms'],
            'input_dispatched': dispatched, 'input_ok': checks['input_ok'], 'webview': web_kind}


def compress_captures(out, prefix):
    """BMP captures as PNG; JIT code dumps removed (the code gate already read them)."""
    for f in sorted(out.glob(prefix + '*.bmp')):
        try:
            f.with_suffix('.png').write_bytes(png(f.read_bytes()))
        except Exception:
            pass
        f.unlink()
    for f in out.glob(prefix + '*-jit-code.bin'):
        f.unlink()


def run_app(app, args, ctx, out):
    """Every pass of one app; returns its matrix row."""
    row = {k: app.get(k) for k in ('id', 'name', 'area', 'version_name', 'version_code', 'abis', 'abi_class', 'sha256')}
    row['steps'] = app.get('steps', [])  # after the smoke steps (1280x800 window)
    row['passes'] = {}
    arm_abi = wanted_abi(app.get('abis'))  # docs/ARM-TRANSLATION.md, "Which code runs"
    apk = out / app['file']
    try:
        if app.get('closed_source') == 'whatsapp':
            whatsapp_fetch(app['pin'], app['verified'], apk)
            source = 'whatsapp.com'
        else:
            require(app['sha256'] in ctx['verified'], 'not verified by the Linux job (apksigner)')
            source, errors = fetch(app, apk)
            require(source, 'not fetched: %s' % '; '.join(errors[-4:]))
        row['source'] = source
    except Exception as error:
        for mode in ctx['modes']:
            row['passes'][mode] = {'passed': False, 'infrastructure': str(error),
                                   **classifier.classify({'infrastructure': str(error)}, '', app.get('abis', []))}
        return row
    spec = {'id': app['id'], 'file': app['file'], 'urls': [], 'bytes': apk.stat().st_size, 'sha256': sha(apk), 'version_code': app['version_code'],
            'runs': [{'scenario': SMOKE + app.get('steps', []), 'settle_seconds': app.get('settle_seconds', 180), 'composed': app.get('composed', False), 'internet': app.get('internet', False)}], 'required': False, 'native_expect': [], 'expect_files': {}}
    try:
        for mode in ctx['modes']:
            started = time.time()
            forced = mode.endswith('-arm64')
            draw, label = mode[:-len('-arm64')] if forced else mode, 'arm64' if forced else ''
            spec['runs'][0]['abi'] = 'arm64-v8a' if forced else None
            try:
                record = appwin.run(spec, ctx['engine'], ctx['runtime'], ctx['framework'], out, ctx['ui'], draw, ctx['gpu_built'], 0, label)
            except Exception as error:
                reason = '%s: %s' % (type(error).__name__, error)
                row['passes'][mode] = {'passed': False, 'error': reason, 'class': 'other', 'reason': 'harness: ' + reason[:300], 'lines': []}
                continue
            run = record['runs'][0] if record.get('runs') else {}
            name = '%s-%s%srun1' % (app['id'], label + '-' if label else '', 'gpu-' if draw == 'gpu' else '')
            log = out / (name + '.stderr.log')
            stderr = log.read_text(encoding='utf-8', errors='replace') if log.is_file() else ''
            verdict = smoke_verdict(record, run, stderr, ctx['limits'], ctx['image_expected'], len(spec['runs'][0]['scenario']), 'arm64-v8a' if forced else arm_abi)
            verdict['run'] = run
            verdict.update(classifier.classify(verdict, stderr, app.get('abis', []), ctx['limits']))
            verdict.pop('run')
            # What the classifier read of run_once's record, kept for reclassifying from the log later.
            verdict['run_summary'] = {'window_seconds': run.get('window_seconds'), 'colors': run.get('colors'), 'exit': run.get('exit'), 'timeout': run.get('timeout'),
                                      'error': run.get('error'), 'guest_paths_ok': run.get('guest_paths_ok'), 'guest_paths_error': run.get('guest_paths_error'),
                                      'crash': run.get('crash'), 'gpu': {k: (run.get('gpu') or {}).get(k) for k in ('passed', 'error', 'software_windows')},
                                      'jit': {k: (run.get('jit') or {}).get(k) for k in ('passed', 'status')}}
            verdict.update({'seconds': round(time.time() - started, 1), 'window_seconds': run.get('window_seconds'), 'colors': run.get('colors'),
                            'exit': run.get('exit'), 'resources': run.get('resources'), 'native_loaded': record.get('native_loaded', [])[:8],
                            'native_failures': record.get('native_failures', [])[:8], 'crash': (run.get('crash') or {}).get('summary'),
                            'activity_result': next((l[:300] for l in run.get('lines', []) if l.startswith('ANDRODOS_ACTIVITY_RESULT')), None),
                            'data_files': run.get('data_files'), 'disk': record.get('disk'), 'log': log.name})
            # Owner decision, 15 December 2026: windows that asked for software
            # drawing (component, reason, software frames), listed, not counted.
            if (run.get('gpu') or {}).get('software_windows'):
                verdict['software_windows'] = run['gpu']['software_windows']
            verdict['translated'] = translated(stderr)
            verdict['steps_seen'] = [{k: s.get(k) for k in ('name', 'changed', 'error') if s.get(k) is not None} for s in run.get('steps') or []]
            row['passes'][mode] = verdict
            compress_captures(out, name)
            print(json.dumps({'app': app['id'], 'mode': mode, 'passed': verdict['passed'], 'class': verdict['class'], 'reason': verdict['reason']}, ensure_ascii=False), flush=True)
    finally:
        apk.unlink(missing_ok=True)
    return row


def required_failures(rows, regression):
    """The apps of this shard that the lock requires and that did not pass."""
    return ['%s (%s)' % (r['id'], ','.join('%s:%s' % (m, p.get('class')) for m, p in r['passes'].items() if not p.get('passed')))
            for r in rows if r['id'] in regression and not r['passed']]


def main():
    global appwin
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'output', 'resource-fixture', 'bionic', 'verified']:
        p.add_argument('--' + n, required=True)
    p.add_argument('--lock', default=str(ROOT / 'art/framework/app-matrix.lock.json'))
    p.add_argument('--angle', help='angle-windows-build.py output: adds the GPU (WARP) pass')
    p.add_argument('--webview-provider')
    p.add_argument('--webview-bridge')
    p.add_argument('--shard', type=int, default=0)
    p.add_argument('--shards', type=int, default=1)
    p.add_argument('--regression', action='store_true', help='Only the lock\'s regression apps; every pass must pass (the gate)')
    p.add_argument('--require-regression', action='store_true', help='All apps run; those of the lock\'s regression list must pass every pass')
    p.add_argument('--whatsapp', action='store_true', help='Also run the official WhatsApp APK the Linux job verified (shard 0 only)')
    p.add_argument('--compare-arm64', action='store_true', help='Only the lock\'s apps that ship x86_64 and arm64-v8a: each by its x86_64 code and by its arm64-v8a code (docs/ARM-TRANSLATION.md)')
    p.add_argument('--host', default=os.environ.get('ImageOS', ''))
    p.add_argument('--symbols', nargs='*', default=[])
    a = p.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ['amd64', 'x86_64'], 'Actual Windows x64 required')
    require(bool(a.webview_provider) == bool(a.webview_bridge), 'The WebView provider and its library go together')
    appwin = load('app_windows_run', 'scripts/app-windows-run.py')
    tests = appwin.tests
    appwin.SYMBOLIZER = tests.crash_symbols(a.symbols)
    appwin.WINDOW_SECONDS = json.loads(Path(a.lock).read_text())['smoke']['window_seconds']
    lock = json.loads(Path(a.lock).read_text())
    limits = lock['smoke']
    verified_report = json.loads(Path(a.verified).read_text())
    verified = {r['sha256'] for r in verified_report['apps'] if r.get('verified')}
    apps = [x for x in lock['apps'] if not a.regression or x['id'] in lock.get('regression', [])]
    named = set(os.environ.get('ONLY_APPS', '').replace(',', ' ').split()) & {x['id'] for x in apps}  # a diagnosis of some apps
    if named and not a.regression:
        apps = [x for x in apps if x['id'] in named]
    if a.compare_arm64:
        apps = [x for x in apps if {'x86_64', 'arm64-v8a'} <= set(x['abis'])]
    apps = [x for i, x in enumerate(apps) if i % a.shards == a.shard]
    if a.whatsapp and a.shard == 0 and not a.regression:
        w = verified_report.get('whatsapp') or {}
        pin = lock['closed_source']['whatsapp']
        apps.append({'id': 'com.whatsapp', 'name': 'WhatsApp (official APK, CI comparison only)', 'area': 'closed source: chat (FCM push, Play services)',
                     'file': 'WhatsApp.apk', 'version_name': w.get('version_name'), 'version_code': w.get('version_code'), 'abis': w.get('abis', []),
                     'abi_class': classifier.static_abi(w.get('abis', [])), 'sha256': w.get('sha256'), 'closed_source': 'whatsapp', 'pin': pin, 'verified': w})
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    native = Path(a.native_build).resolve()
    manifest = json.loads((Path(a.framework) / 'report.json').read_text())
    framework = Path(a.framework).resolve() / manifest['output']['file']
    require(sha(framework) == manifest['output']['sha256'], 'Changed Framework candidate')
    fixture = Path(a.resource_fixture).resolve()
    fixture_report = json.loads((fixture / 'report.json').read_text())
    font_apk = fixture / 'resource-fixture.apk'
    require(fixture_report['official_apk_v2_verified'] and fixture_report['apk']['sha256'] == sha(font_apk), 'Changed signed resource APK')
    system = native / 'runtime/system'
    runtime = native / 'runtime'
    result = {'host': a.host, 'windows': platform.platform(), 'shard': a.shard, 'shards': a.shards, 'regression': a.regression,
              'lock_sha256': sha(a.lock), 'limits': limits, 'modes': ['cpu', 'cpu-arm64'] if a.compare_arm64 else ['cpu', 'gpu'] if a.angle else ['cpu'], 'apps': []}

    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')

    # The runners' desktop is 1024x768, and the desktop composes sometimes the
    # whole of a GPU window that is larger and sometimes only the part on the
    # screen (gate 51357888714: Open Surge's pause menu was outside the picture).
    # With room for the whole window the pictures show, and the steps' changes
    # measure, all of it.
    screen = load('fidelity_windows_tests', 'scripts/fidelity-windows-tests.py').DisplayScale()
    result['screen_before'] = [screen.user.GetSystemMetrics(0), screen.user.GetSystemMetrics(1)]
    if result['screen_before'][0] < SCREEN_ROOM[0] or result['screen_before'][1] < SCREEN_ROOM[1]:
        result['screen_raised'] = screen.raise_resolution(SCREEN_ROOM)
        time.sleep(3)
    result['screen'] = [screen.user.GetSystemMetrics(0), screen.user.GetSystemMetrics(1)]
    print(json.dumps({k: v for k, v in result.items() if k.startswith('screen')}), flush=True)
    try:
        result['system_font_files'] = len(tests.stage_system_fonts(system, font_apk))
        tests.stage_system_bionic(system, Path(a.bionic).resolve())
        if a.webview_provider:
            tests.stage_webview_provider(system, Path(a.webview_provider).resolve(), Path(a.webview_bridge).resolve(), Path(a.framework).resolve())
        if a.angle:
            result['angle'] = appwin.stage_angle(Path(a.angle).resolve(), runtime)
        else:
            require(not (runtime / 'libEGL.dll').exists() and not (runtime / 'libGLESv2.dll').exists(), 'Unverified ANGLE in runtime bundle')
        ctx = {'engine': Path(a.engine).resolve(), 'runtime': runtime, 'framework': framework, 'ui': SmokeUser(tests.ProductRunUser(), limits['window_seconds']),
               'modes': result['modes'], 'gpu_built': bool(a.angle), 'limits': limits, 'verified': verified,
               'image_expected': (runtime / 'boot/boot-image.sha256').is_file()}
        for app in apps:
            row = run_app(app, a, ctx, out)
            row['passed'] = all(p.get('passed') for p in row['passes'].values())
            result['apps'].append(row)
            save()
        result['passed'] = all(r['passed'] for r in result['apps'])
    finally:
        screen.restore_resolution()
        shutil.rmtree(system, ignore_errors=True)
        for name in ['libEGL.dll', 'libGLESv2.dll']:
            (runtime / name).unlink(missing_ok=True)
        for f in out.glob('*.apk'):
            f.unlink()
        save()
    if a.compare_arm64:
        # The question of this run: does an app that works by its x86_64 code work by its arm64 code?
        differ = [r['id'] for r in result['apps'] if r['passes'].get('cpu', {}).get('passed') and not r['passes'].get('cpu-arm64', {}).get('passed')]
        result['compare_arm64'] = {'both': sum(1 for r in result['apps'] if r['passed']), 'only_x86_64': differ,
                                   'only_arm64': [r['id'] for r in result['apps'] if not r['passes'].get('cpu', {}).get('passed') and r['passes'].get('cpu-arm64', {}).get('passed')]}
        save()
        print(json.dumps(result['compare_arm64']))
    print(json.dumps({'shard': a.shard, 'apps': len(result['apps']), 'passed': sum(1 for r in result['apps'] if r['passed'])}))
    if a.regression:
        require(result['passed'] and result['apps'], 'Regression apps failed: %s' % ', '.join(
            '%s (%s)' % (r['id'], ','.join('%s:%s' % (m, p.get('class')) for m, p in r['passes'].items() if not p.get('passed'))) for r in result['apps'] if not r['passed']))
    if a.require_regression:
        failed = required_failures(result['apps'], lock['regression'])
        require(not failed, 'Required apps failed: %s' % ', '.join(failed))


if __name__ == '__main__':
    main()
