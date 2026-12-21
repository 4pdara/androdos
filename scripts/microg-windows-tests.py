"""microG on Windows (art/framework/MICROG-HOST.md): the microG fixture
(samples/art-microg, built in CI by scripts/microg-fixture.py) run by run-app
inside its AppContainer, twice:

- off (the product's default, no --system-apps): Google's client library in
  the app must refuse (SERVICE_INVALID, its answer when the Play Store's
  package is not there), there are no such packages, and nothing of microG
  is in the log;
- on, with the pinned microG packages the manager downloads: the original
  parsers install both, signed by microG's own key; Google's client library
  answers SUCCESS; a call over Binder to a microG service answers (the
  advertising ID); and every attestation service (SafetyNet, DroidGuard, Play
  Integrity, express integrity) is refused: AndroDos forges no verdict.

Both runs must end with a clean close. No log may show a heap corruption
(0xC0000374) or an engine fault.
"""
import argparse, importlib.util, json, os, platform, re, shutil, subprocess, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'scripts' / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


tests = load('framework_windows_tests', 'framework-windows-tests.py')
picker = load('file_pick_windows_tests', 'file-pick-windows-tests.py')
require, sha, read_report, wait = tests.require, tests.sha, picker.read_report, picker.wait
APP_ID = 'com.androdos.microgfixture'
MICROG = '9bd06727e62796c0130eb6dab39b73157451582cbd138e86c468acc395d14165'
STATED = 'f0fd6c5b410f25cb25c3b53346c8972fae30f8ee7411df910480ad6b2d60db83'  # what microG's manifest states
ATTESTATION = ['safetynet', 'droidguard', 'integrity', 'express_integrity']
FAULTS = re.compile(r'c0000374|ANDRODOS_(ENGINE_FAULT|ART_CRASH|ENGINE_CRASH)', re.I)


def run(name, extra, engine, runtime, apk, framework, out, ui, failures):
    root = Path(tempfile.gettempdir()) / ('AndroDos microG שלום ' + name)
    profile = 'AndroDos.App.' + APP_ID
    shutil.rmtree(root, ignore_errors=True)
    tests.delete_app_profile(profile)
    files = root / APP_ID / 'first/user/0' / APP_ID / 'files'
    record = {'run': name}

    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    env = {k: v for k, v in os.environ.items() if k not in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST')}
    started = time.time()
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(apk), str(framework), sha(framework), str(root), APP_ID, *extra],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
    output = {}
    readers = [threading.Thread(target=lambda key, stream: output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
               for key, stream in [('stdout', proc.stdout), ('stderr', proc.stderr)]]
    for reader in readers:
        reader.start()
    try:
        h = ui.window(420)
        require(h, name + ': no app window')
        record['window_seconds'] = round(time.time() - started, 1)
        wait(lambda: read_report(files / 'microg.txt').get('end') == '1' or proc.poll() is not None, 240)
        record['report'] = read_report(files / 'microg.txt')
        shown = ui.window(5)
        if shown:
            (out / (name + '-window.bmp')).write_bytes(ui.capture(shown))
        if proc.poll() is None:
            ui.close(shown or h)
        proc.wait(timeout=180)
    except Exception as error:
        failures.append('%s: %s: %s' % (name, type(error).__name__, error))
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
    stderr = output.get('stderr', '')
    (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
    (out / (name + '.stdout.log')).write_text(output.get('stdout', ''), encoding='utf-8')
    try:
        proof = json.loads(output.get('stdout', '') or 'null') or {}
    except ValueError:
        proof = {}
    record['exit'], record['proof'] = proc.returncode, {k: proof.get(k) for k in ('passed', 'app_ran_and_closed', 'appcontainer', 'profile')}
    lines = stderr.splitlines()
    record['microg_lines'] = [l for l in lines if 'ANDRODOS_MICROG' in l]
    record['installed'] = [l for l in lines if l.startswith('ANDRODOS_SYSTEM_PACKAGE_INSTALLED ')]
    need(proc.returncode == 0 and proof.get('passed') is True and proof.get('app_ran_and_closed') is True and proof.get('appcontainer') == 1,
         'run failed: exit %r proof %r' % (proc.returncode, record['proof']))
    need(not [l for l in lines if FAULTS.search(l)], 'faults in the log')
    report = record.get('report') or {}
    need(all(report.get('attest.' + kind) == 'false' for kind in ATTESTATION), 'an attestation service answered: %r' % report)
    if name == 'off':
        need(report.get('available') == '9' and report.get('gms') == 'none' and report.get('vending') == 'none' and report.get('ad_id_bound') == 'false',
             'Google packages without microG: %r' % report)
        need(not record['microg_lines'] and not record['installed'], 'microG in the log of a run without it')
    else:
        need(report.get('available') == '0', 'Google\'s client library does not accept microG: %r' % report)
        need(report.get('gms', '').startswith('0.3.19') and report.get('vending', '').startswith('0.3.19'), 'versions %r' % report)
        need(all(report.get(key) == STATED for key in ('gms_signature', 'gms_signing_info', 'vending_signature', 'vending_signing_info')), 'certificates %r' % report)
        need(report.get('ad_id_bound') == 'true' and re.fullmatch(r'[0-9a-f-]{36}', report.get('ad_id', '')), 'the microG service did not answer: %r' % report)
        need(len(record['installed']) == 2 and all('privileged=true' in l for l in record['installed']), 'installed %r' % record['installed'])
        need(sum('signer=' + MICROG in l for l in record['microg_lines']) == 2, 'microG\'s own key %r' % record['microg_lines'])
        need(sum('attestation service removed' in l for l in record['microg_lines']) == 4, 'attestation services %r' % record['microg_lines'])
    return record


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'output']:
        p.add_argument('--' + n, required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ['amd64', 'x86_64'], 'Actual Windows x64 required')
    engine, native, out = Path(a.engine).resolve(), Path(a.native_build).resolve(), Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    framework_dir = Path(a.framework).resolve()
    manifest = json.loads((framework_dir / 'report.json').read_text())
    framework = framework_dir / manifest['output']['file']
    require(sha(framework) == manifest['output']['sha256'], 'Changed Framework candidate')
    fixture = Path(a.resource_fixture).resolve()
    font_apk = fixture / 'resource-fixture.apk'
    require(json.loads((fixture / 'report.json').read_text())['apk']['sha256'] == sha(font_apk), 'Changed signed resource APK')
    microg = json.loads((fixture / 'microg/report.json').read_text())
    apk = fixture / 'microg' / microg['apps']['microg']['file']
    require(microg['official_apk_v2_verified'] and sha(apk) == microg['apps']['microg']['sha256'], 'Unverified microG fixture')
    folder = fixture / 'microg/set'
    source = ROOT / 'samples/art-microg'
    require(sorted(microg['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)}
            for f in source.rglob('*') if f.is_file()], key=lambda r: r['file']), 'Changed microG fixture sources')
    system = native / 'runtime/system'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'manifest_sha256': microg['microg_manifest_sha256'], 'runs': [], 'failures': []}
    ui = tests.ProductRunUser()
    try:
        tests.stage_system_fonts(system, font_apk)
        tests.stage_system_bionic(system, Path(a.bionic).resolve())
        for name, extra in [('off', []), ('on', ['--system-apps', str(folder), microg['microg_manifest_sha256'], '--internet'])]:
            result['runs'].append(run(name, extra, engine, native / 'runtime', apk, framework, out, ui, result['failures']))
            print(json.dumps({'run': name, 'failures': [f for f in result['failures'] if f.startswith(name + ':')]}, ensure_ascii=False), flush=True)
        result['passed'] = not result['failures']
    finally:
        shutil.rmtree(system, ignore_errors=True)
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    require(result['passed'], 'microG gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
