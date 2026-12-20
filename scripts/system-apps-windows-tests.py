"""System apps on Windows (art/framework/SYSTEM-APPS.md, M4 groundwork): the
system apps fixture (samples/art-system, built in CI by
scripts/system-apps-fixture.py) run by run-app inside its AppContainer, the
client app installed as a user's app and the system fixture installed from a
pinned folder (--system-apps FOLDER MANIFEST_SHA256), driven from outside as
a user does.

The accepted run must run to a clean close with:
- the engine staging the four pinned files of the folder at /system;
- the original parsers installing the system fixture from
  /system/priv-app/AndroDosSystemFixture as a privileged system app
  (FLAG_SYSTEM, PRIVATE_FLAG_PRIVILEGED, a UID and data directory of its own);
- the original SystemConfig reading the privileged permission allowlist, the
  feature and the power-save allowlist, and the original
  DefaultPermissionGrantPolicy reading the default grants (and dropping the
  entry for the client app, which is not a system app);
- the system fixture's permissions: READ_PRIVILEGED_PHONE_STATE granted by
  its allowlist entry, INSTALL_PACKAGES (privileged, not listed) refused,
  READ_CONTACTS granted by default-permissions, CAMERA not granted,
  ACCESS_NETWORK_STATE granted (normal);
- the client app's view (system.txt), each read back: its Binder call to the
  system fixture's exported service (the service's answer, the caller UID it
  saw, its own permissions), the rows of the system fixture's content
  provider, PackageManager's answers about the system fixture, the feature,
  the power-save allowlist, and the bind to the service that is not exported
  refused with a SecurityException;
- the window, read back from outside: the service's answer (blue), the
  provider's answer (green) and the privileged permissions (red), each where
  the app laid it out.

The negative run (the folder with a file changed after its manifest was
written) must be refused by the engine before the app starts: no window, a
failed run, the engine's message naming the file. No log may show a heap
corruption (0xC0000374) or an engine fault.
"""
import argparse, importlib.util, json, os, platform, re, shutil, subprocess, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('framework_windows_tests', ROOT / 'scripts/framework-windows-tests.py')
tests = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tests)
spec = importlib.util.spec_from_file_location('split_apk_windows_tests', ROOT / 'scripts/split-apk-windows-tests.py')
split = importlib.util.module_from_spec(spec)
spec.loader.exec_module(split)
require, sha = tests.require, tests.sha
bmp_pixel, close_to, read_report, wait = split.bmp_pixel, split.close_to, split.read_report, split.wait

APP_ID = 'com.androdos.systemclient'
SYSTEM = 'com.androdos.systemfixture'
SERVICE_REPLY = 'echo hello from system'
PROVIDER_ANSWER = 'provider: answer=42'
PERMISSION_ROW = 'privileged: granted refused'
COLORS = {'service': (0, 0, 255), 'provider': (0, 160, 0), 'permission': (255, 0, 0)}
PERMISSIONS = {  # the system fixture's requested permissions: install-time decision, and what it holds in the end
    'READ_PRIVILEGED_PHONE_STATE': ('granted privileged allowlisted', 'granted'),
    'INSTALL_PACKAGES': ('refused privileged not in privapp-permissions allowlist', 'denied'),
    'READ_CONTACTS': ('runtime', 'granted'),
    'CAMERA': ('runtime', 'denied'),
    'ACCESS_NETWORK_STATE': ('granted normal', 'granted'),
}
FAULTS = re.compile(r'c0000374|ANDRODOS_(ENGINE_FAULT|ART_CRASH|ENGINE_CRASH)', re.I)


def run(name, engine, runtime, client, folder, manifest_sha256, framework, out, ui, accepted):
    """One run-app process over a fresh profile."""
    root = Path(tempfile.gettempdir()) / 'AndroDos system apps שלום'
    profile = 'AndroDos.App.' + APP_ID
    shutil.rmtree(root, ignore_errors=True)
    tests.delete_app_profile(profile)
    files = root / APP_ID / 'first/user/0' / APP_ID / 'files'
    env = dict(os.environ)
    for variable in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST'):
        env.pop(variable, None)
    record = {'run': name, 'folder': sorted(p.relative_to(folder).as_posix() for p in folder.rglob('*') if p.is_file())}
    started = time.time()
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(client), str(framework), sha(framework), str(root), APP_ID,
                             '--system-apps', str(folder), manifest_sha256],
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
            record['system'] = read_report(files / 'system.txt')
            time.sleep(1)
            shot = ui.capture(h)
            (out / (name + '-window.bmp')).write_bytes(shot)
            record['window_size'] = list(ui.size(h))
            record['window'] = window_facts(shot, record['system'])
            h = ui.window(5) or h
            if proc.poll() is None:
                ui.close(h)
            proc.wait(timeout=180)
        else:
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
        private = tests.host_private_strings(root, folder)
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
    pick = lambda prefix: [l for l in lines if l.startswith(prefix)]
    record['staged'] = pick('ANDRODOS_SYSTEM_APPS_STAGED ')
    record['installed'] = pick('ANDRODOS_SYSTEM_PACKAGE_INSTALLED ')
    record['package_refused'] = pick('ANDRODOS_SYSTEM_PACKAGE_REFUSED ')
    record['config'] = pick('ANDRODOS_SYSTEM_CONFIG ')
    record['platform_permissions'] = pick('ANDRODOS_PLATFORM_PERMISSIONS ')
    record['permissions'] = pick('ANDRODOS_SYSTEM_PERMISSION ')
    record['privapp_refused'] = pick('ANDRODOS_PRIVAPP_PERMISSION_REFUSED ')
    record['default_permissions'] = pick('ANDRODOS_DEFAULT_PERMISSIONS ')
    record['providers'] = pick('ANDRODOS_SYSTEM_PROVIDER')
    record['service_denied'] = pick('ANDRODOS_SYSTEM_SERVICE_DENIED ')
    record['engine_message'] = [l for l in lines if 'system apps' in l.lower() and not l.startswith('ANDRODOS_')][:5]
    record['app_paths_lines'] = len(pick('ANDRODOS_APP_PATHS '))
    record['child_failed'] = any(l.startswith('AppContainer child exit ') for l in lines)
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


def window_facts(shot, report):
    facts = {}
    for row, color in COLORS.items():
        rect = (report.get(row + '_rect') or [''])[-1].split(',')
        if len(rect) != 4:
            facts[row] = {'rect': None}
            continue
        x, y, w, h = map(int, rect)
        others = [c for k, c in COLORS.items() if k != row]
        facts[row] = {'rect': [x, y, w, h],
                      'color_pixels': sum(1 for yy in range(y, y + h) for xx in range(x, x + w) if close_to(bmp_pixel(shot, xx, yy), color, 48)),
                      'other_color_pixels': sum(1 for yy in range(y, y + h, 2) for xx in range(x, x + w, 2)
                                                if any(close_to(bmp_pixel(shot, xx, yy), c, 48) for c in others))}
    return facts


def check_accepted(record, manifest_sha256, failures):
    name = record['run']
    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    proof = record.get('proof') or {}
    need(not record.get('error'), 'driver error %s' % record.get('error'))
    need(record.get('exit') == 0 and proof.get('passed') is True and proof.get('app_ran_and_closed') is True, 'the app did not run and close cleanly')
    need(proof.get('appcontainer') == 1 and proof.get('host_read') == -5, 'not isolated in its AppContainer')
    need(proof.get('system_app_files') == 4, 'the engine did not stage four system files: %r' % proof.get('system_app_files'))
    need(len(record['staged']) == 1 and record['staged'][0].startswith('ANDRODOS_SYSTEM_APPS_STAGED files=4 ')
         and record['staged'][0].endswith(' manifest=' + manifest_sha256), 'staging line %r' % record['staged'])
    need(not record['faults'], 'faults in the log: %r' % record['faults'])
    need(record.get('guest_paths_ok'), 'guest paths: %s' % record.get('guest_paths_error'))
    need(not record['package_refused'], 'a system package was refused: %r' % record['package_refused'])
    # PackageManager's scan: a privileged system app.
    installed = record['installed']
    need(len(installed) == 1, 'expected one installed system package, got %r' % installed)
    facts = dict(p.split('=', 1) for p in installed[0].split(' ')[1:]) if installed else {}
    need(facts.get('package') == SYSTEM and facts.get('versionCode') == '3' and facts.get('path') == '/system/priv-app/AndroDosSystemFixture'
         and facts.get('privileged') == 'true' and facts.get('certificates') == '1', 'install line %r' % installed)
    flags = int(facts.get('flags', '0x0'), 16)
    private_flags = int(facts.get('privateFlags', '0x0'), 16)
    need(flags & 1 and private_flags & 8, 'FLAG_SYSTEM and PRIVATE_FLAG_PRIVILEGED not set: flags 0x%x privateFlags 0x%x' % (flags, private_flags))
    system_uid = facts.get('uid')
    # SystemConfig and the platform's permissions.
    need(len(record['config']) == 1 and 'privapp_packages=[%s]' % SYSTEM in record['config'][0]
         and 'com.androdos.systemfixture.feature.SYSTEM_APPS' in record['config'][0]
         and 'allow_in_power_save=[%s]' % SYSTEM in record['config'][0], 'SystemConfig line %r' % record['config'])
    count = re.match(r'ANDRODOS_PLATFORM_PERMISSIONS count=(\d+)$', (record['platform_permissions'] or [''])[0])
    need(count and int(count.group(1)) > 500, 'platform permissions %r' % record['platform_permissions'])
    decisions = {}
    for line in record['permissions']:
        m = re.match(r'ANDRODOS_SYSTEM_PERMISSION package=(\S+) permission=(\S+) .*?decision=(.*)$', line)
        if m and m.group(1) == SYSTEM:
            decisions.setdefault(m.group(2).rsplit('.', 1)[-1], []).append(m.group(3))
    for permission, (install, _) in PERMISSIONS.items():
        need((decisions.get(permission) or [None])[0] == install, '%s install decision %r, expected %r' % (permission, decisions.get(permission), install))
    need(decisions.get('READ_CONTACTS', [None, None])[1:] == ['granted default'], 'READ_CONTACTS default grant %r' % decisions.get('READ_CONTACTS'))
    need(record['privapp_refused'] == ['ANDRODOS_PRIVAPP_PERMISSION_REFUSED package=%s permission=android.permission.INSTALL_PACKAGES path=/system/priv-app/AndroDosSystemFixture' % SYSTEM],
         'privileged permission refusal %r' % record['privapp_refused'])
    need(record['default_permissions'] == ['ANDRODOS_DEFAULT_PERMISSIONS packages=[%s]' % SYSTEM],
         'DefaultPermissionGrantPolicy read %r (the client app is not a system app)' % record['default_permissions'])
    need(any(l.startswith('ANDRODOS_SYSTEM_PROVIDER created authority=com.androdos.systemfixture.config package=%s class=%s.ConfigProvider' % (SYSTEM, SYSTEM))
             for l in record['providers']) and not any(' failed ' in l for l in record['providers']), 'provider lines %r' % record['providers'])
    need(len(record['service_denied']) == 1 and record['service_denied'][0].startswith(
        'ANDRODOS_SYSTEM_SERVICE_DENIED service=%s/%s.PrivateService requires=not exported from uid ' % (SYSTEM, SYSTEM)), 'service denial %r' % record['service_denied'])
    # The client app's view.
    need(record.get('done') is True, 'the client did not finish its report')
    s = record.get('system') or {}
    one = lambda key: (s.get(key) or [None])[-1]
    need('error' not in s, 'the app reported errors: %r' % s.get('error'))
    need(one('bind') == 'true' and one('service_connected') == SYSTEM + '/.EchoService' and one('service_descriptor') == 'com.androdos.systemfixture.IEcho'
         and one('service_alive') == 'true true' and one('service_handled') == 'true', 'service connection %r' % {k: one(k) for k in ('bind', 'service_connected', 'service_descriptor', 'service_alive', 'service_handled')})
    need(one('service_reply') == SERVICE_REPLY, 'service reply %r' % one('service_reply'))
    held = ','.join('%s:%s' % (p, final) for p, (_, final) in PERMISSIONS.items())
    need(one('service_detail') == 'package=%s caller_uid=%s system=true permissions=%s' % (SYSTEM, one('client_uid'), held),
         'service detail %r' % one('service_detail'))
    need(one('provider_rows') == 'answer:42;package:%s;system:true;path:/settings;' % SYSTEM and one('provider_selected') == '1'
         and one('provider_answer') == PROVIDER_ANSWER, 'provider %r' % {k: one(k) for k in ('provider_rows', 'provider_selected', 'provider_answer')})
    need((one('private_bind') or '').startswith('SecurityException Not allowed to bind to service'), 'bind to the service that is not exported %r' % one('private_bind'))
    dump = one('system_dump') or ''
    dumped = re.search(r'privateFlags=0x([0-9a-f]+)', dump)
    need(one('system_flag') == 'true' and dumped and int(dumped.group(1), 16) & 8 and one('system_uid') == system_uid
         and one('system_source_dir') == '/system/priv-app/AndroDosSystemFixture/AndroDosSystemFixture.apk'
         and one('system_data_dir') == '/data/user/0/' + SYSTEM and one('system_version') == '3',
         'the system fixture as PackageManager reports it %r' % {k: one(k) for k in ('system_flag', 'system_uid', 'system_source_dir', 'system_data_dir', 'system_version', 'system_dump')})
    for permission, (_, final) in PERMISSIONS.items():
        need(one('pm_' + permission) == final, 'PackageManager.checkPermission(%s) %r, expected %r' % (permission, one('pm_' + permission), final))
    need(one('client_echo_permission') == 'true' and one('client_read_contacts') == 'false', 'the client app\'s permissions %r %r' % (one('client_echo_permission'), one('client_read_contacts')))
    need(one('feature') == 'true' and one('feature_absent') == 'false' and one('power_save_allowlisted') == 'true',
         'system configuration %r' % {k: one(k) for k in ('feature', 'feature_absent', 'power_save_allowlisted')})
    for row, text in (('service', SERVICE_REPLY), ('provider', PROVIDER_ANSWER), ('permission', PERMISSION_ROW)):
        need(one(row + '_shown') == 'true ' + text, '%s row %r' % (row, one(row + '_shown')))
    w = record.get('window') or {}
    width, height = record.get('window_size') or (0, 0)
    for row in COLORS:
        f = w.get(row) or {}
        rect = f.get('rect')
        need(rect and rect[2] > 0 and rect[3] > 0 and rect[0] + rect[2] <= width and rect[1] + rect[3] <= height, '%s not inside the window: %r (%dx%d)' % (row, rect, width, height))
        need((f.get('color_pixels') or 0) >= 40 and (f.get('other_color_pixels') or 0) == 0,
             '%s text in the window: %r pixels of its colour, %r of the others' % (row, f.get('color_pixels'), f.get('other_color_pixels')))


def check_refused(record, changed, failures):
    name = record['run']
    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    proof = record.get('proof') or {}
    need(not record.get('error'), 'driver error %s' % record.get('error'))
    need(record.get('exit') not in (0, None) and record.get('proof') is None and not record.get('child_failed'),
         'the folder was not refused by the engine: exit %r proof %r' % (record.get('exit'), proof))
    need(record.get('window_appeared') is False, 'a window appeared')
    need(record['app_paths_lines'] == 0 and not record['installed'] and not record['staged'], 'the app or a system package ran: %r' % record['installed'])
    need(record['engine_message'] == ['Changed system apps file: ' + changed], 'engine message %r' % record['engine_message'])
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
    require((native / 'runtime/AndroDosFrameworkResources.dll').exists(), 'The system apps fixture needs the resource provider (resource_probe)')
    require(not (native / 'runtime/libEGL.dll').exists() and not (native / 'runtime/libGLESv2.dll').exists(), 'Unverified ANGLE in runtime bundle')
    fixture = Path(a.resource_fixture).resolve()
    fixture_report = json.loads((fixture / 'report.json').read_text())
    font_apk = fixture / 'resource-fixture.apk'
    require(fixture_report['official_apk_v2_verified'] and fixture_report['apk']['sha256'] == sha(font_apk), 'Changed signed resource APK')
    system_dir = fixture / 'system-apps'
    report = json.loads((system_dir / 'report.json').read_text())
    require(report['official_apk_v2_verified'] and report['system_package'] == SYSTEM and report['client_package'] == APP_ID, 'Unverified system apps fixture')
    source = ROOT / 'samples/art-system'
    require(sorted(report['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)} for f in source.rglob('*') if f.is_file()], key=lambda r: r['file']),
            'Changed system apps fixture sources')
    client = system_dir / report['client']['file']
    require(sha(client) == report['client']['sha256'], 'Changed signed client APK')
    folder = system_dir / 'set'
    manifest_sha256 = sha(folder / 'system-apps.sha256')
    require(manifest_sha256 == report['manifest_sha256'], 'Changed system apps manifest')
    present = sorted(p.relative_to(folder).as_posix() for p in folder.rglob('*') if p.is_file())
    require(present == sorted([f['path'] for f in report['files']] + ['system-apps.sha256']), 'Unexpected files in the system apps folder: %r' % present)
    for row in report['files']:
        require(sha(folder / row['path']) == row['sha256'], 'Changed system apps file ' + row['path'])
    changed = report['negative']['negative-changed']['changed']
    system = native / 'runtime/system'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture': {k: report[k] for k in ('files', 'manifest_sha256', 'client', 'certificate_sha256', 'negative')}, 'runs': [], 'failures': []}
    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    ui = tests.ProductRunUser()
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        save()
        for name in ('system-apps', 'negative-changed'):
            accepted = name == 'system-apps'
            record = run(name, engine, native / 'runtime', client, folder if accepted else system_dir / name, manifest_sha256, framework, out, ui, accepted)
            if accepted:
                check_accepted(record, manifest_sha256, result['failures'])
            else:
                check_refused(record, changed, result['failures'])
            result['runs'].append(record)
            save()
            print(json.dumps({'run': name, 'failures': [f for f in result['failures'] if f.startswith(name + ':')]}, ensure_ascii=False), flush=True)
        result['passed'] = not result['failures'] and len(result['runs']) == 2
    except Exception as error:
        result['failures'].append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        shutil.rmtree(system, ignore_errors=True)
        save()
    require(result['passed'], 'System apps gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
