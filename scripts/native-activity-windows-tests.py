"""An app written wholly in native code (art/framework/ACTIVITY-HOST.md,
"Activities in native code"): the native activity fixture
(samples/art-native-activity, built in CI by scripts/native-activity-fixture.py)
has no classes.dex; its activity is the framework's android.app.NativeActivity
and its library uses the NDK's native_app_glue, EGL and OpenGL ES 2. run-app
runs it inside its AppContainer, driven from outside as a user plays:

- the app draws blue above black and says what it checked by itself: the
  activity's paths, assets, configuration, Java through its JavaVM, a Looper of
  its own thread and the main thread's, no sensors, window size, EGL;
- a click must reach it as a touch at that place and turn the picture green,
  the letter A as a key and turn it red, Escape as Back, handled by the app;
- the letter R makes the activity again: the old window goes, the state the
  app saved comes back and the picture turns white;
- the letter Q ends the activity with ANativeActivity_finish: a normal end.

Twice: drawn by the CPU presenter, and with the GPU path (ANDRODOS_GPU=warp).
With --abi armeabi-v7a the same app built for 32-bit ARM only, translated
(docs/ARM-TRANSLATION.md).
"""
import argparse, importlib.util, json, os, platform, shutil, tempfile, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'scripts' / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


apps = load('apps_windows_tests', 'apps-windows-tests.py')
pick, app_run, split, tests = apps.pick, apps.app_run, apps.split, apps.tests
require, sha, wait = tests.require, tests.sha, pick.wait

APP_ID = 'com.androdos.nativegame'
CHECKS = ['main_looper', 'activity', 'paths', 'assets', 'java', 'configuration', 'sensors', 'looper', 'window', 'gl', 'window_flags', 'resumed',
          'focus', 'touch', 'key', 'back', 'state_saved', 'window_closed', 'state']
BLUE, GREEN, RED, WHITE, BLACK = (0, 0, 255), (0, 255, 0), (255, 0, 0), (255, 255, 255), (0, 0, 0)
VK_ESCAPE = 0x1B


def play(mode, abi, engine, runtime, apk, framework, root, out, ui):
    """One run of the game; what it said and what was seen."""
    record = {'mode': mode, 'failures': []}
    files = root / APP_ID / 'first/user/0' / APP_ID / 'files'
    def need(ok, what):
        if not ok:
            record['failures'].append('%s: %s' % (mode, what))
        return ok
    def said(key):
        return pick.read_report(files / 'game.txt').get(key)
    shutil.rmtree(root, ignore_errors=True)
    started = time.time()
    proc, output, readers = apps.start(engine, runtime, apk, framework, root, None if mode == 'cpu' else mode, app=APP_ID)
    alive = lambda: proc.poll() is None
    try:
        shown = ui.window(420)
        if not need(shown, 'no app window'):
            return record
        record['window_seconds'] = round(time.time() - started, 1)
        def picture(name, colour):
            """The upper half shows colour, the lower half black."""
            seen = None
            for _ in range(40):
                window = ui.window(5)
                if window is None or not alive():
                    break
                image = ui.capture(window, mode != 'cpu')
                width, height = ui.size(window)
                seen = [split.bmp_pixel(image, width // 2, height * part // 4) for part in (1, 3)]
                if split.close_to(seen[0], colour, 8) and split.close_to(seen[1], BLACK, 8):
                    (out / ('%s-%s.bmp' % (mode, name))).write_bytes(image)
                    record.setdefault('seen', {})[name] = seen
                    return
                time.sleep(0.25)
            need(False, '%s picture: %r' % (name, seen))
        def step(key, what, timeout=60):
            return need(wait(lambda: said(key) or not alive(), timeout) and said(key), what)
        step('window_flags', 'the game did not start', 240)
        picture('start', BLUE)
        shown = ui.window(5)
        if alive() and shown:
            width, height = ui.size(shown)
            ui.click(shown, width // 3, height // 5)
            step('touch', 'the touch did not arrive')
            at = (said('touch_at') or '').split(' of ')[0].split(',')
            need(len(at) == 2 and abs(int(at[0]) - width // 3) <= 1 and abs(int(at[1]) - height // 5) <= 1,
                 'the touch at %r, clicked %d,%d' % (said('touch_at'), width // 3, height // 5))
            picture('touched', GREEN)
            ui.key(shown, ord('A'))
            step('key', 'the key did not arrive')
            picture('key', RED)
            ui.key(shown, VK_ESCAPE)
            step('back', 'Back did not arrive')
            time.sleep(1)
            need(alive() and said('destroyed') is None, 'Back closed the activity the app handled it in')
            ui.key(ui.window(5) or shown, ord('R'))
            step('state', 'the activity was not made again', 90)
            picture('again', WHITE)
            ui.key(ui.window(5) or shown, ord('Q'))
            step('finish', 'the letter Q did not arrive')
        wait(lambda: not alive(), 120)
        need(not alive(), 'the app still runs after ANativeActivity_finish')
    finally:
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        (out / ('%s.stderr.log' % mode)).write_text(output.get('stderr', ''), encoding='utf-8')
        (out / ('%s.stdout.log' % mode)).write_text(output.get('stdout', ''), encoding='utf-8')
        if (files / 'game.txt').is_file():
            shutil.copy(files / 'game.txt', out / ('%s-game.txt' % mode))
    report = record['report'] = pick.read_report(files / 'game.txt')
    for check in CHECKS:
        need(report.get(check) == 'ok', '%s: %r' % (check, report.get(check)))
    need(report.get('running') == '1' and report.get('destroyed'), 'the game did not end its loop: %r' % report.get('destroyed'))
    try:
        proof = json.loads(output.get('stdout', '') or 'null') or {}
    except ValueError:
        proof = {}
    record['exit'] = proc.returncode
    need(proc.returncode == 0 and proof.get('passed') is True and proof.get('appcontainer') == 1, 'run failed: exit %r' % proc.returncode)
    stderr = output.get('stderr', '')
    need(stderr.count('ANDRODOS_NATIVE_ACTIVITY create nativegame_onCreate') == 2, 'the activity was not created twice')
    need(('ANDRODOS_APP_ABI=%s translated=1' % abi in stderr.splitlines()) == (abi != 'x86_64'), 'the app was not run as ' + abi)
    faults = [line[:200] for line in stderr.splitlines() if pick.FAULTS.search(line) or 'unimplemented function called' in line][:5]
    need(not faults, 'faults in the log: %r' % faults)
    return record


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'angle', 'output']:
        p.add_argument('--' + n, required=True)
    p.add_argument('--abi', choices=['x86_64', 'armeabi-v7a'], default='x86_64')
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
    folder = fixture / ('native-activity' if a.abi == 'x86_64' else 'native-activity-arm')
    game = json.loads((folder / 'report.json').read_text())
    apk = folder / game['apk']['file']
    require(game['official_apk_v2_verified'] and game['apk']['package'] == APP_ID and game['apk'].get('abi', 'x86_64') == a.abi and sha(apk) == game['apk']['sha256'], 'Unverified native activity fixture')
    source_dir = ROOT / 'samples/art-native-activity'
    require(sorted(game['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source_dir).as_posix(), 'sha256': sha(f)}
            for f in source_dir.rglob('*') if f.is_file()], key=lambda r: r['file']), 'Changed native activity fixture sources')
    system = native / 'runtime/system'
    root = Path(tempfile.gettempdir()) / 'AndroDos native game שלום'
    profile = 'AndroDos.App.' + APP_ID
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture': game['apk'], 'runs': [], 'failures': []}
    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    tests.delete_app_profile(profile)
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['angle'] = app_run.stage_angle(Path(a.angle).resolve(), native / 'runtime')
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        for mode in ('cpu', 'warp'):
            record = play(mode, a.abi, engine, native / 'runtime', apk, framework, root, out, tests.ProductRunUser())
            result['runs'].append(record)
            result['failures'] += record['failures']
            save()
        result['passed'] = not result['failures']
    except Exception as error:
        result['failures'].append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        for name in ['libEGL.dll', 'libGLESv2.dll']:  # the next gates run without them
            (native / 'runtime' / name).unlink(missing_ok=True)
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
        shutil.rmtree(system, ignore_errors=True)
        save()
    print(json.dumps({'passed': result['passed'], 'failures': result['failures']}, ensure_ascii=False), flush=True)
    require(result['passed'], 'Native activity gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
