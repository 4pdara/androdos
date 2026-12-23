"""The PC's Bluetooth for apps (art/framework/BLUETOOTH-HOST.md): the Bluetooth
fixture (samples/art-bluetooth, built in CI by scripts/bluetooth-fixture.py)
asks for the permission and uses the framework's Low Energy and classic classes; run by
run-app inside its AppContainer, driven from outside as a user does. All but
the last run use the engine's simulated devices (ANDRODOS_BLUETOOTH_TEST).

Runs:
- allowed: no decision yet. Scanning, connecting, pairing and the list must
  throw SecurityException until the script answers Yes in the engine's
  question. Then the app must find the device with filters, in batches, by a
  PendingIntent and at its first match; connect, discover, read, write, get
  notifications in order, pair, and hear when the device goes. Then the classic
  device: search, its class and services, a socket with more than fits on the way
  and a late reader, the device's end, a close from another thread while it
  connects and while it reads, no such service, pairing by a secure socket, and
  A2DP and HEADSET before and after it. While a scan, a connection with its
  notifications and a socket are open the decision is taken back in the engine's
  file: all of it ends, and SecurityException again.
- denied: the user's No is in the file. No question and nothing is opened.
- none: a PC without Bluetooth. No feature, no adapter, no question.
- off: turned off in Windows. The app sees it off, asks to turn it on
  (ACTION_REQUEST_ENABLE), hears the change, and everything works.
- hostile: a command that is not as the engine expects, while everything is
  open. The engine must close it all, open nothing again, and end as usual.
- legacy: an app for Android 11, whose permissions come with the
  installation: the engine asks when it first looks for devices.
- windows: allowed, with Windows' own Bluetooth. What the runner has is
  recorded, not required; without a radio it must be as in none, but for the
  permission, which the user has already given.

Every run must end with a clean close (the proof passed, AppContainer), and
nothing the engine or the app's process printed may name a device.
"""
import argparse, importlib.util, json, os, platform, re, shutil, subprocess, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('file_pick_windows_tests', ROOT / 'scripts/file-pick-windows-tests.py')
pick = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pick)
tests = pick.tests
require, sha, wait = tests.require, tests.sha, pick.wait

IDYES = 6
FAULTS = pick.FAULTS
# run: fixture, ANDRODOS_BLUETOOTH_TEST, the file with the decisions before it, what the script does once everything is open
RUNS = {'allowed': ('bluetooth', '1', None, 'back'), 'denied': ('bluetooth', '1', 'bluetooth=denied\n', None), 'none': ('bluetooth', 'none', None, None),
        'off': ('bluetooth', 'off', 'bluetooth=allowed\n', 'finish'), 'hostile': ('bluetooth', '1', 'bluetooth=allowed\n', 'hostile'),
        'legacy': ('legacy', '1', 'location=allowed\n', 'back'), 'windows': ('bluetooth', None, 'bluetooth=allowed\n', None)}
ASKED = ('allowed', 'legacy')
# The simulated devices (engine/src/bluetooth_simulated.cpp) in any spelling, and any address.
DEVICE = re.compile(r'f0.?ad.?d0.?51|00.?ad.?d0.?51|AndroDos.(test|beacon|echo)|\b[0-9a-f]{2}([:-][0-9a-f]{2}){5}\b', re.I)
NONE = {'features': 'false false', 'adapter': 'null null', 'setting': '0', 'scan_permission': 'false', 'connect_permission': 'false'}
THERE = {'features': 'true true', 'adapter': 'there there'}
# Android's own words for a socket that ended, and for one that did not connect.
READ_ENDED = 'bt socket closed, read return: -1'
NOT_CONNECTED = 'read failed, socket might closed or timeout, read ret: -1'
# What the fixture reports of the simulated devices.
WORKS = {'scan_permission': 'true', 'connect_permission': 'true', 'address': '02:00:00:00:00:00', 'bonded': '0', 'advertises': 'false', 'audio': '0 0',
         'disabled': 'false', 'scan': 'result 1', 'found': 'AndroDos test|AndroDos test|-50|true|true|[a9d05100-0000-4000-8000-00616e64726f]|3|10',
         'filtered': '1', 'batch': 'many', 'all': '2', 'first_match': 'result 2 1', 'intent': '0', 'intents': 'some', 'stopped': 'quiet',
         'socket': 'failed', 'absent': 'failed', 'connected': '0 2', 'connection': '2 1', 'discovered': '0',
         'services': '1800:2a00/2/0, 5100:5101/2/0,5102/14/1,5103/48/1,5104/2/0,', 'read': '0 readable', 'write': '0 0', 'written': '0 hello',
         'write_unanswered': '0 0', 'written_unanswered': '0 again and again', 'description': '0 What was written last', 'not_readable': 'false',
         'mtu': '0 247', 'listening': 'true 0 0', 'notified': 'in order', 'silenced': 'true 0 0', 'silence': 'quiet', 'secret': '0 secret',
         'bonds': '11 12', 'paired': '1 12 true', 'changed': 'yes', 'gone': '8 0', 'disconnected': '0 0', 'rssi': 'known',
         'search': 'true true', 'searched': 'AndroDos echo|418|-60|1|10', 'searching': 'true', 'search_ended': 'true false',
         'search_again': 'true true true true', 'search_stopped': 'true', 'known_services': 'null', 'services_asked': 'true 4 true',
         'socket_open': 'true true 10', 'echo': 'hello', 'available': '3 3 0', 'much': 'waited same true', 'device_closed': READ_ENDED,
         'write_after': 'failed', 'links': 'on off', 'closed_meanwhile': NOT_CONNECTED, 'no_service': NOT_CONNECTED, 'server': 'failed',
         'proxies': 'true true true true', 'sound_before': '0 0 0 0 0 0', 'secure': '11 12 12 2', 'sound_changed': '0 2', 'sound': '1 2 2 1 2 2',
         'device': 'AndroDos echo|1|418|true|4', 'closed_reading': READ_ENDED}


def expected(name):
    """What the app must report, by run; the windows run is judged in run()."""
    if name == 'none':
        return dict(NONE)
    if name == 'denied':
        return dict(THERE, setting='1', before='refused', scan_permission='false', connect_permission='false', after='refused')
    rows = dict(THERE, **WORKS)
    rows.update(before={'allowed': 'refused', 'legacy': 'installed'}.get(name, 'held'), setting='0' if name == 'off' else '1',
                enabled='false 10' if name == 'off' else 'true 12')
    if name != 'legacy':
        rows['advertising'] = 'failed'  # asked for with Android 12's permission
    if name == 'off':
        rows.update(scanner='null', turned_on='ok true', states='11 12', still='open', socket_still='read 7')
    else:
        rows.update(lost='133 0', after_that='quiet', scan_ended='failed', socket_lost=READ_ENDED)
    if name == 'allowed':
        rows['after'] = 'refused'
    if name == 'hostile':
        rows.update(sent='11111', more='failed', then='false', more_sockets='failed')
    return rows


def run(name, engine, runtime, apks, framework, out, ui, dialogs, failures):
    fixture, test, decisions, act = RUNS[name]
    app_id, apk = apks[fixture]
    root = Path(tempfile.gettempdir()) / ('AndroDos bluetooth שלום ' + name)
    profile = 'AndroDos.App.' + app_id
    shutil.rmtree(root, ignore_errors=True)
    tests.delete_app_profile(profile)
    home = root / app_id
    files = home / 'first/user/0' / app_id / 'files'
    kept = home / 'device-access.txt'
    home.mkdir(parents=True)
    if decisions:
        kept.write_bytes(decisions.encode())  # as the manager writes it
    record = {'run': name}

    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    env = {k: v for k, v in os.environ.items() if k not in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST', 'ANDRODOS_BLUETOOTH_TEST')}
    if test:
        env['ANDRODOS_BLUETOOTH_TEST'] = test
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(apk), str(framework), sha(framework), str(root), app_id],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
    output = {}
    readers = [threading.Thread(target=lambda key, stream: output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
               for key, stream in [('stdout', proc.stdout), ('stderr', proc.stderr)]]
    for reader in readers:
        reader.start()
    report = lambda: pick.read_report(files / 'bluetooth.txt')
    said = lambda key: wait(lambda: key in report() or proc.poll() is not None, 240) and key in report()
    try:
        h = ui.window(420)
        require(h, name + ': no app window')
        if name in ASKED:
            box = dialogs.wait(proc.pid, 120)
            need(box, 'no question about Bluetooth')
            if box:
                time.sleep(2)  # Yes is disabled for the first second
                dialogs.user.PostMessageW(dialogs.user.GetDlgItem(box, IDYES), pick.BM_CLICK, 0, 0)
                need(dialogs.gone(box, 30), 'the question stayed open')
        if act:
            need(said('again'), 'the app did not come to the end of its steps')
            time.sleep(2)
            if act == 'back':
                kept.write_bytes(b'bluetooth=denied\n')
            else:
                (files / act).write_text('')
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
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
    record['exit'] = proc.returncode
    stdout, stderr = output.get('stdout', ''), output.get('stderr', '')
    held = sorted({line.split('=')[0][:60] for text in (stdout, stderr) for line in text.splitlines() if DEVICE.search(line)})
    need(not held, 'a device in what was printed, in lines that start with %r' % held)
    if name != 'windows' or not held:  # never a real device in the uploaded results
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
    lines = record['lines'] = [l[l.index('ANDRODOS_BLUETOOTH '):][:200].strip() for l in stderr.splitlines() if 'ANDRODOS_BLUETOOTH ' in l]
    got = record['report']
    has = lambda line: 'ANDRODOS_BLUETOOTH ' + line in lines
    questions = [l for l in stderr.splitlines() if 'ANDRODOS_DEVICE_ACCESS device=bluetooth question=' in l]
    need('failed' not in got, 'the app failed: %r' % got.get('failed'))
    need(not has('stop=late') and not has('stopped reason=slow'), 'the Bluetooth broker: %r' % lines)
    need(has('stopped reason=command') == (name == 'hostile'), 'the engine and commands: %r' % lines)
    if name == 'windows':
        need(has('open source=windows'), 'not Windows\' Bluetooth: %r' % lines)
        if got.get('features') == 'false false':
            need(has('state=none'), 'no features with a radio: %r' % lines)
            # The user's Yes is in the file, and stays theirs without a radio, as on a phone.
            for key, value in {**NONE, 'scan_permission': 'true', 'connect_permission': 'true'}.items():
                need(got.get(key) == value, '%s: %r, expected %r' % (key, got.get(key), value))
        else:
            need(got.get('adapter') == 'there there' and got.get('enabled') in ('true 12', 'false 10'), 'not an answer: %r' % got)
        return record
    for key, value in expected(name).items():
        need(got.get(key) == value, '%s: %r, expected %r' % (key, got.get(key), value))
    need(has('open source=test'), 'not the simulated device: %r' % lines)
    need(len(questions) == (name in ASKED) and all('question=allowed' in l for l in questions), 'questions: %r' % questions)
    if name in ('none', 'denied'):
        need(has('state=' + ('none' if name == 'none' else 'on')) and has('closed connections=0') and not has('scan open'), 'something was opened: %r' % lines)
        return record
    need(has('scan open') and has('scan closed reason=stopped') and has('paired') and has('closed connections=4'), 'opened and closed: %r' % lines)
    need(has('looking') and has('looked') and has('closed sockets=6'), 'the classic part: %r' % lines)
    need(has('state=refused') == has('scan closed reason=refused') == (act == 'back'), 'taking it back: %r' % lines)
    need(has('state=off') == (name == 'off'), 'the state of the radio: %r' % lines)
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
    bluetooth_dir = fixture / 'bluetooth'
    bluetooth_report = json.loads((bluetooth_dir / 'report.json').read_text())
    apks = {name: (row['package'], bluetooth_dir / row['file']) for name, row in bluetooth_report['apps'].items()}
    require(bluetooth_report['official_apk_v2_verified'] and set(apks) == {'bluetooth', 'legacy'}
            and all(sha(bluetooth_dir / row['file']) == row['sha256'] for row in bluetooth_report['apps'].values()), 'Unverified Bluetooth fixture')
    source_dir = ROOT / 'samples/art-bluetooth'
    require(sorted(bluetooth_report['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source_dir).as_posix(), 'sha256': sha(f)}
            for f in source_dir.rglob('*') if f.is_file()], key=lambda r: r['file']), 'Changed Bluetooth fixture sources')
    system = native / 'runtime/system'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixtures': bluetooth_report['apps'], 'runs': [], 'failures': []}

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
    require(result['passed'], 'Bluetooth gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
