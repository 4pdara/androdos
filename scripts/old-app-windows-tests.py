"""An app from before runtime permissions, signed with a JAR (v1) signature
alone (samples/art-old, built and signed in CI by scripts/old-app-fixture.py),
on Windows:

- the manager (AndroDos.Cli verify, the check every import makes) accepts the app for API 22,
  reports signature scheme 1 and apksigner's certificate, and refuses the same
  app for API 30, as Android does, and an app changed after it was signed;
- run-app runs it to a clean close, as one APK and as base.apk with a split
  (there the engine's own installer verifies every APK's JAR signature). The
  app holds the permissions its manifest requests from the start, without a
  question, and not the ones it does not request or may not have; it writes to
  the shared storage, runs an AsyncTask, and reads its own signature;
- a set changed after it was signed is refused by the engine before any app
  code runs.

No device is opened, so none is asked about (art/framework/DEVICE-ACCESS.md).
"""
import argparse, importlib.util, json, os, platform, re, shutil, subprocess, tempfile, threading, time, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('file_pick_windows_tests', ROOT / 'scripts/file-pick-windows-tests.py')
pick = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pick)
tests = pick.tests
require, sha, wait = tests.require, tests.sha, pick.wait

APP_ID = 'com.androdos.oldfixture'
HELD = ['READ_CONTACTS', 'READ_PHONE_STATE', 'VIBRATE', 'WRITE_EXTERNAL_STORAGE', 'READ_EXTERNAL_STORAGE', 'SYSTEM_ALERT_WINDOW',
        'RECORD_AUDIO', 'ACCESS_COARSE_LOCATION']
NOT_HELD = ['ACCESS_FINE_LOCATION', 'CAMERA', 'READ_SMS', 'INSTALL_PACKAGES']
FAULTS = re.compile(r'c0000374|ANDRODOS_(ENGINE_FAULT|ART_CRASH|ENGINE_CRASH)', re.I)


def changed_copy(source, target):
    """The APK with one byte of classes.dex changed and its signature files as they were."""
    with zipfile.ZipFile(source) as z, zipfile.ZipFile(target, 'w') as o:
        for info in z.infolist():
            data = z.read(info.filename)
            if info.filename == 'classes.dex':
                data = data[:-1] + bytes([data[-1] ^ 1])
            o.writestr(info, data)


def manager(cli, fixture, report, changed, need):
    """What AndroDos.Cli says about each APK."""
    record = {}
    home = Path(tempfile.mkdtemp(prefix='AndroDos old app '))
    def command(*arguments):
        r = subprocess.run([str(cli), '--root', str(home), *map(str, arguments)], capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=120)
        record[' '.join([arguments[0]] + [Path(a).name for a in arguments[1:]])] = {'exit': r.returncode, 'stdout': r.stdout[:2000], 'stderr': r.stderr[:1000]}
        return r
    try:
        for name in ('old.apk', 'set/base.apk', 'set/split_extra.apk'):
            r = command('verify', fixture / name)
            facts = json.loads(r.stdout) if r.returncode == 0 else {}
            need(facts.get('Scheme') == 1 and facts.get('Package') == APP_ID and facts.get('TargetSdk') == 22
                 and facts.get('Signers') == report['apks'][name]['certificate_sha256'], 'the manager on %s: %r' % (name, facts or r.stderr[:300]))
        for path, words in ((fixture / 'old-target30.apk', 'has only a JAR (v1) signature'), (changed, 'do not match the signed digest')):
            r = command('verify', path)
            need(r.returncode != 0 and words in r.stderr, 'the manager on %s: exit %d %r' % (path.name, r.returncode, r.stderr[:300]))
    finally:
        shutil.rmtree(home, ignore_errors=True)
    return record


def run(name, engine, runtime, install, framework, out, ui, dialogs, certificate, need):
    """One run over a fresh profile; `certificate` None: the engine must refuse."""
    root = Path(tempfile.gettempdir()) / 'AndroDos old app שלום'
    profile = 'AndroDos.App.' + APP_ID
    shutil.rmtree(root, ignore_errors=True)
    tests.delete_app_profile(profile)
    report = root / APP_ID / 'first/user/0' / APP_ID / 'files/old.txt'
    env = {k: v for k, v in os.environ.items() if k not in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST')}
    record, output = {'run': name}, {}
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(install), str(framework), sha(framework), str(root), APP_ID],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
    readers = [threading.Thread(target=lambda key, stream: output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
               for key, stream in [('stdout', proc.stdout), ('stderr', proc.stderr)]]
    for reader in readers:
        reader.start()
    try:
        if certificate is None:
            wait(lambda: proc.poll() is not None or ui.window(0.5), 300)
            need(proc.poll() is not None, name + ': the engine did not refuse a changed set')
        else:
            h = ui.window(420)
            require(h, name + ': no app window')
            wait(lambda: pick.read_report(report).get('end') == '1' or proc.poll() is not None, 180)
            said = record['report'] = pick.read_report(report)
            need(said.get('end') == '1', name + ': the app did not finish')
            for key in HELD + NOT_HELD + ['storage', 'apache_http', 'async_task']:
                need(said.get(key) == 'ok', '%s: %s: %r' % (name, key, said.get(key)))
            need(said.get('target_sdk') == '22', '%s: target %r' % (name, said.get('target_sdk')))
            need(said.get('splits') == ('1' if install.is_dir() else '0'), '%s: splits %r' % (name, said.get('splits')))
            need(said.get('signature') == '1 ' + certificate, '%s: the app\'s own signature %r' % (name, said.get('signature')))
            need(not dialogs.of_process(proc.pid), name + ': a question at the start of an app that uses no device')
            time.sleep(1)
            h = ui.window(5) or h
            (out / (name + '-window.bmp')).write_bytes(ui.capture(h))
            if proc.poll() is None:
                ui.close(h)
            proc.wait(timeout=180)
            need(proc.returncode == 0, '%s: the run ended with %r' % (name, proc.returncode))
    except Exception as error:
        need(False, '%s: %s: %s' % (name, type(error).__name__, error))
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
    record['exit'] = proc.returncode
    stderr = output.get('stderr', '')
    (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
    (out / (name + '.stdout.log')).write_text(output.get('stdout', ''), encoding='utf-8')
    installed = record['installed'] = [l for l in stderr.splitlines() if l.startswith('ANDRODOS_PACKAGE_INSTALLED ')]
    refused = record['refused'] = [l for l in stderr.splitlines() if l.startswith('ANDRODOS_PACKAGE_INSTALL_REFUSED ')]
    faults = record['faults'] = [l[:200] for l in stderr.splitlines() if FAULTS.search(l)][:5]
    need(not faults, '%s: faults %r' % (name, faults))
    need('ANDRODOS_DEVICE_ACCESS' not in stderr, name + ': a device was asked about')
    if certificate is None:
        need(proc.returncode != 0 and not installed and len(refused) == 1 and 'error=INSTALL_PARSE_FAILED_UNEXPECTED_EXCEPTION message=Failed reading classes.dex ' in refused[0] and 'has invalid digest for classes.dex' in refused[0],
             '%s: exit %r refused %r installed %r' % (name, proc.returncode, refused, installed))
    else:
        try:
            need(json.loads(output.get('stdout', '')).get('passed') is True, name + ': the proof did not pass')
        except ValueError:
            need(False, name + ': no proof on standard output')
        need(not refused, '%s: refused %r' % (name, refused))
        if install.is_dir():
            need(len(installed) == 1 and ' splits=extra ' in installed[0] + ' ' and installed[0].endswith(' certificates=1'), '%s: install line %r' % (name, installed))
    return record


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['cli', 'engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'output']:
        p.add_argument('--' + n, required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ['amd64', 'x86_64'], 'Actual Windows x64 required')
    engine, native, cli = Path(a.engine).resolve(), Path(a.native_build).resolve(), Path(a.cli).resolve()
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
    old = fixture / 'old'
    report = json.loads((old / 'report.json').read_text())
    require(report['jar_signature_alone'] and report['package'] == APP_ID, 'Unverified old app fixture')
    for name, row in report['apks'].items():
        require(sha(old / name) == row['sha256'], 'Changed old app fixture: ' + name)
    source = ROOT / 'samples/art-old'
    require(sorted(report['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)}
            for f in source.rglob('*') if f.is_file()], key=lambda r: r['file']), 'Changed old app fixture sources')
    system = native / 'runtime/system'
    failures = []
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture': report['apks'], 'failures': failures, 'runs': []}
    def need(ok, what):
        if not ok:
            failures.append(what)
    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    work = Path(tempfile.mkdtemp(prefix='AndroDos changed '))
    ui, dialogs = tests.ProductRunUser(), pick.Dialogs()
    try:
        changed_copy(old / 'old.apk', work / 'changed.apk')
        (work / 'set').mkdir()
        changed_copy(old / 'set/base.apk', work / 'set/base.apk')
        shutil.copy(old / 'set/split_extra.apk', work / 'set/split_extra.apk')
        result['manager'] = manager(cli, old, report, work / 'changed.apk', need)
        save()
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        certificate = report['apks']['old.apk']['certificate_sha256']
        for name, install, expected in (('old', old / 'old.apk', certificate), ('old-set', old / 'set', certificate), ('changed-set', work / 'set', None)):
            result['runs'].append(run(name, engine, native / 'runtime', install, framework, out, ui, dialogs, expected, need))
            save()
            print(json.dumps({'run': name, 'failures': [f for f in failures if f.startswith(name + ':')]}, ensure_ascii=False), flush=True)
        result['passed'] = not failures
    except Exception as error:
        failures.append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        shutil.rmtree(work, ignore_errors=True)
        shutil.rmtree(system, ignore_errors=True)
        save()
    require(result['passed'], 'Old app gate failed:\n' + '\n'.join(failures))


if __name__ == '__main__':
    main()
