"""The PC's camera for apps (art/framework/CAMERA-HOST.md): the camera fixture
(samples/art-camera, built in CI by scripts/camera-fixture.py) run by run-app
inside its AppContainer. Hosted runners have no webcam, so the engine is given
ANDRODOS_CAMERA_TEST=1, which makes a known moving picture in its place; the
user's decision counts all the same.

Runs, each of the same installed app:
- undecided: the user was never asked about the camera. ImageReader works
  without one (READERS), the camera is listed, opening it is refused and the
  engine opens no camera.
- allowed: device-access.txt, as the engine keeps it, says camera=allowed. The
  app reads the test picture's colours in every way an app gets pictures, and
  shows previews (STEPS) that this script reads from the window: the back
  camera's as the picture is, the front one's mirrored; the last one still runs
  when the window closes. Twice, once for each camera API, the decision is taken
  back while the camera is open: the webcam closes and the app's pictures are
  black, also after it starts its preview anew; they come back when the decision
  is given again, without the app opening the camera anew. A camera that is not
  open cannot be opened meanwhile.
  Drawn on the GPU path (ANDRODOS_GPU=warp), which a TextureView needs.

Every run must end with a clean close (the proof passed, AppContainer), and the
engine's log may hold counts and states only.
"""
import argparse, importlib.util, json, os, platform, shutil, struct, subprocess, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('file_pick_windows_tests', ROOT / 'scripts/file-pick-windows-tests.py')
pick = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pick)
tests = pick.tests
spec = importlib.util.spec_from_file_location('split_apk_windows_tests', ROOT / 'scripts/split-apk-windows-tests.py')
split = importlib.util.module_from_spec(spec)
spec.loader.exec_module(split)
spec = importlib.util.spec_from_file_location('app_windows_run', ROOT / 'scripts/app-windows-run.py')
app_run = importlib.util.module_from_spec(spec)
spec.loader.exec_module(app_run)
require, sha, wait = tests.require, tests.sha, pick.wait

APP_ID = 'com.androdos.camerafixture'
READERS = {'reader_canvas': 'ok', 'reader_limit': 'ok', 'reader_latest': 'ok', 'reader_formats': 'ok'}
LEGACY = {'camera1_' + name: 'ok' for name in ('callback', 'buffers', 'parameters', 'photo', 'photo_turned', 'focus', 'busy', 'front', 'released', 'taken', 'texture', 'surface')}
MODERN = {'camera2_' + name: 'ok' for name in ('analysis', 'photo', 'photo_turned', 'busy', 'taken', 'texture', 'surface')}
GREEN, RED, WHITE, BLUE = (0, 255, 0), (255, 0, 0), (255, 255, 255), (0, 0, 255)
BACK, FRONT = (RED, GREEN, BLUE, WHITE), (GREEN, RED, WHITE, BLUE)  # from the top left; a front camera's preview is mirrored
ALLOWED, DENIED = 'camera=allowed\n', 'camera=denied\n'  # device-access.txt as the manager writes it
STILL = (BLUE, WHITE, RED, GREEN)  # a picture of the user's in the webcam's place, put there while the preview 'texture' is on
# What the app waits for, in its order: a preview to look at, or a decision to write.
STEPS = [('take1', DENIED), ('give1', ALLOWED), ('texture', BACK), ('take2', DENIED), ('give2', ALLOWED), ('texture2', FRONT), ('surface2', BACK), ('surface', FRONT)]
RUNS = {
    'undecided': {'decision': None, 'steps': [], 'expected': {**READERS, 'camera1_info': 'ok', 'camera1_refused': 'ok', 'camera2_info': 'ok', 'camera2_refused': 'ok'}},
    'allowed': {'decision': ALLOWED, 'steps': STEPS, 'expected': {**READERS, 'camera1_info': 'ok', **LEGACY, 'camera2_info': 'ok', **MODERN}},
}


def preview(ui, h):
    """The middle of each quarter of the window's client area, from the top left."""
    image = ui.capture(h, True)  # as the desktop composed it: the frames are a GPU swap chain's
    width, height = ui.size(h)
    return image, [split.bmp_pixel(image, width * x // 4, height * y // 4) for y in (1, 3) for x in (1, 3)]


def put_still(home):
    """camera-picture.bin as the manager writes it (CameraPicture in Core): 640 x 360 in quarters."""
    half = lambda left, right: b''.join(bytes((c[2], c[1], c[0], 255)) * 320 for c in (left, right)) * 180
    new = home / 'camera-picture.new'
    new.write_bytes(b'ADCP' + struct.pack('<II', 640, 360) + half(*STILL[:2]) + half(*STILL[2:]))
    os.replace(new, home / 'camera-picture.bin')


def decide(home, text):
    """False while the engine, which looks once a second, has the file open."""
    try:
        (home / 'device-access.txt').write_bytes(text.encode())
        return True
    except PermissionError:
        return False


def run(name, engine, runtime, apk, framework, out, ui, dialogs, root, failures):
    plan = RUNS[name]
    profile = 'AndroDos.App.' + APP_ID
    home = root / APP_ID
    files = home / 'first/user/0' / APP_ID / 'files'
    record = {'run': name}
    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    if plan['decision']:
        home.mkdir(parents=True, exist_ok=True)
        (home / 'device-access.txt').write_bytes(plan['decision'].encode())
    env = {k: v for k, v in os.environ.items() if k not in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST')}
    env['ANDRODOS_CAMERA_TEST'] = '1'
    if plan['steps']:
        env['ANDRODOS_GPU'] = 'warp'
    (files / 'camera.txt').unlink(missing_ok=True)
    for left in files.glob('seen-*'):
        left.unlink()
    started = time.time()
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(apk), str(framework), sha(framework), str(root), APP_ID],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
    output = {}
    readers = [threading.Thread(target=lambda key, stream: output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
               for key, stream in [('stdout', proc.stdout), ('stderr', proc.stderr)]]
    for reader in readers:
        reader.start()
    said = lambda key: pick.read_report(files / 'camera.txt').get(key)
    try:
        h = ui.window(420)
        require(h, name + ': no app window')
        record['window_seconds'] = round(time.time() - started, 1)
        for what, step in plan['steps']:
            if not wait(lambda: said('showing') == what or said('end') == '1' or proc.poll() is not None, 240) or said('showing') != what:
                need(False, 'the app did not come to %s' % what)
                break
            if isinstance(step, str):
                require(wait(lambda: decide(home, step), 10), 'device-access.txt cannot be written')
                (files / ('seen-' + what)).write_text('')
                continue
            seen = {}
            def right():
                seen['image'], seen['colours'] = preview(ui, ui.window(5) or h)
                return all(split.close_to(at, want, 40) for at, want in zip(seen['colours'], step))
            need(wait(right, 30), 'the preview %s shows %r' % (what, seen.get('colours')))
            record['preview_' + what] = seen.get('colours')
            (out / (name + '-' + what + '.bmp')).write_bytes(seen['image'])
            if what == 'texture':  # the user's own picture instead of the webcam, and back, in the same preview
                webcam = step
                put_still(home)
                step = STILL
                need(wait(right, 30), 'with a picture in the webcam\'s place the preview shows %r' % seen.get('colours'))
                record['preview_still'] = seen.get('colours')
                (out / (name + '-still.bmp')).write_bytes(seen['image'])
                (home / 'camera-picture.bin').unlink()
                step = webcam
                need(wait(right, 30), 'without the picture the preview shows %r' % seen.get('colours'))
            (files / ('seen-' + what)).write_text('')
        need(wait(lambda: said('end') == '1' or proc.poll() is not None, 240) and said('end') == '1', 'the app did not finish its list')
        record['seconds'] = round(time.time() - started, 1)
        shown = ui.window(5)
        if shown:
            (out / (name + '-window.bmp')).write_bytes(ui.capture(shown))
        if proc.poll() is None:
            ui.close(shown or h)
        proc.wait(timeout=180)
    except Exception as error:
        record['error'] = '%s: %s' % (type(error).__name__, error)
        failures.append('%s: %s' % (name, record['error']))
    finally:
        for left in dialogs.of_process(proc.pid) if proc.poll() is None else []:
            dialogs.user.PostMessageW(left, pick.WM_CLOSE, 0, 0)
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
    record['exit'] = proc.returncode
    stderr = output.get('stderr', '')
    (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
    (out / (name + '.stdout.log')).write_text(output.get('stdout', ''), encoding='utf-8')
    report = record['report'] = pick.read_report(files / 'camera.txt')
    for key, value in plan['expected'].items():
        need(report.get(key) == value, '%s: %r, expected %r' % (key, report.get(key), value))
    try:
        proof = json.loads(output.get('stdout', '') or 'null') or {}
    except ValueError:
        proof = {}
    record['proof'] = {k: proof.get(k) for k in ('passed', 'app_ran_and_closed', 'appcontainer', 'profile')}
    need(proc.returncode == 0 and proof.get('passed') is True and proof.get('app_ran_and_closed') is True and proof.get('appcontainer') == 1,
         'run failed: exit %r proof %r' % (proc.returncode, record['proof']))
    lines = record['camera_lines'] = [l[l.index('ANDRODOS_CAMERA'):][:200] for l in stderr.splitlines() if 'ANDRODOS_CAMERA' in l]
    opened = sum(' open=opened ' in l for l in lines)
    closed = [int(l.rsplit('=', 1)[1]) for l in lines if ' closed pictures=' in l]
    need(not any('unavailable' in l or 'late' in l for l in lines), 'camera lines: %r' % lines)
    withdrawn = sum(l.endswith(' allowed=withdrawn') for l in lines)
    need(sum(l.endswith(' picture=1') for l in lines) == sum(what == 'texture' for what, _ in plan['steps']), 'a picture in the webcam\'s place: %r' % lines)
    need(withdrawn == sum(step == DENIED for _, step in plan['steps']), 'the decision was taken back in %d opened cameras: %r' % (withdrawn, lines))
    if plan['decision'] is None:
        need(opened == 0, 'the engine opened the camera without a decision: %r' % lines)
    else:
        need(opened > 0 and opened == len(closed) and all(closed), 'opened %d times, closed %d: %r' % (opened, len(closed), lines))
        need(any(l.endswith(' allowed=again') for l in lines), 'the webcam did not come back: %r' % lines)
        need(any(' open=opened' in l and l.endswith(' allowed=0') for l in lines), 'no preview started while the camera was blocked: %r' % lines)
    faults = [l[:200] for l in stderr.splitlines() if pick.FAULTS.search(l)][:5]
    need(not faults, 'faults in the log: %r' % faults)
    return record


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
    camera_report = json.loads((fixture / 'camera/report.json').read_text())
    row = camera_report['apps']['camera']
    apk = fixture / 'camera' / row['file']
    require(camera_report['official_apk_v2_verified'] and row['package'] == APP_ID and sha(apk) == row['sha256'], 'Unverified camera fixture')
    source_dir = ROOT / 'samples/art-camera'
    require(sorted(camera_report['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source_dir).as_posix(), 'sha256': sha(f)}
            for f in source_dir.rglob('*') if f.is_file()], key=lambda r: r['file']), 'Changed camera fixture sources')
    system = native / 'runtime/system'
    root = Path(tempfile.gettempdir()) / 'AndroDos camera שלום'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture': row, 'runs': [], 'failures': []}
    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    ui, dialogs = tests.ProductRunUser(), pick.Dialogs()
    shutil.rmtree(root, ignore_errors=True)
    tests.delete_app_profile('AndroDos.App.' + APP_ID)
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        result['angle'] = app_run.stage_angle(Path(a.angle).resolve(), native / 'runtime')
        save()
        for name in RUNS:
            result['runs'].append(run(name, engine, native / 'runtime', apk, framework, out, ui, dialogs, root, result['failures']))
            save()
            print(json.dumps({'run': name, 'failures': [f for f in result['failures'] if f.startswith(name + ':')]}, ensure_ascii=False), flush=True)
        result['passed'] = not result['failures'] and len(result['runs']) == len(RUNS)
    except Exception as error:
        result['failures'].append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        for name in ['libEGL.dll', 'libGLESv2.dll']:  # the next gates run without them
            (native / 'runtime' / name).unlink(missing_ok=True)
        tests.delete_app_profile('AndroDos.App.' + APP_ID)
        shutil.rmtree(root, ignore_errors=True)
        shutil.rmtree(system, ignore_errors=True)
        save()
    require(result['passed'], 'Camera gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
