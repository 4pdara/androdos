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

A third run, `shared`, has microG in a process of its own, for every app of the
user (SYSTEM-APPS.md "Processes of their own"), under a second name of the
fixture: the same answers; the attestation services refused by microG's own
process too; the app registers for push and is answered (an error: microG's
device registration is off, as the manager writes it before the user agrees, and
nothing here turns it on); microG's settings open in a window of microG's
process and are closed from here; an app that adds a Google account is refused,
after the user was told in its window where to turn that on. microG's sign-in
screen is then opened directly, its button is pressed, and Google's page is
photographed for people to look at. It is a WebView: the product's provider is
in /system, and Windows' WebView2 runtime is brought up to date first where the
image's is too old (webview-windows-tests.py). Nobody signs in. Last, a map of
Google's client library, which microG draws in the app's process. What every
process holds in memory is recorded.

All runs must end with a clean close. No log may show a heap corruption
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
webview = load('webview_windows_tests', 'webview-windows-tests.py')
processes = load('system_app_processes_windows_tests', 'system-app-processes-windows-tests.py')
app_run = load('app_windows_run', 'app-windows-run.py')
require, sha, read_report, wait = tests.require, tests.sha, picker.read_report, picker.wait
APP_ID = 'com.androdos.microgfixture'
MICROG = '9bd06727e62796c0130eb6dab39b73157451582cbd138e86c468acc395d14165'
STATED = 'f0fd6c5b410f25cb25c3b53346c8972fae30f8ee7411df910480ad6b2d60db83'  # what microG's manifest states
SHARED = 'com.androdos.microgshared'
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


def engine_memory():
    """Every engine process: its working set and what it has committed, in MB."""
    r = subprocess.run(['powershell', '-NoProfile', '-Command', "Get-CimInstance Win32_Process -Filter \"Name='AndroDos.Engine.exe'\" | "
                        "ForEach-Object { '{0}|{1}|{2}|{3}' -f $_.ProcessId, $_.WorkingSetSize, $_.PrivatePageCount, $_.CommandLine }"],
                       capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=60)
    rows = []
    for line in r.stdout.splitlines():
        parts = line.split('|', 3)
        if len(parts) == 4 and parts[0].isdigit():
            rows.append({'pid': int(parts[0]), 'working_set_mb': round(int(parts[1]) / 2**20, 1), 'committed_mb': round(int(parts[2]) / 2**20, 1),
                         'command': ' '.join(parts[3].split()[1:2])})
    return rows


def shared_run(engine, runtime, apk, framework, folder, manifest, out, ui, failures):
    name, root = 'shared', Path(tempfile.gettempdir()) / 'AndroDos microG שלום shared'
    shutil.rmtree(root, ignore_errors=True)
    windows, record = processes.Windows(), {'run': name, 'screens': {}}

    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    run = processes.Run(name, engine, runtime, apk, framework, root, folder, manifest, out, package=SHARED, extra=['--internet'])
    report = lambda: read_report(run.files / 'microg.txt')
    seen = set()

    def other(client):
        """A window of another process than the app's, not seen before."""
        for h in windows.windows(None):
            if h not in seen and windows.window_pid(h) != client:
                return h

    def screen(label, client, line, press=None):
        found = []
        need(run.until(lambda: found.append(other(client)) or found[-1], 240), 'no window for microG\'s ' + label)
        h = found[-1] if found else None
        if not h:
            return
        seen.add(h)
        shown = {'title': tests_title(h), 'pid': windows.window_pid(h), 'container': windows.container(windows.window_pid(h))}
        record['screens'][label] = shown
        time.sleep(15)  # its content comes after its window; the picture is looked at by people
        if windows.there(h):
            (out / ('%s-%s.bmp' % (name, label))).write_bytes(ui.capture(h))
            if press:
                press(h, shown)
            shown['memory'] = engine_memory()
            ui.close(h)
        else:
            need(False, 'microG\'s %s closed by itself' % label)
        need(shown['container'] == windows.profile_sid('AndroDos.System.com.google.android.gms'), '%s is not in microG\'s AppContainer: %r' % (label, shown))
        need(run.until(lambda: line in report(), 90), 'the app was not told that microG\'s %s closed' % label)

    def google(h, shown):
        """The sign-in button, at the right in every language; then Google's own page."""
        before, (width, height) = ui.capture(h), ui.size(h)
        ui.click(h, width - 70, height - 27)
        time.sleep(45)
        if not windows.there(h):
            need(False, 'the sign-in screen closed when its button was pressed')
            return
        # The page is WebView2's, which only the desktop's own picture shows; what is under it is microG's "just a moment".
        under, after = ui.capture(h), ui.capture(h, composed=True)
        (out / (name + '-google.bmp')).write_bytes(after)
        (out / (name + '-google-under.bmp')).write_bytes(under)
        shown['changed'] = under != before
        need(shown['changed'], 'nothing happened when the sign-in button was pressed')
        # Google's own blue, of the page's "Next" button: microG's screens have another one. (How much the page differs from what is
        # under it says nothing: both are white.)
        blue = lambda data: round(sum(all(abs(x - y) < 6 for x, y in zip(data[i:i + 3], (232, 115, 26))) for i in range(54, len(data) - 2, 3 * 7)) / (len(data) // 21), 4)
        shown['page_blue'], shown['under_blue'] = blue(after), blue(under)
        # A name is typed into the page and never sent: nobody signs in.
        ui.click(h, width // 2, 292)
        time.sleep(3)
        ui.type(h, 'androdos')
        time.sleep(4)
        typed = ui.capture(h, composed=True)
        (out / (name + '-google-typed.bmp')).write_bytes(typed)
        row = 4 * ((width * 3 + 3) // 4)
        # The text's near-black in the page's field; its hint, which the name replaces, is a lighter grey.
        ink = lambda data: sum(max(data[at:at + 3]) < 80 for y in range(280, 306) for at in range(54 + (height - 1 - y) * row + 40 * 3, 54 + (height - 1 - y) * row + (width - 40) * 3, 3))
        shown['ink_before'], shown['ink_typed'] = ink(after), ink(typed)
        titles = []

        def each(child, _):
            text = processes.ctypes.create_unicode_buffer(256)
            windows.user.GetWindowTextW(child, text, 256)
            kind = processes.ctypes.create_unicode_buffer(64)
            windows.user.GetClassNameW(child, kind, 64)
            titles.append([kind.value, text.value, bool(windows.user.IsWindowVisible(child))])
            return True
        windows.user.EnumChildWindows(h, processes.ctypes.WINFUNCTYPE(processes.ctypes.c_bool, processes.ctypes.c_void_p, processes.ctypes.c_void_p)(each), 0)
        shown['children'] = titles
        need(shown['page_blue'] > 0.004 and shown['under_blue'] < 0.001, "Google's own page is not to be seen: %r %r" % (shown['page_blue'], shown['under_blue']))
        need(shown['ink_before'] == 0 and shown['ink_typed'] > 30, "what was typed is not in Google's page: %r %r" % (shown['ink_before'], shown['ink_typed']))

    def tests_title(h):
        text = processes.ctypes.create_unicode_buffer(256)
        windows.user.GetWindowTextW(h, text, 256)
        return text.value
    try:
        need(run.until(lambda: windows.windows(None), 420), 'no app window')
        h = (windows.windows(None) or [None])[0]
        if h:
            record['window_seconds'] = round(time.time() - run.started, 1)
            seen.add(h)
            client = windows.window_pid(h)
            need(run.until(lambda: 'push' in report(), 240), 'no answer to the registration for push')
            record['pushed_seconds'] = round(time.time() - run.started, 1)
            screen('settings', client, 'settings')
            need(run.until(lambda: 'asked' in report(), 60), 'the app did not ask for an account')
            time.sleep(3)
            (out / (name + '-not-agreed.bmp')).write_bytes(ui.capture(h))
            need(run.until(lambda: 'add_account' in report(), 60), 'no answer to a new account')
            screen('sign-in', client, 'sign_in', google)
            need(run.until(lambda: report().get('end') == '1', 150), 'the app did not finish')
            (out / (name + '-window.bmp')).write_bytes(ui.capture(h))
            (out / (name + '-map.bmp')).write_bytes(ui.capture(h, composed=True))
            if run.proc.poll() is None:
                ui.close(h)
            run.proc.wait(timeout=180)
            need(wait(lambda: any(l.startswith('ANDRODOS_HUB ended') for l in processes.hub_log(root)), 90), 'the hub did not end after the app')
    except Exception as error:
        need(False, '%s: %s' % (type(error).__name__, error))
    finally:
        record['report'] = report()
        run.end(record)
        for profile in ('App.' + SHARED, 'System.com.google.android.gms', 'System.com.android.vending'):
            tests.delete_app_profile('AndroDos.' + profile)
        shutil.rmtree(root, ignore_errors=True)
    said, proof = record['report'], record.get('proof') or {}
    log = '\n'.join(p.read_text(encoding='utf-8', errors='replace') for p in out.glob(name + '.*') if 'google.android.gms' in p.name)
    need(record['exit'] == 0 and proof.get('passed') is True and proof.get('app_ran_and_closed') is True, 'run failed: exit %r proof %r' % (record['exit'], proof))
    need(not record['faults'], 'faults %r' % record['faults'])
    need(said.get('available') == '0', 'Google\'s client library does not accept microG: %r' % said)
    need(all(said.get(key) == STATED for key in ('gms_signature', 'gms_signing_info', 'vending_signature', 'vending_signing_info')), 'certificates %r' % said)
    need(said.get('ad_id_bound') == 'true' and re.fullmatch(r'[0-9a-f-]{36}', said.get('ad_id', '')), 'the microG service did not answer: %r' % said)
    need(all(said.get('attest.' + kind) == 'false' for kind in ATTESTATION), 'an attestation service answered: %r' % said)
    need('attestation service removed package=com.google.android.gms' in log, 'microG\'s own process kept its attestation services')
    need('ANDRODOS_WEBVIEW=available' in log, 'no WebView in microG\'s process')
    need(said.get('account_type') == 'com.google.android.gms', 'who signs in to Google accounts: %r' % said.get('account_type'))
    need(said.get('push') not in (None, 'no answer', 'registered'), 'the answer to a registration for push: %r' % said.get('push'))
    need(said.get('add_account') == 'android.accounts.OperationCanceledException' and 6000 < int(said.get('told_ms', '0')) < 60000, 'a new account before the user agreed: %r' % said)
    # microG's map in the app's own process: its code comes from microG's APK and its native library from /system.
    need(said.get('map_library') == '0' and said.get('map') == 'ready', 'the map: %r %r' % (said.get('map_library'), said.get('map')))
    need(re.search(r'BRIDGE page view=\d+ finished id=\d+ ok=1 error=0 http=200', log), "Google's page did not load to its end")
    need('ANDRODOS_MICROG account refused reason=not-agreed' in log, 'the refusal is not in microG\'s log')
    record['google_pages'] = sorted(set(re.findall(r'https://accounts\.google\.com/[\w/.-]*', log)))
    return record


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'webview-provider', 'webview-bridge', 'angle', 'output']:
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
        # As the product: OpenGL, which microG's map draws with, the WebView provider in /system, and a runtime a user's Windows has.
        result['angle'] = app_run.stage_angle(Path(a.angle).resolve(), native / 'runtime')
        result['webview_provider'] = tests.stage_webview_provider(system, Path(a.webview_provider).resolve(), Path(a.webview_bridge).resolve(), framework_dir)
        result['webview_runtime'] = webview.runtime_facts()
        if (webview.version_tuple(result['webview_runtime']['best'] or '') or (0,)) < webview.MINIMUM:
            result['webview_update'] = webview.update_runtime(out)
        shared, second = fixture / 'microg/shared', fixture / 'microg' / microg['apps']['shared']['file']
        require(sha(second) == microg['apps']['shared']['sha256'], 'Unverified second microG fixture')
        shutil.copytree(folder, shared)
        shutil.copyfile(fixture / 'microg/shared-system-apps.sha256', shared / 'system-apps.sha256')
        (shared / 'etc').mkdir()
        shutil.copyfile(fixture / 'microg/shared-microg.xml', shared / 'etc/microg.xml')
        result['runs'].append(shared_run(engine, native / 'runtime', second, framework, shared, microg['shared_manifest_sha256'], out, ui, result['failures']))
        print(json.dumps(result['runs'][-1], ensure_ascii=False), flush=True)
        result['passed'] = not result['failures']
    finally:
        for name in ['libEGL.dll', 'libGLESv2.dll']:  # the next gates run without them
            (native / 'runtime' / name).unlink(missing_ok=True)
        shutil.rmtree(system, ignore_errors=True)
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    require(result['passed'], 'microG gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
