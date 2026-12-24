"""The PC's location for apps (art/framework/LOCATION-HOST.md): the location
fixture (samples/art-location, built in CI by scripts/location-fixture.py)
asks for the permission and uses the framework's LocationManager; run by
run-app inside its AppContainer, driven from outside as a user does.

Runs:
- allowed: no decision yet. Every way to a position must throw
  SecurityException until the script answers Yes in the engine's question.
  With ANDRODOS_LOCATION_TEST=1 the app must then get the engine's test
  position, exact, by a listener, a PendingIntent, getCurrentLocation, the
  passive provider and as the last known one, moving north, and nothing after
  removeUpdates. While it listens again the decision is taken back in the
  engine's file: no more positions, and SecurityException again.
- coarse: an app with only the approximate permission gets positions of at
  least 2000 m that are not the exact ones.
- denied: the user's No is in the file. No question, no position, and the
  engine opens nothing, though the test positions are there.
- off: ANDRODOS_LOCATION_TEST=off, a PC whose location is turned off in
  Windows: the providers exist and are disabled, the listener hears so at
  once, and getCurrentLocation answers null.
- windows: allowed, with Windows' own location service. What the runner has
  is recorded, not required: a position, none, or turned off. The app must
  get a clear answer and everything must end as usual.

- wifi: the Wi-Fi fixture (art/framework/WIFI-HOST.md), with the engine's
  made-up networks (ANDRODOS_WIFI_TEST=1): the name of the PC's network, a scan
  and its results; a network described by its beginning is joined only after
  Yes, and left when the app no longer asks for it; a wrong passphrase is
  "unavailable". No Windows runner has Wi-Fi: Windows' own part is not run.
- wifi-denied: without the location no name, no scan and no results.
- hello: the Windows Hello fixture (art/framework/HELLO-HOST.md) with a made-up
  user (ANDRODOS_HELLO_TEST): one who shows who they are, one who closes the
  question, one who does nothing until the app takes it back, one Windows locked
  out. A strong biometric does not exist, whatever the PC has.
- hello-windows: Windows' own answer. No runner has Windows Hello: the app must
  hear that there is no sensor, or that nobody set one up. The box itself is not run.
- install: the store fixture (art/framework/INSTALL-HOST.md): an app hands the
  files of others to the engine, which starts scripts/install-answer.py in
  AndroDos's place: installed, cancelled, not whole, given up, and a file the
  older way. Nobody can change the files once they were handed over.
- install-none: the same app where nothing can install.

Every run must end with a clean close (the proof passed, AppContainer), and
nothing the engine or the app's process printed may hold a position.
"""
import argparse, importlib.util, json, os, platform, re, shutil, subprocess, sys, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('file_pick_windows_tests', ROOT / 'scripts/file-pick-windows-tests.py')
pick = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pick)
tests = pick.tests
require, sha, wait = tests.require, tests.sha, pick.wait

IDYES, IDNO = 6, 7
FAULTS = pick.FAULTS
# run: fixture, ANDRODOS_LOCATION_TEST, the decision before it
RUNS = {'allowed': ('location', '1', None), 'coarse': ('coarse', '1', 'allowed'), 'denied': ('location', '1', 'denied'),
        'off': ('location', 'off', 'allowed'), 'windows': ('location', None, 'allowed'),
        'wifi': ('wifi', None, 'allowed'), 'wifi-denied': ('wifi', None, 'denied'),
        'hello': ('hello', None, None), 'hello-windows': ('hello', None, None),
        'install': ('store', None, None), 'install-none': ('store', None, None)}
WIFI_QUESTIONS = [False, True, True, True]  # what the user answers, in the fixture's order
# The test position (engine/src/location_wire.h) in any spelling; in the lines about the location, any two numbers that could be a position.
POSITION = re.compile(r'33[.,]5\d{3}|32[.,]4876')
PAIR = re.compile(r'-?\d{1,3}\.\d{3,}\s*(,|;|%2C)\s*-?\d{1,3}\.\d{3,}', re.I)
FACTS = {'features': 'true true false', 'providers': '[passive, network, fused, gps]', 'satellites': 'false', 'geocoder': 'false', 'last': 'none',
         'mock': 'refused', 'unknown': 'refused'}


def expected(name):
    """What the app must report, by run; the windows run is judged in run()."""
    if name == 'wifi':
        return {'name': '"AndroDos Home"', 'scan': 'true true', 'settings': 'true', 'no': 'unavailable', 'yes': 'available', 'bound': 'true', 'on': '"Lamp-1234"',
                'back': '"AndroDos Home"', 'wrong': 'unavailable', 'after': '"AndroDos Home"', 'secret': 'available "Plug \u05e9\u05e7\u05e2"',
                'results': '[/2412/-80/wpa3, AndroDos Home/5180/-48/wpa2, Lamp-1234/2437/-40/open, Lamp-9/2412/-70/open, Plug \u05e9\u05e7\u05e2/2462/-55/wpa2]'}
    if name == 'wifi-denied':
        return {'name': '<unknown ssid>', 'scan': 'false false', 'results': '[]', 'settings': 'true'}
    if name == 'hello':
        return {'weak': '0', 'strong': '12', 'credential': '11', 'weak_or_credential': '0', 'yes': 'in 2', 'no': 'error 10', 'left': 'error 5', 'locked': 'error 7',
                'strong_asked': 'error 12'}
    if name == 'install':
        return {'may': 'true', 'names': '[base.apk, split \u05e2\u05d1\u05e8\u05d9\u05ea.apk]', 'read': 'the base', 'mine': '1 0.8', 'installed': 'asked 0 com.example.one', 'gone': 'true',
                'cancelled': 'asked 3 null', 'still_open': 'Files still open', 'sealed': 'refused', 'not_whole': 'asked 4 null', 'abandoned': '0', 'finished': '+---', 'resolves': 'true'}
    if name == 'install-none':
        return {'may': 'true', 'refused': 'User restriction prevents installing'}
    if name == 'hello-windows':
        return {'strong': '12', 'credential': '11', 'weak_or_credential': '11', 'strong_asked': 'error 12'}
    if name == 'denied':
        return {'before': 'refused', 'fine': 'false', 'coarse': 'false', 'after': 'refused'}
    rows = dict(FACTS, before='refused' if name == 'allowed' else 'held', fine='false' if name == 'coarse' else 'true', coarse='true', removed='quiet')
    if name == 'off':
        rows.update(enabled='false false', setting='0', switched='-gps', current='null', updates='none', intent='none', passive='none', known='none')
    elif name in ('allowed', 'coarse'):
        kind = 'approximate' if name == 'coarse' else 'exact'
        rows.update(enabled='true true', setting='3', switched='no', current=kind, updates=kind, intent=kind, passive=kind, known=kind,
                    moves='none' if name == 'coarse' else 'north')
    if name == 'allowed':
        rows['taken_back'] = 'quiet refused'
    return {k: v for k, v in rows.items() if v is not None}


def run(name, engine, runtime, apks, framework, out, ui, dialogs, failures):
    fixture, test, decision = RUNS[name]
    app_id, apk = apks[fixture]
    root = Path(tempfile.gettempdir()) / ('AndroDos location שלום ' + name)
    profile = 'AndroDos.App.' + app_id
    shutil.rmtree(root, ignore_errors=True)
    tests.delete_app_profile(profile)
    home = root / app_id
    files = home / 'first/user/0' / app_id / 'files'
    kept = home / 'device-access.txt'
    home.mkdir(parents=True)
    if decision:
        kept.write_bytes(('location=%s\n' % decision).encode())  # as the manager writes it
    if name == 'install':
        (home / 'installer.txt').write_bytes('\n'.join(['androdos-launcher 1', sys.executable, str(ROOT / 'scripts/install-answer.py'), '--root', str(root), '--install-from', app_id, '']).encode())
    record = {'run': name}

    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    env = {k: v for k, v in os.environ.items() if k not in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST', 'ANDRODOS_LOCATION_TEST', 'ANDRODOS_WIFI_TEST', 'ANDRODOS_HELLO_TEST')}
    if fixture == 'wifi':
        env['ANDRODOS_WIFI_TEST'] = '1'
    if name == 'hello':
        env['ANDRODOS_HELLO_TEST'] = 'ready,verified,canceled,wait,locked'
    if test:
        env['ANDRODOS_LOCATION_TEST'] = test
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(apk), str(framework), sha(framework), str(root), app_id] + (['--internet'] if fixture == 'wifi' else []),
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
    output = {}
    readers = [threading.Thread(target=lambda key, stream: output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
               for key, stream in [('stdout', proc.stdout), ('stderr', proc.stderr)]]
    for reader in readers:
        reader.start()
    report = lambda: pick.read_report(files / 'location.txt')
    said = lambda key: wait(lambda: key in report() or proc.poll() is not None, 240) and key in report()
    try:
        h = ui.window(420)
        require(h, name + ': no app window')
        if name == 'allowed':
            box = dialogs.wait(proc.pid, 120)
            need(box, 'no question about the location')
            if box:
                time.sleep(2)  # Yes is disabled for the first second
                dialogs.user.PostMessageW(dialogs.user.GetDlgItem(box, IDYES), pick.BM_CLICK, 0, 0)
                need(dialogs.gone(box, 30), 'the question stayed open')
            need(said('again'), 'the app did not listen again')
            time.sleep(3)
            kept.write_bytes(b'location=denied\n')
        elif name == 'wifi':
            for number, yes in enumerate(WIFI_QUESTIONS, 1):
                need(wait(lambda: report().get('asking') == str(number) or proc.poll() is not None, 240), 'the app did not ask for network %d' % number)
                box = dialogs.wait(proc.pid, 120)
                need(box, 'no question about network %d' % number)
                if not box:
                    break
                time.sleep(2)  # Yes is disabled for the first second
                if number == 1:
                    (out / 'wifi-question.bmp').write_bytes(ui.capture(box))
                dialogs.user.PostMessageW(dialogs.user.GetDlgItem(box, IDYES if yes else IDNO), pick.BM_CLICK, 0, 0)
                need(dialogs.gone(box, 30), 'question %d stayed open' % number)
        elif name not in ('denied', 'wifi-denied', 'hello', 'hello-windows', 'install', 'install-none'):
            need(said('again'), 'the app did not finish listening')
            (files / 'finish').write_text('')
        need(said('end'), 'the app did not finish')
        need(not dialogs.of_process(proc.pid), 'a question is open')
        record['report'] = report()
        shown = ui.window(5)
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
        record.setdefault('report', report())
        seen = home / 'installs-seen.txt'
        record['installs'] = [json.loads(line) for line in seen.read_text(encoding='utf-8').splitlines()] if seen.is_file() else []
        record['installs_left'] = sorted(p.name for p in (home / 'installs').glob('*')) if (home / 'installs').is_dir() else []
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
    record['exit'] = proc.returncode
    stdout, stderr = output.get('stdout', ''), output.get('stderr', '')
    held = sorted({line.split('=')[0][:60] for text in (stdout, stderr) for line in text.splitlines()
                   if POSITION.search(line) or 'location' in line.lower() and PAIR.search(line)})
    need(not held, 'a position in what was printed, in lines that start with %r' % held)
    if name != 'windows' or not held:  # never a real position in the uploaded results
        (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
        (out / (name + '.stdout.log')).write_text(stdout, encoding='utf-8')
    try:
        proof = json.loads(stdout or 'null') or {}
    except ValueError:
        proof = {}
    record['proof'] = {k: proof.get(k) for k in ('passed', 'app_ran_and_closed', 'appcontainer', 'profile')}
    need(proc.returncode == 0 and proof.get('passed') is True and proof.get('app_ran_and_closed') is True,
         'run failed: exit %r proof %r' % (proc.returncode, record['proof']))
    need(proof.get('appcontainer') == 1 and proof.get('profile') == profile, 'isolation %r' % record['proof'])
    faults = [l[:200] for l in stderr.splitlines() if FAULTS.search(l)][:5]
    need(not faults, 'faults in the log: %r' % faults)
    lines = record['lines'] = [l[l.index('ANDRODOS_LOCATION'):][:200].strip() for l in stderr.splitlines() if 'ANDRODOS_LOCATION' in l]
    got = record['report']
    opened = [l for l in lines if ' open source=' in l]
    need(not any('stop=late' in l or 'stopped reason=' in l or 'unavailable reason=' in l for l in lines), 'the location broker: %r' % lines)
    if name == 'windows':
        need(got.get('enabled') in ('true true', 'false false'), 'enabled %r' % got.get('enabled'))
        need(got.get('current') in ('real', 'null') and got.get('updates') in ('real', 'none'), 'not an answer: %r' % got)
        need(all('source=windows' in l for l in opened), 'not Windows\' location: %r' % opened)
        need(lines, 'the engine did not ask Windows')
        return record
    for key, value in expected(name).items():
        need(got.get(key) == value, '%s: %r, expected %r' % (key, got.get(key), value))
    if fixture == 'store':
        files = [(row['number'], row['option'], row['files'], row['changed']) for row in record['installs']]
        want = [('1', '--install-from', {'1.apk': 'the base', '2.apk': 'a part'}, False), ('2', '--install-from', {'1.apk': 'x'}, False), ('3', '--install-from', {'1.apk': '\x01'}, False),
                ('5', '--install-from', {'1.apk': 'the older way'}, False)]
        need(files == (want if name == 'install' else []), 'what AndroDos was given: %r' % files)
        need(not record['installs_left'], 'files left behind: %r' % record['installs_left'])
        return record
    if fixture == 'hello':
        answers = [l[l.index('ANDRODOS_HELLO answer='):].strip().split('=')[1] for l in stderr.splitlines() if 'ANDRODOS_HELLO answer=' in l]
        need(answers == (['verified', 'canceled', 'canceled', 'locked'] if name == 'hello' else []), 'answers of the user: %r' % answers)
        if name == 'hello-windows':
            # none: no sensor and no error text of a failed question; unset: Windows Hello that nobody set up
            need((got.get('weak'), got.get('yes'), got.get('no')) in (('12', 'error 12', 'error 12'), ('11', 'error 11', 'error 11')), 'Windows: %r' % got)
        return record
    if fixture == 'wifi':
        joins = [l[l.index('ANDRODOS_WIFI join='):].strip() for l in stderr.splitlines() if 'ANDRODOS_WIFI join=' in l]
        need(joins == (['ANDRODOS_WIFI join=' + x for x in ('declined', 'joined', 'failed', 'joined')] if name == 'wifi' else []), 'joined: %r' % joins)
        need(not re.search('Lamp-|4c616d70|androdos-test|616e64726f', stderr + stdout), 'the name of a network or a passphrase in what was printed')
        return record
    if name in ('allowed', 'coarse'):
        want = 'interval_ms=600000 precise=0' if name == 'coarse' else 'precise=1'
        need(opened and all('source=test' in l for l in opened) and any(want in l for l in opened), 'opened: %r' % opened)
        need(any(' closed reason=stopped ' in l for l in lines), 'removeUpdates did not close the location: %r' % lines)
    else:
        need(not opened, 'the location was opened: %r' % opened)
    if name == 'allowed':
        need('ANDRODOS_LOCATION state=refused' in lines and any(' closed reason=refused ' in l for l in lines), 'taking it back did not close the location: %r' % lines)
        need([l for l in stderr.splitlines() if 'ANDRODOS_DEVICE_ACCESS device=location question=allowed' in l], 'no kept answer in the log')
    if name == 'off':
        need('ANDRODOS_LOCATION state=off' in lines, 'not off: %r' % lines)
    return record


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
    fixture = Path(a.resource_fixture).resolve()
    fixture_report = json.loads((fixture / 'report.json').read_text())
    font_apk = fixture / 'resource-fixture.apk'
    require(fixture_report['official_apk_v2_verified'] and fixture_report['apk']['sha256'] == sha(font_apk), 'Changed signed resource APK')
    location_dir = fixture / 'location'
    location_report = json.loads((location_dir / 'report.json').read_text())
    apks = {name: (row['package'], location_dir / row['file']) for name, row in location_report['apps'].items()}
    require(location_report['official_apk_v2_verified'] and set(apks) == {'location', 'coarse', 'wifi', 'hello', 'store'}
            and all(sha(location_dir / row['file']) == row['sha256'] for row in location_report['apps'].values()), 'Unverified location fixture')
    source_dir = ROOT / 'samples/art-location'
    require(sorted(location_report['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source_dir).as_posix(), 'sha256': sha(f)}
            for f in source_dir.rglob('*') if f.is_file()], key=lambda r: r['file']), 'Changed location fixture sources')
    system = native / 'runtime/system'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixtures': location_report['apps'], 'runs': [], 'failures': []}

    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    ui = tests.ProductRunUser()
    dialogs = pick.Dialogs()
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        save()
        for name in RUNS:
            record = run(name, engine, native / 'runtime', apks, framework, out, ui, dialogs, result['failures'])
            result['runs'].append(record)
            save()
            print(json.dumps({'run': name, 'report': record['report'], 'failures': [f for f in result['failures'] if f.startswith(name + ':')]}, ensure_ascii=False), flush=True)
        result['passed'] = not result['failures'] and len(result['runs']) == len(RUNS)
    except Exception as error:
        result['failures'].append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        shutil.rmtree(system, ignore_errors=True)
        save()
    require(result['passed'], 'Location gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
