"""An app whose native code is built for one ARM ABI only (docs/ARM-TRANSLATION.md),
arm64-v8a or, with --abi armeabi-v7a, 32-bit ARM:
the ARM fixture (samples/art-arm64, built in CI by scripts/arm64-fixture.py) run
by run-app inside its AppContainer, translated by AndroDosArm.dll, and driven
from outside as a user does:

- the library checks itself where it runs and says what it found: Java and
  native code calling each other (arguments in registers and on the stack,
  variable arguments, RegisterNatives, exceptions, threads that attach), C++
  exceptions, threads and thread-local objects, atomics with exclusive loads,
  ARMv8.1 atomics and 128-bit pairs, vector instructions, files, sockets,
  signal handlers, code it writes itself, OpenSL ES whose queue calls back;
- its native OpenGL ES picture is blue above black, a click must reach it as a
  touch and turn it green, the letter A red, the letter Q ends the activity;
- once more, the letter C makes native code write to a null pointer: the
  process ends as Android ends it (signal 11), and the log names the signal,
  the address, the registers and the library.

Twice: drawn by the CPU presenter, and with the GPU path (ANDRODOS_GPU=warp).
"""
import argparse, importlib.util, json, os, platform, re, shutil, tempfile, time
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

APP_ID = 'com.androdos.armapp'
CHECKS = ['abi', 'library_dir', 'jni_arguments', 'jni_registered', 'jni_returns', 'direct_buffer', 'bitmap', 'jni_exception', 'jni_calls',
          'jni_threads', 'cpp', 'threads', 'atomics', 'neon', 'files', 'sockets', 'signals', 'stop_threads', 'java_threads', 'own_pages', 'seals', 'reserved_address', 'code', 'libraries', 'asset', 'sound', 'gl_program',
          'gl_pixels', 'key']
BLUE, GREEN, RED, BLACK = (0, 0, 255), (0, 255, 0), (255, 0, 0), (0, 0, 0)


def play(mode, crash, abi, engine, runtime, apk, framework, root, out, ui):
    """One run of the app; what it said and what was seen."""
    name = mode + ('-crash' if crash else '')
    record = {'mode': name, 'failures': []}
    report_file = root / APP_ID / 'first/user/0' / APP_ID / 'files/arm64.txt'

    def need(ok, what):
        if not ok:
            record['failures'].append('%s: %s' % (name, what))
        return ok

    def said(key):
        return pick.read_report(report_file).get(key)

    shutil.rmtree(root, ignore_errors=True)
    started = time.time()
    proc, output, readers = apps.start(engine, runtime, apk, framework, root, None if mode == 'cpu' else mode, app=APP_ID)
    alive = lambda: proc.poll() is None
    try:
        shown = ui.window(420)
        if not need(shown, 'no app window'):
            return record

        def picture(label, colour):
            """The upper part shows colour, the lower part black."""
            seen = None
            for _ in range(40):
                window = ui.window(5)
                if window is None or not alive():
                    break
                image = ui.capture(window, mode != 'cpu')
                width, height = ui.size(window)
                seen = [split.bmp_pixel(image, width // 2, height * part // 4) for part in (1, 3)]
                if split.close_to(seen[0], colour, 8) and split.close_to(seen[1], BLACK, 8):
                    (out / ('%s-%s.bmp' % (name, label))).write_bytes(image)
                    record.setdefault('seen', {})[label] = seen
                    return
                time.sleep(0.25)
            need(False, '%s picture: %r' % (label, seen))

        def step(key, what, timeout=60):
            return need(wait(lambda: said(key) or not alive(), timeout) and said(key), what)

        step('ready', 'the app did not start', 240)
        record['ready_seconds'] = round(time.time() - started, 1)
        picture('start', BLUE)
        shown = ui.window(5)
        if alive() and shown and crash:
            ui.key(shown, ord('C'))
            step('crash', 'the letter C did not arrive')
        elif alive() and shown:
            width, height = ui.size(shown)
            ui.click(shown, width // 3, height // 4)
            step('touch', 'the touch did not arrive')
            at = [int(v) for v in (said('touch') or '-9,-9').split(',')]
            need(abs(at[0] - width // 3) <= 1 and abs(at[1] - height // 4) <= 1, 'the touch at %r, clicked %d,%d' % (at, width // 3, height // 4))
            picture('touched', GREEN)
            ui.key(shown, ord('A'))
            step('key', 'the key did not arrive')
            picture('key', RED)
            ui.key(ui.window(5) or shown, ord('Q'))
            step('finish', 'the letter Q did not arrive')
        wait(lambda: not alive(), 120)
        need(not alive(), 'the app still runs')
    finally:
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        (out / ('%s.stderr.log' % name)).write_text(output.get('stderr', ''), encoding='utf-8')
        (out / ('%s.stdout.log' % name)).write_text(output.get('stdout', ''), encoding='utf-8')
        if report_file.is_file():
            shutil.copy(report_file, out / ('%s-arm64.txt' % name))
    report = record['report'] = pick.read_report(report_file)
    for check in CHECKS:
        if check != 'key' or not crash:
            need(report.get(check) == 'ok', '%s: %r' % (check, report.get(check)))
    stderr = output.get('stderr', '')
    lines = stderr.splitlines()
    loaded = [l for l in lines if l.startswith('ANDRODOS_APP_NATIVE loaded ')]
    need('ANDRODOS_APP_ABI=%s translated=1' % abi in lines, 'the app was not run as ' + abi)
    need(any(l.startswith('ANDRODOS_APP_NATIVE loaded libarmapp.so ') for l in loaded) and all(' abi=%s ' % abi in l and l.endswith(' stubbed=0') for l in loaded),
         'libraries: %r' % loaded)
    need(not any('is not implemented' in l or 'is not known to 32-bit code' in l for l in lines if l.startswith('ANDRODOS_ARM')), 'an instruction or a function is not implemented')
    record['exit'] = proc.returncode
    try:
        proof = json.loads(output.get('stdout', '') or 'null') or {}
    except ValueError:
        proof = {}
    crashed = [l for l in lines if l.startswith('ANDRODOS_APP_NATIVE_CRASH')]
    if crash:
        need(proc.returncode != 0 and proof.get('passed') is not True, 'the crash was reported as a normal end')
        need(crashed and re.search(r'signal 11 \(SIGSEGV\), code 1, fault addr 0x0, %s, ' % ('arm64' if abi == 'arm64-v8a' else 'arm'), crashed[0]), 'no crash report: %r' % crashed[:1])
        need(any(re.search(r'#00 pc libarmapp\.so\+0x[0-9a-f]+', l) for l in crashed), 'the crash report does not name the library')
        record['crash'] = crashed
        need(not re.search(r'ANDRODOS_(ENGINE_FAULT|ART_CRASH|ENGINE_CRASH)', stderr), 'reported as a fault of the engine')
    else:
        need(proc.returncode == 0 and proof.get('passed') is True and proof.get('appcontainer') == 1, 'run failed: exit %r' % proc.returncode)
        faults = [line[:200] for line in lines if pick.FAULTS.search(line) or 'unimplemented function called' in line][:5]
        need(not faults, 'faults in the log: %r' % faults)
    return record


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'angle', 'output']:
        p.add_argument('--' + n, required=True)
    p.add_argument('--abi', choices=['arm64-v8a', 'armeabi-v7a'], default='arm64-v8a')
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
    folder = fixture / ('arm64' if a.abi == 'arm64-v8a' else 'arm')
    built = json.loads((folder / 'report.json').read_text())
    apk = folder / built['apk']['file']
    require(built['official_apk_v2_verified'] and built['apk']['package'] == APP_ID and built['apk'].get('abi', 'arm64-v8a') == a.abi and sha(apk) == built['apk']['sha256'], 'Unverified ARM fixture')
    source_dir = ROOT / 'samples/art-arm64'
    require(sorted(built['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source_dir).as_posix(), 'sha256': sha(f)}
            for f in source_dir.rglob('*') if f.is_file()], key=lambda r: r['file']), 'Changed ARM fixture sources')
    system = native / 'runtime/system'
    root = Path(tempfile.gettempdir()) / 'AndroDos ARM שלום'
    profile = 'AndroDos.App.' + APP_ID
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture': built['apk'], 'runs': [], 'failures': []}

    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')

    tests.delete_app_profile(profile)
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['angle'] = app_run.stage_angle(Path(a.angle).resolve(), native / 'runtime')
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        for mode, crash in [('cpu', False), ('warp', False), ('cpu', True)]:
            record = play(mode, crash, a.abi, engine, native / 'runtime', apk, framework, root, out, tests.ProductRunUser())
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
    require(result['passed'], 'ARM gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
