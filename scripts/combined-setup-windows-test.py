"""The single AndroDos Setup (manager + engine) on a clean Windows runner.

1. Setup /VERYSILENT installs the manager per user and runs the bundled,
   pinned engine installer: both uninstall entries, the engine's files equal
   its install manifest.
   The product's identity (name, version, publisher, rights, icon) is the
   same in Setup's and the manager's Properties, the uninstall entries and
   the Start menu.
2. The installed manager, started with an empty profile, finds the installed
   engine by itself (settings.json EngineBundle is the engine folder).
3. The manager's own commands (AndroDos.Cli over the same profile) import the
   signed fixture APK and launch it: run-app through the installed engine,
   inside the app's AppContainer, with the host file refused and the network
   capability granted exactly when the manifest requests INTERNET. The test closes
   the app window; run-app's proof decides.
4. An app bundle: the gate's split fixture (base.apk, density, language, ABI
   and feature splits, docs/BUNDLES.md) zipped here into an .apks is imported
   with the manager's command (each split verified, stored by SHA-256) and
   launched: run-app gets --split for each, the engine installs the set as
   PackageManager does (ANDRODOS_PACKAGE_INSTALLED with the four splits) and
   the proof passes inside the app's AppContainer with the host file refused.
5. Uninstalling AndroDos removes the manager and the engine program files and
   keeps the app data.
Writes OUTPUT/combined-setup.json with passed.
"""
import argparse, ctypes, ctypes.wintypes as wt, hashlib, json, os, re, subprocess, sys, threading, time, winreg, zipfile
from pathlib import Path

NAME, PUBLISHER, RIGHTS = 'AndroDos', 'AndroDos', 'כל הזכויות שמורות'
# What Windows shows of the product (AGENTS.md, "זהות המוצר"): each file's
# Properties and 32 px icon, and the Start menu's shortcuts.
IDENTITY = r'''
param([string]$Files, [string]$Menu, [string]$Out)
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [Text.Encoding]::UTF8
Add-Type -AssemblyName System.Drawing
$rows = foreach ($f in $Files.Split('|')) {
  $v = (Get-Item -LiteralPath $f).VersionInfo
  $png = Join-Path $Out ('icon-' + [IO.Path]::GetFileName($f) + '.png')
  [Drawing.Icon]::ExtractAssociatedIcon($f).ToBitmap().Save($png)
  [ordered]@{ file = [IO.Path]::GetFileName($f); name = "$($v.ProductName)".Trim(); version = "$($v.ProductVersion)".Trim(); file_version = "$($v.FileVersion)".Trim()
     company = "$($v.CompanyName)".Trim(); copyright = "$($v.LegalCopyright)".Trim(); icon = $png }
}
$shell = New-Object -ComObject WScript.Shell
$links = foreach ($l in Get-ChildItem -LiteralPath $Menu -Filter *.lnk -Recurse) { $s = $shell.CreateShortcut($l.FullName); [ordered]@{ name = $l.BaseName; target = $s.TargetPath; icon = $s.IconLocation } }
ConvertTo-Json -Depth 4 -Compress @{ files = @($rows); links = @($links) }
'''
UNINSTALL = r'Software\Microsoft\Windows\CurrentVersion\Uninstall'
MANAGER_ID = '{9C916701-CC7B-42B4-A0DD-045035A52153}_is1'
ENGINE_ID = '{6153C2DA-76DB-4B7D-B624-629A6AA2D247}_is1'


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def sha(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def entry(app_id, name):
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, UNINSTALL + '\\' + app_id) as key:
            return winreg.QueryValueEx(key, name)[0]
    except OSError:
        return None


user32 = ctypes.WinDLL('user32', use_last_error=True)
ENUM = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)


def app_windows():
    found = []

    def callback(hwnd, _):
        name = ctypes.create_unicode_buffer(256)
        if user32.GetClassNameW(hwnd, name, 256) and name.value == 'AndroDosWindow' and user32.IsWindowVisible(hwnd):
            found.append(hwnd)
        return True

    user32.EnumWindows(ENUM(callback), 0)
    return found


def close_after_shown(state, settle=15, limit=300):
    started = time.time()
    while time.time() - started < limit and not state.get('done'):
        windows = app_windows()
        if windows:
            state.setdefault('window_seconds', round(time.time() - started, 1))
            if time.time() - started - state['window_seconds'] >= settle:
                for hwnd in windows:
                    user32.PostMessageW(hwnd, 0x0010, 0, 0)  # WM_CLOSE
                state['close_sent'] = True
                return
        time.sleep(0.5)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--setup', required=True, type=lambda x: str(Path(x).resolve()))
    p.add_argument('--cli', required=True, type=lambda x: str(Path(x).resolve()), help='AndroDos.Cli.exe from the same build')
    p.add_argument('--fixture', required=True, type=lambda x: str(Path(x).resolve()))
    p.add_argument('--split-fixture', required=True, type=lambda x: str(Path(x).resolve()),
                   help='folder with the split fixture APKs (hashes pinned by the workflow)')
    p.add_argument('--engine-version', required=True)
    p.add_argument('--output', required=True)
    a = p.parse_args()
    out = Path(a.output).resolve(); out.mkdir(parents=True, exist_ok=True)
    report = {'passed': False, 'steps': []}
    local = Path(os.environ['LOCALAPPDATA'])
    manager_dir = local / 'Programs' / 'AndroDos'
    engine_dir = local / 'Programs' / 'AndroDos Engine'
    profile = Path(os.environ.get('RUNNER_TEMP', str(local))) / 'androdos-combined-profile'
    try:
        require(not manager_dir.exists() and not engine_dir.exists() and entry(ENGINE_ID, 'DisplayVersion') is None,
                'The runner is not clean: AndroDos is already installed')
        started = time.time()
        proc = subprocess.run([a.setup, '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/LOG=' + str(out / 'setup.log')], timeout=900)
        require(proc.returncode == 0, 'Setup exit %d' % proc.returncode)
        manager_exe = manager_dir / 'AndroDos.exe'
        require(manager_exe.is_file(), 'The manager is not installed')
        notices = 'THIRD-PARTY-NOTICES.txt'
        require((manager_dir / notices).is_file() and (manager_dir / notices).read_bytes() == (Path(__file__).resolve().parents[1] / 'packaging' / notices).read_bytes(), 'The open source licences are not beside the manager')
        require(entry(MANAGER_ID, 'InstallLocation') and Path(entry(MANAGER_ID, 'InstallLocation')).resolve() == manager_dir.resolve(), 'Manager uninstall entry')
        require(entry(ENGINE_ID, 'DisplayVersion') == a.engine_version, 'Engine uninstall entry: %r' % entry(ENGINE_ID, 'DisplayVersion'))
        manifest = json.loads((engine_dir / 'install-manifest.json').read_text(encoding='utf-8-sig'))
        changed = [f['file'] for f in manifest['files'] if not (engine_dir / f['file']).is_file() or sha(engine_dir / f['file']) != f['sha256']]
        require(not changed, 'Engine files differ from its install manifest: %r' % changed[:10])
        require(not [f for f in list(manager_dir.rglob('*')) + list(engine_dir.rglob('*')) if f.suffix.lower() in ('.apk', '.apks', '.xapk')], 'An Android package was installed')
        shell32 = ctypes.WinDLL('shell32')
        icons = {p.name: shell32.ExtractIconExW(str(p), -1, None, None, 0) for p in (manager_exe, Path(a.setup))}
        require(icons[manager_exe.name] >= 1 and icons[Path(a.setup).name] >= 1, 'Missing icon resources: %r' % icons)
        report['steps'].append({'step': 'install', 'seconds': round(time.time() - started, 1), 'engine_files': len(manifest['files']), 'icons': icons})

        # The product's identity: name, version, publisher, rights and icon, one and the same everywhere Windows shows them.
        version = re.search(r'AndroDos-Setup-(.+)-x64\.exe$', Path(a.setup).name).group(1)
        script = out / 'identity.ps1'
        script.write_text(IDENTITY, encoding='utf-8-sig')
        menu = Path(os.environ['APPDATA']) / 'Microsoft/Windows/Start Menu/Programs'
        asked = subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(script), '-Files', a.setup + '|' + str(manager_exe),
                                '-Menu', str(menu), '-Out', str(out)], capture_output=True, text=True, encoding='utf-8')
        require(asked.returncode == 0, 'identity: ' + asked.stderr[-1500:])
        identity = json.loads(asked.stdout)
        for row in identity['files']:
            row['icon'] = sha(row['icon'])
        entries = {name: {k: entry(app, k) for k in ('DisplayName', 'DisplayVersion', 'Publisher', 'DisplayIcon')} for name, app in (('manager', MANAGER_ID), ('engine', ENGINE_ID))}
        report['steps'].append({'step': 'identity', **identity, 'uninstall_entries': entries})
        for row in identity['files']:
            require(row['name'] == NAME and row['version'] == version and row['company'] == PUBLISHER and RIGHTS in row['copyright'], 'File properties: %r' % row)
        require(len({row['file_version'] for row in identity['files']}) == 1 and len({row['icon'] for row in identity['files']}) == 1, 'Setup and the manager differ: %r' % identity['files'])
        require(entries['manager']['DisplayVersion'] == version and entries['manager']['DisplayName'].startswith(NAME) and entries['engine']['DisplayName'].startswith('AndroDos Engine')
                and all(e['Publisher'] == PUBLISHER for e in entries.values()), 'Uninstall entries: %r' % entries)
        for e in entries.values():
            shown = e['DisplayIcon'].split(',')[0].strip('"')
            require(Path(shown).is_file() and shell32.ExtractIconExW(shown, -1, None, None, 0) >= 1, 'No icon in the uninstall entry: %r' % e)
        require(any(link['name'] == NAME and Path(link['target']).resolve() == manager_exe.resolve() for link in identity['links']), 'Start menu: %r' % identity['links'])

        shot = out / 'installed-manager.png'
        proc = subprocess.run([str(manager_exe), '--root', str(profile), '--smoke-output', str(shot)], timeout=300)
        require(proc.returncode == 0 and shot.is_file(), 'Installed manager smoke run failed (%d)' % proc.returncode)
        settings = json.loads((profile / 'settings.json').read_text(encoding='utf-8-sig'))
        found = settings.get('EngineBundle') or settings.get('engineBundle') or ''
        require(found and Path(found).resolve() == engine_dir.resolve(), 'The manager did not find the installed engine: %r' % found)
        report['steps'].append({'step': 'manager found the installed engine', 'engine_bundle': found})

        def cli(*args, timeout=600):
            return subprocess.run([a.cli, '--root', str(profile), *args], capture_output=True, text=True, encoding='utf-8', timeout=timeout)

        imported = cli('import', a.fixture)
        require(imported.returncode == 0, 'import failed: %s' % imported.stderr[-2000:])
        app = json.loads(imported.stdout); app_id = app['Id']
        wants_internet = bool(app['Identity']['Internet'])
        state = {}
        closer = threading.Thread(target=close_after_shown, args=(state,), daemon=True); closer.start()
        launched = cli('launch', app_id, timeout=900)
        state['done'] = True
        (out / 'launch.stdout.txt').write_text(launched.stdout, encoding='utf-8')
        (out / 'launch.stderr.txt').write_text(launched.stderr, encoding='utf-8')
        logs = sorted((profile / 'logs').glob('*-launch-%s.stdout.txt' % app_id))
        require(logs, 'No engine log for the launch')
        proof = json.loads(logs[-1].read_text(encoding='utf-8-sig'))
        summary = {k: proof.get(k) for k in ('passed', 'product_run', 'app_ran_and_closed', 'appcontainer', 'host_read', 'internet_capability', 'profile_created')}
        summary.update(manifest_requests_internet=wants_internet, exit=launched.returncode, window_seconds=state.get('window_seconds'), close_sent=state.get('close_sent', False))
        require(launched.returncode == 0 and state.get('close_sent') and proof.get('passed') is True and proof.get('product_run') is True
                and proof.get('appcontainer') == 1 and proof.get('host_read') == -5 and proof.get('internet_capability') is wants_internet,
                'The fixture did not run through the installed engine: %r' % summary)
        report['steps'].append({'step': 'fixture launched by the manager through the installed engine', **summary})

        # The app bundle: zipped here (no APK or bundle is committed), as SAI and APKMirror lay one out.
        split_dir = Path(a.split_fixture)
        parts = ['base.apk', 'split_config.iw.apk', 'split_config.mdpi.apk', 'split_config.x86_64.apk', 'split_feature.apk']
        require(sorted(x.name for x in split_dir.glob('*.apk')) == sorted(parts), 'Unexpected split fixture files')
        bundle_dir = profile.parent / 'androdos-bundle-input'
        bundle_dir.mkdir(parents=True, exist_ok=True)
        bundle = bundle_dir / 'split fixture שלום.apks'
        with zipfile.ZipFile(bundle, 'w', zipfile.ZIP_STORED) as z:
            for name in parts:
                z.write(split_dir / name, name)
            z.writestr('meta.sai_v2.json', json.dumps({'label': 'Split fixture', 'package': 'com.androdos.splitfixture'}))
        inspected = cli('bundle', str(bundle))
        require(inspected.returncode == 0, 'bundle inspection failed: %s' % inspected.stderr[-2000:])
        intake = json.loads(inspected.stdout)
        require(intake['TotalApks'] == 5 and intake['ChosenApks'] == 5 and intake['Skipped'] == [], 'Bundle choice: %r' % intake)
        imported = cli('import', str(bundle))
        require(imported.returncode == 0, 'bundle import failed: %s' % imported.stderr[-2000:])
        bundled = json.loads(imported.stdout); bundled_id = bundled['Id']
        expected_splits = ['config.iw', 'config.mdpi', 'config.x86_64', 'feature']
        require(sorted(bundled['SplitNames'] or []) == expected_splits and len(bundled['Splits']) == 4
                and bundled['Identity']['Package'] == 'com.androdos.splitfixture' and bundled['DisplayName'] == 'AndroDos split fixture',
                'Bundle import record: %r' % bundled)
        stored = {sha(split_dir / name) for name in parts}
        require({bundled['Sha256'], *bundled['Splits']} == stored, 'The stored parts are not the fixture APKs')
        require(all((profile / 'apks' / (d + '.apk')).is_file() for d in stored), 'A stored part is missing')
        state = {}
        closer = threading.Thread(target=close_after_shown, args=(state,), daemon=True); closer.start()
        launched = cli('launch', bundled_id, timeout=900)
        state['done'] = True
        (out / 'bundle-launch.stdout.txt').write_text(launched.stdout, encoding='utf-8')
        (out / 'bundle-launch.stderr.txt').write_text(launched.stderr, encoding='utf-8')
        logs = sorted((profile / 'logs').glob('*-launch-%s.stdout.txt' % bundled_id))
        require(logs, 'No engine log for the bundle launch')
        proof = json.loads(logs[-1].read_text(encoding='utf-8-sig'))
        engine_log = Path(str(logs[-1])[:-len('.stdout.txt')] + '.stderr.txt').read_text(encoding='utf-8-sig', errors='replace')
        installed = re.search(r'ANDRODOS_PACKAGE_INSTALLED package=(\S+) .*?splits=(\S+) certificates=(\d+)', engine_log)
        summary = {k: proof.get(k) for k in ('passed', 'product_run', 'app_ran_and_closed', 'appcontainer', 'host_read', 'internet_capability', 'apks')}
        summary.update(exit=launched.returncode, window_seconds=state.get('window_seconds'), close_sent=state.get('close_sent', False),
                       installed=installed.group(0) if installed else None,
                       refused=next((l for l in engine_log.splitlines() if 'ANDRODOS_PACKAGE_INSTALL_REFUSED' in l), None))
        require(launched.returncode == 0 and state.get('close_sent') and proof.get('passed') is True and proof.get('product_run') is True
                and proof.get('appcontainer') == 1 and proof.get('host_read') == -5 and proof.get('internet_capability') is False
                and proof.get('apks') == 5 and installed and installed.group(1) == 'com.androdos.splitfixture'
                and installed.group(2).split(',') == expected_splits and installed.group(3) == '1',
                'The bundle did not run through the installed engine: %r' % summary)
        report['steps'].append({'step': 'apks bundle imported by the manager and run with its splits through the installed engine', **summary})

        uninstaller = manager_dir / 'unins000.exe'
        proc = subprocess.run([str(uninstaller), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/LOG=' + str(out / 'uninstall.log')], timeout=600)
        require(proc.returncode == 0, 'Uninstall exit %d' % proc.returncode)
        for _ in range(60):  # Inno's uninstaller finishes from a temporary copy.
            if not manager_exe.exists() and entry(ENGINE_ID, 'DisplayVersion') is None:
                break
            time.sleep(2)
        require(not manager_exe.exists() and entry(MANAGER_ID, 'DisplayVersion') is None, 'The manager was not removed')
        require(entry(ENGINE_ID, 'DisplayVersion') is None and not (engine_dir / 'AndroDos.Engine.exe').exists(), 'The engine was not removed')
        require((profile / 'settings.json').is_file(), 'Uninstall removed the user profile')
        report['steps'].append({'step': 'uninstall removed manager and engine, kept the data'})
        report['passed'] = True
    except Exception as error:  # recorded, then fails the step
        report['error'] = '%s: %s' % (type(error).__name__, error)
    (out / 'combined-setup.json').write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding='utf-8')
    print(json.dumps(report, indent=2, ensure_ascii=False))
    return 0 if report['passed'] else 1


if __name__ == '__main__':
    sys.exit(main())
