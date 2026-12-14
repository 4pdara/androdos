"""Split APK install on Windows (art/framework/SPLIT-APK.md): the signed split
fixture (samples/art-split, built in CI by scripts/split-apk-fixture.py) run
by run-app from a folder holding base.apk and its splits, as a phone stores
an app installed from Google Play, inside its AppContainer, driven from
outside as a user does.

The accepted set (base.apk, split_config.mdpi.apk, split_config.iw.apk,
split_config.x86_64.apk, split_feature.apk) must run to a clean close with:
- the engine's install line: the original parsers accepted the set (its
  four split names, the signer verified);
- the app's own view (split.txt): ApplicationInfo.splitNames,
  splitSourceDirs and splitPublicSourceDirs (guest paths, the parser's split
  order) from its context and from PackageManager, PackageInfo.splitNames,
  the native library directory holding libsplitnative.so (extracted from
  the ABI split), the class loader naming split_feature.apk;
- the window, read back from outside: the Hebrew string of the language
  split (blue text), the density split's drawable (its exact colour; the
  drawable has no value in the base), the value computed by the ABI split's
  JNI library (green text: libsplitnative x86_64 sum=5050, natives
  registered with MAKE_JNI_NATIVE_METHOD), and the feature split's class
  (red text), each where the app laid it out and with the text the app set.

Each negative set must be refused before any app code runs, with no window,
a failed launch (run-app exits non-zero without a passing proof), and one ANDRODOS_PACKAGE_INSTALL_REFUSED line carrying the
original PackageManager's status and message: a split signed with another
key, a split with another versionCode, the splits without their base, and
the set without the ABI split the base requires.

No log may show a heap corruption (0xC0000374) or an engine fault.
"""
import argparse, importlib.util, json, os, platform, re, shutil, subprocess, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('framework_windows_tests', ROOT / 'scripts/framework-windows-tests.py')
tests = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tests)
require, sha = tests.require, tests.sha

APP_ID = 'com.androdos.splitfixture'
SPLIT_NAMES = ['config.iw', 'config.mdpi', 'config.x86_64', 'feature']
SPLIT_FILES = ['split_config.iw.apk', 'split_config.mdpi.apk', 'split_config.x86_64.apk', 'split_feature.apk']
GREETING = 'שלום מפיצול השפה'  # "שלום מפיצול השפה"
NATIVE = 'libsplitnative x86_64 sum=5050'
FEATURE = 'feature split class FeatureGreeter'
# The rows' text colours (SplitActivity) and the swatch's colour (split-apk-fixture.py).
COLORS = {'greeting': (0, 0, 255), 'native': (0, 160, 0), 'feature': (255, 0, 0)}
SWATCH = (0x12, 0x9a, 0x6b)
# What each negative set must be refused with: PackageManager's status and
# parts of its message (the file order of a directory listing decides which
# APK a version mismatch names first).
NEGATIVE = {
    'negative-signature': ('INSTALL_PARSE_FAILED_INCONSISTENT_CERTIFICATES', ['/data/app/%s/split_config.mdpi.apk has mismatched certificates' % APP_ID]),
    'negative-version': ('INSTALL_PARSE_FAILED_BAD_MANIFEST', ['Inconsistent version ', ' in /data/app/%s/' % APP_ID]),
    'negative-missing-base': ('INSTALL_PARSE_FAILED_BAD_MANIFEST', ['Missing base APK in /data/app/' + APP_ID]),
    'negative-missing-abi': ('INSTALL_FAILED_MISSING_SPLIT', ['Missing split for ' + APP_ID]),
}
FAULTS = re.compile(r'c0000374|ANDRODOS_(ENGINE_FAULT|ART_CRASH|ENGINE_CRASH)', re.I)


def bmp_pixel(bmp, x, y):
    width = int.from_bytes(bmp[18:22], 'little', signed=True)
    height = int.from_bytes(bmp[22:26], 'little', signed=True)
    if x < 0 or y < 0 or x >= width or y >= abs(height):
        return None
    stride = (width * 3 + 3) & ~3
    row = abs(height) - 1 - y if height > 0 else y
    at = 54 + row * stride + x * 3
    return (bmp[at + 2], bmp[at + 1], bmp[at])


def close_to(pixel, color, tolerance):
    return pixel is not None and all(abs(a - b) <= tolerance for a, b in zip(pixel, color))


def read_report(path):
    rows = {}
    if path.is_file():
        for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
            if '=' in line:
                key, value = line.split('=', 1)
                rows.setdefault(key, []).append(value)
    return rows


def wait(condition, timeout, step=0.5):
    end = time.time() + timeout
    while time.time() < end:
        if condition():
            return True
        time.sleep(step)
    return condition()


def run(name, engine, runtime, install, framework, out, ui, accepted):
    """One run-app process over a fresh profile: `install` is the folder."""
    root = Path(tempfile.gettempdir()) / 'AndroDos split שלום'
    profile = 'AndroDos.App.' + APP_ID
    shutil.rmtree(root, ignore_errors=True)
    tests.delete_app_profile(profile)
    files = root / APP_ID / 'first/user/0' / APP_ID / 'files'
    env = dict(os.environ)
    for variable in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST'):
        env.pop(variable, None)
    record = {'run': name, 'install': sorted(f.name for f in install.iterdir())}
    started = time.time()
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(install), str(framework), sha(framework), str(root), APP_ID],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
    output = {}
    readers = [threading.Thread(target=lambda key, stream: output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
               for key, stream in [('stdout', proc.stdout), ('stderr', proc.stderr)]]
    for reader in readers:
        reader.start()
    try:
        if accepted:
            h = ui.window(420)
            require(h, name + ': no app window')
            record['window_seconds'] = round(time.time() - started, 1)
            record['done'] = wait(lambda: (files / 'done.txt').is_file() or proc.poll() is not None, 180) and (files / 'done.txt').is_file()
            record['split'] = read_report(files / 'split.txt')
            time.sleep(1)
            shot = ui.capture(h)
            (out / (name + '-window.bmp')).write_bytes(shot)
            record['window_size'] = list(ui.size(h))
            record['window'] = window_facts(shot, record['split'])
            h = ui.window(5) or h
            if proc.poll() is None:
                ui.close(h)
            proc.wait(timeout=180)
        else:
            # Refused before any app code runs: the process ends by itself, no window.
            end = time.time() + 300
            while time.time() < end and proc.poll() is None:
                if ui.window(0.5):
                    record['window_appeared'] = True
                    break
            if proc.poll() is None and record.get('window_appeared'):
                ui.close(ui.window(1))
            proc.wait(timeout=120)
            record['window_appeared'] = record.get('window_appeared', False)
            record['seconds'] = round(time.time() - started, 1)
    except Exception as error:
        record['error'] = '%s: %s' % (type(error).__name__, error)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        private = tests.host_private_strings(root)
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
    record['exit'] = proc.returncode
    stderr = output.get('stderr', '')
    (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
    (out / (name + '.stdout.log')).write_text(output.get('stdout', ''), encoding='utf-8')
    try:
        record['proof'] = json.loads(output.get('stdout', '') or 'null')
    except ValueError:
        record['proof'] = None
    lines = stderr.splitlines()
    record['child_failed'] = any(l.startswith('AppContainer child exit ') for l in lines)
    record['installed'] = [l for l in lines if l.startswith('ANDRODOS_PACKAGE_INSTALLED ')]
    record['refused'] = [l for l in lines if l.startswith('ANDRODOS_PACKAGE_INSTALL_REFUSED ')]
    record['apks_line'] = [l for l in lines if l.startswith('ANDRODOS_APP_APKS=')]
    record['app_paths_lines'] = len([l for l in lines if l.startswith('ANDRODOS_APP_PATHS ')])
    record['native_loaded'] = sorted({m.group(1) for m in re.finditer(r'ANDRODOS_APP_NATIVE loaded (\S+\.so)', stderr)})
    record['faults'] = [l[:200] for l in lines if FAULTS.search(l)][:5] + (['stdout: ' + output['stdout'][:200]] if FAULTS.search(output.get('stdout', '')) else [])
    if accepted:
        try:
            record['app_paths'] = tests.require_guest_paths(stderr, name, private, APP_ID)
            record['guest_paths_ok'] = True
        except RuntimeError as error:
            record['guest_paths_ok'] = False
            record['guest_paths_error'] = str(error)
    else:
        leaked = [l for l in lines if any(s.lower() in l.lower() for s in private)]
        record['host_paths_in_log'] = leaked[:5]
    return record


def window_facts(shot, split):
    """Each row in the window, where the app reported it (client coordinates)."""
    facts = {}
    for row in ('greeting', 'swatch', 'native', 'feature'):
        rect = (split.get(row + '_rect') or [''])[-1].split(',')
        if len(rect) != 4:
            facts[row] = {'rect': None}
            continue
        x, y, w, h = map(int, rect)
        fact = {'rect': [x, y, w, h]}
        if row == 'swatch':
            fact['centre'] = bmp_pixel(shot, x + w // 2, y + h // 2)
            fact['corners'] = [bmp_pixel(shot, x + 4, y + 4), bmp_pixel(shot, x + w - 5, y + h - 5)]
        else:
            color = COLORS[row]
            fact['color_pixels'] = sum(1 for yy in range(y, y + h) for xx in range(x, x + w) if close_to(bmp_pixel(shot, xx, yy), color, 48))
            others = [c for k, c in COLORS.items() if k != row]
            fact['other_color_pixels'] = sum(1 for yy in range(y, y + h, 2) for xx in range(x, x + w, 2)
                                             if any(close_to(bmp_pixel(shot, xx, yy), c, 48) for c in others))
        facts[row] = fact
    # The layout's white beside the swatch (the he-IL layout is right to left).
    rect = (facts.get('swatch') or {}).get('rect')
    if rect:
        x, y, w, h = rect
        facts['background'] = bmp_pixel(shot, x - 12 if x >= 40 else x + w + 12, y + h // 2)
    return facts


def check_accepted(record, failures):
    name = record['run']
    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    proof = record.get('proof') or {}
    need(not record.get('error'), 'driver error %s' % record.get('error'))
    need(record.get('exit') == 0 and proof.get('passed') is True and proof.get('app_ran_and_closed') is True, 'the app did not run and close cleanly')
    need(proof.get('appcontainer') == 1 and proof.get('host_read') == -5, 'not isolated in its AppContainer')
    need(proof.get('apks') == 5 and record['apks_line'] == ['ANDRODOS_APP_APKS=5'], 'the engine did not place five APKs: %r %r' % (proof.get('apks'), record['apks_line']))
    need(len(record['installed']) == 1 and ' splits=' + ','.join(SPLIT_NAMES) + ' ' in record['installed'][0] + ' '
         and ' versionCode=7 ' in record['installed'][0] and record['installed'][0].endswith(' certificates=1')
         and ' base=/data/app/%s/base.apk ' % APP_ID in record['installed'][0], 'install line %r' % record['installed'])
    need(not record['refused'], 'refused: %r' % record['refused'])
    need(not record['faults'], 'faults in the log: %r' % record['faults'])
    need(record.get('guest_paths_ok'), 'guest paths: %s' % record.get('guest_paths_error'))
    need(record.get('done') is True, 'the fixture did not finish its report')
    s = record.get('split') or {}
    one = lambda key: (s.get(key) or [None])[-1]
    need('error' not in s, 'the app reported errors: %r' % s.get('error'))
    need(one('greeting') == GREETING, 'greeting %r (the language split\'s Hebrew string)' % one('greeting'))
    need(one('drawable_size') == '48x48' and one('drawable_pixel') == 'ff%02x%02x%02x' % SWATCH, 'density split drawable %r %r' % (one('drawable_size'), one('drawable_pixel')))
    need(one('native') == NATIVE, 'native value %r' % one('native'))
    need(one('feature') == FEATURE, 'feature class %r' % one('feature'))
    for key, text in (('greeting_shown', GREETING), ('native_shown', NATIVE), ('feature_shown', FEATURE)):
        need(one(key) == 'true ' + text, '%s %r' % (key, one(key)))
    names = '[' + ', '.join(SPLIT_NAMES) + ']'
    paths = '[' + ', '.join('/data/app/%s/%s' % (APP_ID, f) for f in SPLIT_FILES) + ']'
    need(one('source_dir') == '/data/app/%s/base.apk' % APP_ID, 'sourceDir %r' % one('source_dir'))
    for key, value in (('split_names', names), ('split_source_dirs', paths), ('split_public_source_dirs', paths),
                       ('pm_split_source_dirs', paths), ('pm_split_names', names), ('pm_package_split_names', names), ('pm_version_code', '7')):
        need(one(key) == value, '%s %r, expected %r' % (key, one(key), value))
    need(one('native_library_dir') == '/data/user/0/%s/lib [libsplitnative.so]' % APP_ID, 'native library directory %r' % one('native_library_dir'))
    need('/data/app/%s/split_feature.apk' % APP_ID in (one('class_loader') or '') and '/data/app/%s/base.apk' % APP_ID in (one('class_loader') or ''),
         'class loader %r' % one('class_loader'))
    need(record['native_loaded'] == [] or any('libsplitnative.so' in n for n in record['native_loaded']), 'native libraries loaded %r' % record['native_loaded'])
    # The window as the desktop has it.
    w = record.get('window') or {}
    width, height = record.get('window_size') or (0, 0)
    for row in ('greeting', 'swatch', 'native', 'feature'):
        rect = (w.get(row) or {}).get('rect')
        need(rect and rect[2] > 0 and rect[3] > 0 and rect[0] + rect[2] <= width and rect[1] + rect[3] <= height, '%s not inside the window: %r (%dx%d)' % (row, rect, width, height))
    sw = w.get('swatch') or {}
    need(close_to(sw.get('centre'), SWATCH, 6) and all(close_to(c, SWATCH, 6) for c in sw.get('corners') or [None]),
         'the density split\'s drawable in the window %r %r' % (sw.get('centre'), sw.get('corners')))
    for row in ('greeting', 'native', 'feature'):
        f = w.get(row) or {}
        need((f.get('color_pixels') or 0) >= 40 and (f.get('other_color_pixels') or 0) == 0,
             '%s text in the window: %r pixels of its colour, %r of the others' % (row, f.get('color_pixels'), f.get('other_color_pixels')))
    need(close_to(w.get('background'), (255, 255, 255), 8), 'the window beside the swatch %r' % (w.get('background'),))


def check_refused(record, failures):
    name = record['run']
    error, parts = NEGATIVE[name]
    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    proof = record.get('proof') or {}
    need(not record.get('error'), 'driver error %s' % record.get('error'))
    # The launch ends as any failed app start: the app process exits with an
    # error before its proof (run-app: "AppContainer child exit 3", exit 1,
    # no proof), or a proof that did not pass.
    need(record.get('exit') not in (0, None) and (record.get('proof') is None and record.get('child_failed') or proof.get('passed') is False),
         'the set was not refused: exit %r proof %r' % (record.get('exit'), record.get('proof')))
    need(record.get('window_appeared') is False, 'a window appeared')
    need(record['app_paths_lines'] == 0 and not record['installed'], 'app code ran: %r' % record['installed'])
    need(len(record['refused']) == 1, 'expected one refusal line, got %r' % record['refused'])
    if record['refused']:
        line = record['refused'][0]
        need(line.startswith('ANDRODOS_PACKAGE_INSTALL_REFUSED error=%s message=' % error) and all(p in line for p in parts),
             'refusal %r, expected %s with %r' % (line, error, parts))
    need(not record['faults'], 'faults in the log: %r' % record['faults'])
    need(not record.get('host_paths_in_log'), 'host paths in the log: %r' % record.get('host_paths_in_log'))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'output']:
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
    require((native / 'runtime/AndroDosFrameworkResources.dll').exists(), 'The split fixture needs the resource provider (resource_probe)')
    require(not (native / 'runtime/libEGL.dll').exists() and not (native / 'runtime/libGLESv2.dll').exists(), 'Unverified ANGLE in runtime bundle')
    fixture = Path(a.resource_fixture).resolve()
    fixture_report = json.loads((fixture / 'report.json').read_text())
    font_apk = fixture / 'resource-fixture.apk'
    require(fixture_report['official_apk_v2_verified'] and fixture_report['apk']['sha256'] == sha(font_apk), 'Changed signed resource APK')
    split_dir = fixture / 'split'
    split_report = json.loads((split_dir / 'report.json').read_text())
    require(split_report['official_apk_v2_verified'] and split_report['package'] == APP_ID, 'Unverified split fixture')
    source = ROOT / 'samples/art-split'
    require(sorted(split_report['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)} for f in source.rglob('*') if f.is_file()], key=lambda r: r['file']),
            'Changed split fixture sources')
    for name, rows in split_report['sets'].items():
        present = sorted(f.name for f in (split_dir / name).iterdir())
        require(present == sorted(r['file'] for r in rows), 'Unexpected files in the %s set: %r' % (name, present))
        for row in rows:
            require(sha(split_dir / name / row['file']) == row['sha256'], 'Changed signed split fixture APK: %s/%s' % (name, row['file']))
    require(split_report['sets']['set'] and sorted(r['file'] for r in split_report['sets']['set']) == sorted(['base.apk'] + SPLIT_FILES), 'The accepted set is not base.apk with its four splits')
    require(sorted(split_report['negative']) == sorted(NEGATIVE), 'The fixture\'s negative sets are not the gate\'s')
    system = native / 'runtime/system'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture': {k: split_report[k] for k in ('certificate_sha256', 'other_certificate_sha256', 'sets', 'native_library', 'nativehelper')},
              'runs': [], 'failures': []}
    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    ui = tests.ProductRunUser()
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        save()
        for name in ['set'] + list(NEGATIVE):
            accepted = name == 'set'
            record = run(name, engine, native / 'runtime', split_dir / name, framework, out, ui, accepted)
            (check_accepted if accepted else check_refused)(record, result['failures'])
            result['runs'].append(record)
            save()
            print(json.dumps({'run': name, 'failures': [f for f in result['failures'] if f.startswith(name + ':')]}, ensure_ascii=False), flush=True)
        result['passed'] = not result['failures'] and len(result['runs']) == 1 + len(NEGATIVE)
    except Exception as error:
        result['failures'].append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        shutil.rmtree(system, ignore_errors=True)
        save()
    require(result['passed'], 'Split APK gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
