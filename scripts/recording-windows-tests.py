"""Apps that record videos (art/framework/CAMERA-HOST.md, "Recording video"): the
recording fixture (samples/art-recorder, built in CI by scripts/camera-fixture.py
--fixture recorder) run by run-app inside its AppContainer. The engine gives its
test picture and its test tone, both with a beat in every second
(ANDRODOS_CAMERA_TEST=2, ANDRODOS_MICROPHONE_TEST=2); the user's decisions count
all the same.

Runs, each of the same installed app:
- undecided: the user was never asked. MediaRecorder refuses the camera and the
  microphone, the engine opens neither, and what the app draws itself can still
  be recorded.
- cpu, gpu: device-access.txt allows both. MediaRecorder with the app's
  android.hardware.Camera and with one of its own, with camera2 and a pause,
  with a persistent Surface, with a limit and as a time lapse; MediaCodec's
  encoders with a MediaMuxer, fed by OpenGL ES (as CameraX does) and by buffers.
  Without a GPU and on the GPU path (ANDRODOS_GPU=0 and warp).
- withdrawn: both decisions are taken back while the app records with the camera
  and the microphone. The recording goes on black and silent, and no other one
  can start.

Every file is read here by a reader of its own (scripts/recording-check.py:
container, sizes, turn, times, number of pictures) and kept in the results: they
hold only the test's pictures and sound. The recordings job of the workflow
decodes them with ffmpeg: pictures, their times, sound, and both together.
A Windows without an H.264 encoder must say so and refuse; the gate then fails,
because nothing was proven about recording.
"""
import argparse, importlib.util, json, os, platform, shutil, subprocess, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), ROOT / 'scripts' / (name + '.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


camera, check = load('camera-windows-tests'), load('recording-check')
pick, tests, app_run = camera.pick, camera.tests, camera.app_run
require, sha, wait = tests.require, tests.sha, pick.wait

APP_ID = 'com.androdos.recorderfixture'
ALLOWED, DENIED = 'camera=allowed\nmicrophone=allowed\n', 'camera=denied\nmicrophone=denied\n'  # device-access.txt as the manager writes it
RECORDS = ['painted', 'legacy', 'own', 'modern', 'persistent', 'limit', 'lapse', 'drawn', 'kept', 'buffers']
RUNS = {
    'undecided': {'decision': None, 'gpu': '0', 'expected': ['listed', 'painted', 'camera_refused', 'microphone_refused'], 'movies': check.WITHOUT_DEVICES},
    'cpu': {'decision': ALLOWED, 'gpu': '0', 'expected': ['listed', *RECORDS], 'movies': list(check.MOVIES)},
    'gpu': {'decision': ALLOWED, 'gpu': 'warp', 'expected': ['listed', *RECORDS], 'movies': list(check.MOVIES)},
    'withdrawn': {'decision': ALLOWED, 'gpu': '0', 'expected': ['listed', 'painted', 'legacy'], 'movies': ['legacy.mp4']},
}
# How Android says no: MediaRecorder's sources, and camera2.
REFUSED = ('java.lang.RuntimeException: setVideoSource failed', 'java.lang.RuntimeException: setAudioSource failed', 'java.lang.SecurityException: ')


def run(name, engine, runtime, apk, framework, out, ui, dialogs, root, failures):
    plan = RUNS[name]
    home = root / APP_ID
    files = home / 'first/user/0' / APP_ID / 'files'
    kept = out / name
    kept.mkdir()
    record = {'run': name, 'movies': [], 'containers': {}}
    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    home.mkdir(parents=True, exist_ok=True)
    if plan['decision']:
        (home / 'device-access.txt').write_bytes(plan['decision'].encode())
    for left in [files / 'recorder.txt', *(files / movie for movie in check.MOVIES)]:
        left.unlink(missing_ok=True)
    env = {k: v for k, v in os.environ.items() if k not in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST')}
    env.update(ANDRODOS_CAMERA_TEST='2', ANDRODOS_MICROPHONE_TEST='2', ANDRODOS_GPU=plan['gpu'])
    started = time.time()
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(apk), str(framework), sha(framework), str(root), APP_ID],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
    output = {}
    readers = [threading.Thread(target=lambda key, stream: output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
               for key, stream in [('stdout', proc.stdout), ('stderr', proc.stderr)]]
    for reader in readers:
        reader.start()
    said = lambda key: pick.read_report(files / 'recorder.txt').get(key)
    try:
        h = ui.window(420)
        require(h, name + ': no app window')
        if name == 'withdrawn':
            require(wait(lambda: (files / 'legacy.mp4').exists() or proc.poll() is not None, 240), 'the app did not start to record')
            time.sleep(1.2)
            require(wait(lambda: camera.decide(home, DENIED), 10), 'device-access.txt cannot be written')
        need(wait(lambda: said('end') == '1' or proc.poll() is not None, 420) and said('end') == '1', 'the app did not finish its list')
        record['seconds'] = round(time.time() - started, 1)
        shown = ui.window(5)
        if proc.poll() is None:
            ui.close(shown or h)
        proc.wait(timeout=180)
    except Exception as error:
        record['error'] = '%s: %s' % (type(error).__name__, error)
        need(False, record['error'])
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
    report = record['report'] = pick.read_report(files / 'recorder.txt')
    lines = [l.strip()[:220] for l in stderr.splitlines()]
    record['encoder_lines'] = [l for l in lines if 'ANDRODOS_VIDEO_ENCODER' in l]
    record['camera_lines'] = [l for l in lines if 'ANDRODOS_CAMERA ' in l]
    record['microphone_lines'] = [l for l in lines if 'ANDRODOS_MICROPHONE ' in l]
    if 'none' in report:
        need(False, 'this Windows has no H.264 encoder: recording a video is not proven here (the refusal: %s)' % report['none'])
        return record
    for key in plan['expected']:
        need(report.get(key) == 'ok', '%s: %r' % (key, report.get(key)))
    if name == 'withdrawn':
        for key in RECORDS[2:]:
            need(report.get(key, '').startswith(REFUSED), '%s without a decision: %r' % (key, report.get(key)))
    for movie in plan['movies']:
        if not (files / movie).is_file():
            need(False, 'no ' + movie)
            continue
        shutil.copyfile(files / movie, kept / movie)
        record['movies'].append(movie)
        try:
            found = check.container(kept / movie)
            faults = check.container_faults(movie, found)
            record['containers'][movie] = {**found, 'tracks': [{k: v for k, v in t.items() if k != 'times'} for t in found['tracks']]}
        except Exception as error:
            faults = ['%s: %s' % (type(error).__name__, error)]
        for fault in faults:
            need(False, movie + ': ' + fault)
    try:
        proof = json.loads(output.get('stdout', '') or 'null') or {}
    except ValueError:
        proof = {}
    record['proof'] = {k: proof.get(k) for k in ('passed', 'app_ran_and_closed', 'appcontainer', 'profile')}
    need(proc.returncode == 0 and proof.get('passed') is True and proof.get('app_ran_and_closed') is True and proof.get('appcontainer') == 1,
         'run failed: exit %r proof %r' % (proc.returncode, record['proof']))
    opened = sum(' open=opened ' in l for l in record['camera_lines'])
    closed = sum(' closed pictures=' in l for l in record['camera_lines'])
    heard = sum(' start ' in l and l.endswith('answer=ok') for l in record['microphone_lines'])
    ended = sum(' stop stream=' in l for l in record['microphone_lines'])
    if plan['decision'] is None:
        need(opened == 0 and heard == 0, 'opened without a decision: %r' % (record['camera_lines'] + record['microphone_lines']))
    elif name == 'withdrawn':
        need(opened == closed == 1 and heard == ended == 1, 'opened %d and %d times, closed %d and %d' % (opened, heard, closed, ended))
    else:
        need(opened >= 8 and opened == closed, 'the camera was opened %d times, closed %d' % (opened, closed))
        need(heard >= 5 and heard == ended, 'the microphone was opened %d times, closed %d' % (heard, ended))
    need(not any('failed=' in l for l in record['encoder_lines']), 'the encoder: %r' % record['encoder_lines'])
    faults = [l[:200] for l in lines if pick.FAULTS.search(l)][:5]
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
    recorder_report = json.loads((fixture / 'recorder/report.json').read_text())
    row = recorder_report['apps']['recorder']
    apk = fixture / 'recorder' / row['file']
    require(recorder_report['official_apk_v2_verified'] and row['package'] == APP_ID and sha(apk) == row['sha256'], 'Unverified recording fixture')
    source_dir = ROOT / 'samples/art-recorder'
    require(sorted(recorder_report['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source_dir).as_posix(), 'sha256': sha(f)}
            for f in source_dir.rglob('*') if f.is_file()], key=lambda r: r['file']), 'Changed recording fixture sources')
    system = native / 'runtime/system'
    root = Path(tempfile.gettempdir()) / 'AndroDos recorder שלום'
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
    require(result['passed'], 'Recording gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
