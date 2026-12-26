"""In-app updates on Windows as a user meets them (AndroDos.Core Updates.cs,
services/report-relay "Updates"): the built Setup is installed, the installed
manager is opened, and its real buttons are pressed (UI Automation).

The manager is pointed at a server on this computer (ANDRODOS_UPDATE_TEST,
which accepts only http://127.0.0.1 and the test's own key). The manifest is
built and signed by the owner's tool (scripts/owner/publish-update.py), with a
key made here; it offers a newer version (0.2.0-beta.999 to a beta of 0.2.0), whose file is the same Setup.

1. forged: the manifest is signed with another key. Nothing may be offered.
2. changed: the manifest is sound, the served file has one changed byte. The
   manager must say that the update was not installed and keep running, and
   Setup must not run.
3. update: found by the check at start: a window tells of it by itself, "not
   now" closes it and the sidebar's button stays. Opened again, the button is
   there without another request and the window does not come; with the time of
   the last window moved back it comes, and its button is the one click that
   installs: the manager closes, Setup
   replaces the installed files (one was removed before, and must be back
   with the same content) and AndroDos opens again by itself. All the while
   Setup's window has AndroDos's icon, also for when it does not answer.
The list of changes opens by itself after an update (the first start, whose
profile knows no version, and the third, whose profile saw beta 5), names what
it should, and does not open again (the second start).
Every request may carry only the manager's version, and no request may be
made while the automatic check is off.
"""
import argparse, hashlib, http.server, importlib.util, json, os, platform, re, shutil, subprocess, sys, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('publish_update', ROOT / 'scripts/owner/publish-update.py')
owner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(owner)
sys.path.insert(0, str(ROOT / 'scripts'))
import setup_windows  # noqa: E402
# Newer than the version under test, whether that is a beta or a final one.
VERSION = re.search(r'<AndroDosVersionName>(\d+)\.(\d+)\.(\d+)(-beta)?', (ROOT / 'Directory.Build.props').read_text(encoding='utf-8'))
OFFERED = '%s.%s.%d-beta.999' % (VERSION[1], VERSION[2], int(VERSION[3]) + (0 if VERSION[4] else 1))
SETUP = 'AndroDos-Setup-%s-x64.exe' % OFFERED
UIA = r'''
param([int]$Process, [string]$Action, [string]$Id, [int]$Seconds)
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [Text.Encoding]::UTF8
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$A = [System.Windows.Automation.AutomationElement]
$owned = New-Object System.Windows.Automation.PropertyCondition($A::ProcessIdProperty, $Process)
$named = New-Object System.Windows.Automation.PropertyCondition($A::AutomationIdProperty, $Id)
$end = (Get-Date).AddSeconds($Seconds)
do {
  foreach ($window in $A::RootElement.FindAll([System.Windows.Automation.TreeScope]::Children, $owned)) {
    $found = $window.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $named)
    if ($found) {
      if ($Action -eq 'text') { $found.Current.Name; exit 0 }
      if ($found.Current.IsEnabled) {
        $pattern = $null
        if ($found.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$pattern)) { $pattern.Invoke() }
        else { $found.GetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern).Select() }
        'pressed'; exit 0
      }
    }
  }
  Start-Sleep -Milliseconds 300
} while ((Get-Date) -lt $end)
exit 3
'''


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def wait(condition, timeout, step=0.5):
    end = time.time() + timeout
    while time.time() < end:
        if condition():
            return True
        time.sleep(step)
    return bool(condition())


def processes(image):
    """The process IDs running exactly this file."""
    text = subprocess.run(['powershell', '-NoProfile', '-Command',
                           "Get-CimInstance Win32_Process -Filter \"Name='%s'\" | ForEach-Object { \"$($_.ProcessId)|$($_.ExecutablePath)\" }" % image.name],
                          capture_output=True, text=True).stdout
    return {int(p) for p, path in (l.split('|', 1) for l in text.splitlines() if '|' in l) if path.strip().lower() == str(image).lower()}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--setup', required=True)
    p.add_argument('--output', required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows', 'Windows required')
    setup, out = Path(a.setup).resolve(), Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='AndroDos updates '))
    ui = work / 'ui.ps1'
    ui.write_text(UIA, encoding='utf-8-sig')
    app = Path(os.environ['LOCALAPPDATA']) / 'Programs/AndroDos'
    exe, probe = app / 'AndroDos.exe', app / 'AndroDos.pdb'
    root = work / 'library שלום'
    result = {'passed': False, 'windows': platform.platform(), 'setup': {'file': setup.name, 'bytes': setup.stat().st_size}, 'steps': []}
    keys = {}
    for name in ('good', 'other'):
        keys[name] = work / (name + '.pem')
        subprocess.run([owner.openssl(), 'genpkey', '-algorithm', 'ED25519', '-out', str(keys[name])], check=True, capture_output=True)
    payload = owner.build(OFFERED, '2026-12-22', 'בדיקת עדכון', setup, 'Update test', 'Essai de mise à jour')
    sound = setup.read_bytes()
    changed = bytearray(sound)
    changed[len(changed) // 2] ^= 1
    served = {'manifest': '', 'file': sound}
    requests = []

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            requests.append({'path': self.path, 'headers': {k: v for k, v in self.headers.items() if k.lower() != 'host'}})
            body = {'/v1/update': served['manifest'].encode(), '/v1/update/file/' + SETUP: served['file']}.get(self.path)
            self.send_response(200 if body else 404)
            self.send_header('Content-Length', str(len(body or b'')))
            self.end_headers()
            if body:
                try:
                    self.wfile.write(body)
                except ConnectionError:
                    pass

        def log_message(self, *_):
            pass

    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    env = {**os.environ, 'ANDRODOS_UPDATE_TEST': 'http://127.0.0.1:%d|%s' % (server.server_port, owner.public_key(keys['good']))}

    def press(process, control, seconds=60):
        r = subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(ui), '-Process', str(process.pid),
                            '-Action', 'press', '-Id', control, '-Seconds', str(seconds)], capture_output=True, text=True, encoding='utf-8')
        require(r.returncode == 0, 'could not press %s: %s' % (control, r.stderr[-500:]))

    def text(process, control, seconds=5):
        r = subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(ui), '-Process', str(process.pid),
                            '-Action', 'text', '-Id', control, '-Seconds', str(seconds)], capture_output=True, text=True, encoding='utf-8')
        return r.stdout.strip() if r.returncode == 0 else None

    def open_manager(automatic, seen=None, settings=None):
        shutil.rmtree(root, ignore_errors=True)
        root.mkdir()
        # In Hebrew, as the settings of everyone from before the other languages say, on a Windows in English.
        (root / 'desktop-ui.json').write_text(json.dumps({'Language': 'he', 'FirstRunCompleted': True, 'AutoUpdatesEnabled': automatic, 'CompatibilityListEnabled': False, 'LastSeenVersion': seen}), encoding='utf-8')
        if settings:
            (root / 'settings.json').write_bytes(settings)  # the answer about ads stands
        requests.clear()
        return subprocess.Popen([str(exe), '--root', str(root)], env=env)

    manager = None
    try:
        code = subprocess.run([str(setup), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'], timeout=900).returncode
        require(code == 0 and exe.is_file() and probe.is_file(), 'Setup failed: %r' % code)
        require(not processes(exe), 'a silent Setup without /RELAUNCH=1 must not open AndroDos')
        expected = hashlib.sha256(probe.read_bytes()).hexdigest()
        probe.unlink()  # not needed to run; only a Setup that ran brings it back

        served['manifest'] = owner.sign(payload, keys['other'])
        manager = open_manager(automatic=False)
        require(text(manager, 'VersionText', 60), 'the manager did not open')
        changes = {'first': text(manager, 'ReleaseNotesTitle', 30)}
        require(changes['first'] and 'עודכן לגרסה' in changes['first'], 'the list of changes did not open: %r' % changes)
        require(text(manager, 'AllVersionsButton', 5), 'the other versions are not offered')
        press(manager, 'ReleaseNotesCloseButton')
        # A user from before is asked once about ads, after the list of changes (docs/ADS.md).
        asked = text(manager, 'TitleText', 90)
        require(asked and 'פרסומות' in asked, 'the question about ads did not come: %r' % asked)
        press(manager, 'SecondaryActionButton')
        require(wait(lambda: text(manager, 'TitleText', 0) is None, 20) and json.loads((root / 'settings.json').read_text(encoding='utf-8-sig')).get('BlockAds') is False, 'the answer about ads was not kept')
        result['steps'].append({'ads': asked, 'answer': 'show'})
        seen = json.loads((root / 'desktop-ui.json').read_text(encoding='utf-8'))['LastSeenVersion']
        manager.terminate()
        manager.wait(30)
        manager = subprocess.Popen([str(exe), '--root', str(root)], env=env)
        require(text(manager, 'VersionText', 60), 'the manager did not open again')
        require(text(manager, 'ReleaseNotesTitle', 8) is None, 'the list of changes opened twice')
        result['steps'].append({'changes': changes['first'], 'seen': seen, 'again': False})
        time.sleep(8)
        require(not requests, 'a request was made while the automatic check is off: %r' % requests)
        press(manager, 'SettingsNav')
        press(manager, 'ReleaseNotesButton')
        require('רשימת השינויים' in (text(manager, 'ReleaseNotesTitle', 20) or ''), 'the list of changes did not open from the settings')
        press(manager, 'ReleaseNotesCloseButton')
        press(manager, 'CheckUpdatesButton')
        require(wait(lambda: 'לא תקינה' in (text(manager, 'UpdateStatusText') or ''), 60), 'forged: %r' % text(manager, 'UpdateStatusText'))
        require(text(manager, 'InstallUpdateButton', 2) is None and text(manager, 'SidebarUpdateButton', 2) is None, 'a forged manifest was offered')
        result['steps'].append({'forged': 'refused', 'requests': list(requests)})

        served.update(manifest=owner.sign(payload, keys['good']), file=bytes(changed))
        press(manager, 'CheckUpdatesButton')
        press(manager, 'InstallUpdateButton')
        press(manager, 'PrimaryActionButton')
        require(wait(lambda: 'לא הותקן' in (text(manager, 'TitleText') or ''), 300, 2), 'changed: no error message')
        require(manager.poll() is None and not probe.exists() and not processes(root / 'updates' / SETUP), 'changed: Setup ran')
        require({x.name for x in (root / 'updates').iterdir()} <= {'offer.json'}, 'changed: the file was kept')
        press(manager, 'PrimaryActionButton')
        result['steps'].append({'changed': 'refused', 'message': text(manager, 'UpdateStatusText')})
        manager.terminate()
        manager.wait(30)

        served['file'] = sound
        answered = (root / 'settings.json').read_bytes()
        manager = open_manager(automatic=True, seen='0.2.0-beta.5', settings=answered)
        first = manager.pid
        require(text(manager, 'ReleaseNotesTitle', 60), 'the list of changes did not open after beta 5')
        press(manager, 'ReleaseNotesCloseButton')
        told = text(manager, 'TitleText', 90)
        require(told and 'זמינה' in told and 'בדיקת עדכון' in (text(manager, 'MessageText') or ''), 'no window told of the update: %r' % told)
        press(manager, 'SecondaryActionButton')
        require(text(manager, 'SidebarUpdateButton', 20), 'the side bar does not offer the update')
        manager.terminate()
        manager.wait(30)
        checks = [r['path'] for r in requests]
        require(checks == ['/v1/update'], 'requests before the update: %r' % checks)
        manager = subprocess.Popen([str(exe), '--root', str(root)], env=env)
        require(text(manager, 'SidebarUpdateButton', 60), 'the offer is gone after another start')
        require(text(manager, 'TitleText', 8) is None and len(requests) == 1, 'the window came again at once, or another request: %r' % requests)
        manager.terminate()
        manager.wait(30)
        kept = json.loads((root / 'desktop-ui.json').read_text(encoding='utf-8'))
        require(kept['UpdateShownVersion'] == OFFERED, 'the window\'s version was not kept: %r' % kept)
        (root / 'desktop-ui.json').write_text(json.dumps({**kept, 'UpdateShownUtc': '2026-12-01T00:00:00+00:00'}, ensure_ascii=False), encoding='utf-8')
        manager = subprocess.Popen([str(exe), '--root', str(root)], env=env)
        first = manager.pid
        label = text(manager, 'TitleText', 60)
        require(label == told, 'the window did not come again: %r' % label)
        watch = setup_windows.Watch(out)
        watch.start()
        press(manager, 'PrimaryActionButton')
        require(wait(lambda: manager.poll() is not None, 300), 'the manager did not close for the update')
        require(wait(probe.is_file, 600, 2), 'Setup did not replace the installed files')
        require(wait(lambda: processes(exe) - {first}, 600, 2), 'AndroDos did not open again')
        require(hashlib.sha256(probe.read_bytes()).hexdigest() == expected, 'Setup installed other files')
        wrong = watch.check()
        result['setup_windows'] = watch.seen
        require(not wrong, wrong)
        agents = {r['headers'].get('User-Agent') for r in requests}
        names = {k for r in requests for k in r['headers']}
        require(len(agents) == 1 and names <= {'User-Agent', 'Connection', 'Accept-Encoding'}, 'unexpected request headers: %r %r' % (agents, names))
        result['steps'].append({'update': 'installed', 'offer': label, 'reopened': True, 'user_agent': agents.pop(), 'requests': [r['path'] for r in requests]})
        result['passed'] = True
    except Exception as error:
        result['error'] = '%s: %s' % (type(error).__name__, error)
        raise
    finally:
        if manager and manager.poll() is None:
            manager.kill()
        for left in processes(exe):
            subprocess.run(['taskkill', '/PID', str(left), '/F'], capture_output=True)
        server.shutdown()
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
        uninstall = app / 'unins000.exe'
        if uninstall.is_file():
            subprocess.run([str(uninstall), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'], timeout=600)
        shutil.rmtree(work, ignore_errors=True)
    print(json.dumps(result['steps'], ensure_ascii=False))


if __name__ == '__main__':
    main()
