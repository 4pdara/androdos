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
5. App files open from Windows, in the user's own profile, by what a double
   click does (ShellExecute): Windows gives .apk, .apks, .apkm and .xapk to the
   installed manager. The first click starts AndroDos; past its first-run
   screen the file is shown, nothing is installed or run before the user
   presses the button, and the button installs and opens the app. A second
   click on the same file, with AndroDos open, opens the app at once in the
   same AndroDos. The same for the bundle, whose file is not kept. With
   AndroDos closed, the click on an installed app's file shows only the app.
6. Setup's language is that of Windows, and what it writes into Windows follows
   the language of AndroDos: the file menus are in the language of Windows after
   the first Setup, in French and in Hebrew after a Setup in those languages, in
   the language AndroDos itself is in after it was open, and stay in Hebrew when
   Setup runs again, in English, for a user whose settings say Hebrew.
7. Notifications of closed apps (AndroDos.Core PushBackground). Setup over an
   AndroDos whose microG runs without an app asks it to end first (a stand-in
   holds the event the engine would) and keeps the start with Windows, for the
   data folder it is about. Started so by Windows after the user turned it off,
   AndroDos removes it. With an engine that can, a message's start of a closed
   app runs it through the installed AndroDos without a window, until it is
   closed; when the user does not want that, nothing starts.
8. Uninstalling AndroDos removes the manager, the engine program files and what
   Setup told Windows about app files and about starting with it, and the
   addresses that apps took from a browser, and keeps the app data.
Writes OUTPUT/combined-setup.json with passed.
"""
import argparse, ctypes, ctypes.wintypes as wt, hashlib, importlib.util, json, os, re, subprocess, sys, threading, time, winreg, zipfile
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


def windows_of(process):
    """The titles of the process's windows that are on the screen, not minimized."""
    found = []

    def callback(hwnd, _):
        owner = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        title = ctypes.create_unicode_buffer(256)
        if owner.value == process and user32.IsWindowVisible(hwnd) and not user32.IsIconic(hwnd) and user32.GetWindowTextW(hwnd, title, 256):
            found.append(title.value)
        return True

    user32.EnumWindows(ENUM(callback), 0)
    return found


APP_FILES = ('.apk', '.apks', '.apkm', '.xapk')


def opens_with(extension):
    """The program Windows starts for a double click on such a file."""
    size = wt.DWORD(1024)
    name = ctypes.create_unicode_buffer(size.value)
    failed = ctypes.WinDLL('shlwapi').AssocQueryStringW(0, 2, extension, 'open', name, ctypes.byref(size))  # ASSOCSTR_EXECUTABLE
    return None if failed else name.value


def app_menu(extension):
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r'Software\Classes\SystemFileAssociations\%s\shell\AndroDos' % extension) as key:
            return winreg.QueryValueEx(key, 'MUIVerb')[0], winreg.QueryValue(key, 'command')
    except OSError:
        return None


# What Setup and AndroDos call things: the file menu, the kind of file, and the start of the button that installs and opens.
WORDS = {
    'he': ('פתח ב-AndroDos', 'אפליקציית Android', 'ופתח'),
    'en': ('Open in AndroDos', 'Android app', 'and open'),
    'fr': ('Ouvrir dans AndroDos', 'Application Android', 'et ouvrir'),
}


def windows_language():
    """The language of Windows as Setup and AndroDos take it: Hebrew, French, and English for any other."""
    return {0x0d: 'he', 0x0c: 'fr'}.get(ctypes.WinDLL('kernel32').GetUserDefaultUILanguage() & 0x3ff, 'en')


def file_words():
    """(the menu of each kind of app file, what Windows calls such a file)"""
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r'Software\Classes\AndroDos.App') as key:
        return [(app_menu(e) or (None,))[0] for e in APP_FILES], winreg.QueryValue(key, None)


def require_words(language, when):
    menus, kind = file_words()
    require(menus == [WORDS[language][0]] * len(APP_FILES) and kind == WORDS[language][1], '%s: the file menus are not in %s: %r %r' % (when, language, menus, kind))


RUN = r'Software\Microsoft\Windows\CurrentVersion\Run'


def starts_with_windows(value=None):
    """What Windows starts AndroDos with when the user signs in; with a value, sets it."""
    with winreg.CreateKeyEx(winreg.HKEY_CURRENT_USER, RUN, 0, winreg.KEY_ALL_ACCESS) as key:
        if value is not None:
            winreg.SetValueEx(key, 'AndroDos', 0, winreg.REG_SZ, value)
        try:
            return winreg.QueryValueEx(key, 'AndroDos')[0]
        except OSError:
            return None


kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
kernel32.CreateEventW.restype = kernel32.OpenEventW.restype = wt.HANDLE
kernel32.CreateEventW.argtypes = [ctypes.c_void_p, wt.BOOL, wt.BOOL, wt.LPCWSTR]
kernel32.OpenEventW.argtypes = [wt.DWORD, wt.BOOL, wt.LPCWSTR]
for f in (kernel32.WaitForSingleObject, kernel32.SetEvent, kernel32.CloseHandle):
    f.argtypes = [wt.HANDLE] if f is not kernel32.WaitForSingleObject else [wt.HANDLE, wt.DWORD]


def event_name(folder, what):
    """AppBackground.EventName: FNV-1a over the UTF-16 units of the folder's path, A-Z made small."""
    value = 14695981039346656037
    data = str(folder).encode('utf-16-le')
    for i in range(0, len(data), 2):
        unit = data[i] | data[i + 1] << 8
        value = (value ^ (unit + 32 if 65 <= unit <= 90 else unit)) * 1099511628211 & (1 << 64) - 1
    return 'Local\\AndroDos.App.%d.%s' % (value, what)


def app_event(folder, what, act=None):
    """Whether the app holds this event (act None), is it set ('is set'), or sets it ('set')."""
    handle = kernel32.OpenEventW(0x100002, False, event_name(folder, what))  # SYNCHRONIZE | EVENT_MODIFY_STATE
    if not handle:
        return False
    try:
        return True if act is None else bool(kernel32.SetEvent(handle)) if act == 'set' else kernel32.WaitForSingleObject(handle, 0) == 0
    finally:
        kernel32.CloseHandle(handle)


class StandIn:
    """The event of a system apps' process that stays; it ends when it is asked to, as the engine does."""

    def __init__(self, data):
        self.handle, self.asked = kernel32.CreateEventW(None, True, False, event_name(data / '.system', 'close')), False
        self.thread = threading.Thread(target=self.wait, daemon=True)
        self.thread.start()

    def wait(self):
        self.asked = kernel32.WaitForSingleObject(self.handle, 900000) == 0
        kernel32.CloseHandle(self.handle)


def script_of(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), Path(__file__).resolve().parent / (name + '.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def open_from_windows(files, manager_exe, library, out, language):
    """The step of app files opened from Windows. files: (file, the app's package); language: the one AndroDos is in. Returns the report."""
    store = script_of('store-windows-tests')
    base = store.base
    require(not base.processes(manager_exe), 'AndroDos is open before the first double click')
    require(not library.exists(), 'The user profile already has a library')
    (out / 'ui.ps1').write_text(store.SET, encoding='utf-8-sig')
    (out / 'picture.ps1').write_text(store.PICTURE, encoding='utf-8-sig')

    def ps(script, *arguments):
        return subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(out / script), *map(str, arguments)],
                              capture_output=True, text=True, encoding='utf-8')

    def ui(action, control, seconds=60):
        r = ps('ui.ps1', '-Process', manager, '-Action', action, '-Id', control, '-Seconds', seconds)
        return r.stdout.strip() if r.returncode == 0 else None

    def launches():
        return {p.name for p in (library / 'logs').glob('*-launch-*.exit.json')} if (library / 'logs').is_dir() else set()

    def run_and_close(what):
        """The app's window opens; it is closed, and the engine's proof of the run is returned."""
        before = launches()
        state = {}
        close_after_shown(state, settle=8, limit=240)
        if not state.get('close_sent'):
            ps('picture.ps1', '-Process', manager, '-Path', out / 'open-failed.png')
        require(state.get('close_sent'), 'No app window after ' + what)
        require(base.wait(lambda: launches() - before, 120), 'The run did not end after ' + what)
        log = library / 'logs' / sorted(launches() - before)[-1].replace('.exit.json', '.stdout.txt')
        proof = json.loads(log.read_text(encoding='utf-8-sig'))
        require(proof.get('passed') is True and proof.get('product_run') is True and proof.get('appcontainer') == 1, '%s: %r' % (what, {k: proof.get(k) for k in ('passed', 'appcontainer')}))
        time.sleep(2)
        return state['window_seconds']

    report, manager = [], None
    try:
        for index, (file, package) in enumerate(files):
            os.startfile(str(file))
            if manager is None:
                require(base.wait(lambda: base.processes(manager_exe), 60), 'The double click did not start AndroDos')
                manager = min(base.processes(manager_exe))
                require(ui('press', 'FirstRunContinueButton'), 'the first-run screen')
            said = lambda: ui('text', 'ConfirmInstallButton', 0)
            require(base.wait(lambda: WORDS[language][2] in (said() or '') and ui('text', 'SummaryPackageText', 0) == package, 90), 'The file is not shown for approval: %r' % said())
            catalog = library / 'apps.json'
            require(not app_windows() and package not in (catalog.read_text(encoding='utf-8') if catalog.is_file() else ''), 'Something was installed or run before the user agreed')
            ps('picture.ps1', '-Process', manager, '-Path', out / ('open-%d-review.png' % index))
            require(ui('text', 'TitleText', 0) is None, 'Something is asked over the file that was opened')
            require(ui('press', 'ConfirmInstallButton'), 'the install button')
            first = run_and_close('installing ' + package)
            require(package in catalog.read_text(encoding='utf-8'), 'Not in the library: ' + package)
            os.startfile(str(file))
            again = run_and_close('the second double click on ' + package)
            require(base.wait(lambda: base.processes(manager_exe) == {manager}, 30), 'More than one AndroDos is open')
            report.append({'file': Path(file).name, 'package': package, 'first_window_seconds': first, 'second_window_seconds': again})
        # AndroDos closed: the click opens the installed app, and AndroDos's own window stays aside.
        subprocess.run(['taskkill', '/F', '/PID', str(manager)], capture_output=True)
        require(base.wait(lambda: not base.processes(manager_exe), 30), 'AndroDos did not close')
        os.startfile(str(files[0][0]))
        require(base.wait(lambda: base.processes(manager_exe), 60), 'The double click did not start AndroDos again')
        manager = min(base.processes(manager_exe))
        require(base.wait(app_windows, 120), 'No app window when AndroDos was closed')
        shown = windows_of(manager)
        report.append({'file': files[0][0].name, 'androdos_was_closed': True, 'window_seconds': run_and_close('a double click with AndroDos closed'), 'own_windows_shown': shown})
        require(not shown, 'The management window covers the app that was opened: %r' % shown)
        # A file opened while AndroDos asks about ads: the question goes, the app opens, and nothing was decided for the user.
        subprocess.run(['taskkill', '/F', '/PID', str(manager)], capture_output=True)
        require(base.wait(lambda: not base.processes(manager_exe), 30), 'AndroDos did not close')
        subprocess.Popen([str(manager_exe)])
        require(base.wait(lambda: base.processes(manager_exe), 60), 'AndroDos did not start')
        manager = min(base.processes(manager_exe))
        asked = ui('text', 'TitleText', 90)
        require(asked, 'The question about ads did not come')
        os.startfile(str(files[0][0]))
        report.append({'file': files[0][0].name, 'over_the_question': asked, 'window_seconds': run_and_close('a double click over the question about ads')})
        require(ui('text', 'TitleText', 0) is None, 'The question about ads stayed')
        require('BlockAds' not in json.loads((library / 'settings.json').read_text(encoding='utf-8-sig')), 'An answer about ads was kept that the user did not give')
        return report
    finally:
        for process in base.processes(manager_exe):
            subprocess.run(['taskkill', '/F', '/PID', str(process)], capture_output=True)


def installed_by_an_app(fixture, offered, package, manager_exe, cli, library, out):
    """An app that installs others (art/framework/INSTALL-HOST.md), the whole way: it asks, the installed AndroDos shows its
    installation screen, the user agrees there, and the app hears it. AndroDos is closed before and after."""
    store = script_of('store-windows-tests')
    base = store.base
    require(not base.processes(manager_exe), 'AndroDos is open before the app that installs')

    def ask(*arguments):
        done = subprocess.run([cli, '--root', str(library), *arguments], capture_output=True, text=True, encoding='utf-8', timeout=600)
        require(done.returncode == 0, 'AndroDos.Cli %s: %s' % (arguments[0], done.stderr[-1500:]))
        return json.loads(done.stdout)

    def ui(action, control, seconds=60):
        r = subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(out / 'ui.ps1'), '-Process', str(manager), '-Action', action,
                            '-Id', control, '-Seconds', str(seconds)], capture_output=True, text=True, encoding='utf-8')
        return r.stdout.strip() if r.returncode == 0 else None

    known = lambda: [x['Identity']['Package'] for x in ask('list')]
    for app in ask('list'):
        if app['Identity']['Package'] == package:
            ask('remove', app['Id'])
    require(package not in known(), 'Still in the library: ' + package)
    asker = ask('import', str(fixture))
    files = library / 'data' / asker['Id'] / 'first/user/0' / asker['Id'] / 'files'
    (files / 'offer').mkdir(parents=True)
    for file in offered:
        (files / 'offer' / file.name).write_bytes(file.read_bytes())

    def said():
        report = files / 'location.txt'
        return dict(x.split('=', 1) for x in report.read_text(encoding='utf-8').splitlines() if '=' in x) if report.is_file() else {}

    try:
        os.startfile(str(fixture))
        require(base.wait(lambda: base.processes(manager_exe), 60), 'AndroDos did not start')
        manager = min(base.processes(manager_exe))
        require(base.wait(app_windows, 240), 'The app that installs has no window')
        shown = base.wait(lambda: ui('text', 'SummaryPackageText', 0) == package and ui('text', 'ConfirmInstallButton', 0), 120)
        subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(out / 'picture.ps1'), '-Process', str(manager), '-Path', str(out / 'asked-by-app.png')])
        require(shown, 'The installation screen does not show what the app asked for: %r' % said())
        asks = ui('text', 'OriginFromText', 0)
        require(asker['DisplayName'] in (asks or ''), 'The screen does not say which app asks: %r' % asks)
        require('answer' not in said() and package not in known(), 'Something was installed before the user agreed: %r' % said())
        require(ui('press', 'ConfirmInstallButton'), 'the install button')
        require(base.wait(lambda: 'end' in said(), 240), 'The app did not hear the answer: %r' % said())
        require(said().get('answer') == 'asked 0 ' + package and said().get('offered') == str(len(offered)), 'The app heard: %r' % said())
        require(package in known(), 'Not in the library: ' + package)
        for hwnd in app_windows():
            user32.PostMessageW(hwnd, 0x0010, 0, 0)  # WM_CLOSE
        require(base.wait(lambda: not app_windows(), 120), 'The app that installs did not close')
        return {'app': asker['DisplayName'], 'asks': asks, 'heard': said()['answer'], 'files': len(offered)}
    finally:
        for process in base.processes(manager_exe):
            subprocess.run(['taskkill', '/F', '/PID', str(process)], capture_output=True)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--setup', required=True, type=lambda x: str(Path(x).resolve()))
    p.add_argument('--cli', required=True, type=lambda x: str(Path(x).resolve()), help='AndroDos.Cli.exe from the same build')
    p.add_argument('--fixture', required=True, type=lambda x: str(Path(x).resolve()))
    p.add_argument('--split-fixture', required=True, type=lambda x: str(Path(x).resolve()),
                   help='folder with the split fixture APKs (hashes pinned by the workflow)')
    p.add_argument('--store-fixture', type=Path, help='the app that installs others, of a gate that has it')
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
        spoken = windows_language()
        require_words(spoken, 'After Setup on a Windows in ' + spoken)

        def setup_again(log, *more):
            """Setup over what is installed, as an update runs it."""
            again = subprocess.run([a.setup, '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/LOG=' + str(out / log), *more], timeout=900)
            require(again.returncode == 0 and manager_exe.is_file() and entry(ENGINE_ID, 'DisplayVersion') == a.engine_version, 'Setup over an installed AndroDos (%s): exit %d' % (log, again.returncode))

        report['steps'].append({'step': 'install', 'windows_language': spoken, 'seconds': round(time.time() - started, 1), 'engine_files': len(manifest['files']), 'icons': icons})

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

        # The file menus in each language of Setup. Hebrew is last: its words are checked below with the command.
        library = local / 'AndroDos'
        require(not (library / 'desktop-ui.json').exists(), 'The user has settings before AndroDos was open')
        for language in ('en', 'fr', 'he'):
            setup_again('setup-%s.log' % language, '/LANG=' + language)
            require_words(language, 'After Setup in ' + language)
        given = {e: opens_with(e) for e in APP_FILES}
        require(all(g and Path(g).resolve() == manager_exe.resolve() for g in given.values()), 'Windows opens app files with: %r' % given)
        menus = {e: app_menu(e) for e in APP_FILES}
        require(all(m and m[0] == 'פתח ב-AndroDos' and m[1].lower() == '"%s" "%%1"' % str(manager_exe).lower() for m in menus.values()), 'The file menus: %r' % menus)
        clicked = bundle_dir / 'אפליקציה לבדיקה.apk'
        clicked.write_bytes(Path(a.fixture).read_bytes())
        opened = open_from_windows([(clicked, app['Identity']['Package']), (bundle, 'com.androdos.splitfixture')], manager_exe, library, out, spoken)
        report['steps'].append({'step': 'app files opened from Windows by a double click', 'opens_with': given, 'opened': opened})

        if a.store_fixture:
            report['steps'].append({'step': 'an app that installs others, and the user who agrees in AndroDos', **installed_by_an_app(
                a.store_fixture.resolve(), [split_dir / name for name in parts], 'com.androdos.splitfixture', manager_exe, a.cli, library, out)})
        else:
            report['steps'].append({'step': 'an app that installs others', 'not_checked': 'this gate has no such fixture'})

        # AndroDos was open: it is in the language of Windows, and so are the menus that Setup had written in Hebrew.
        require_words(spoken, 'After AndroDos was open')
        # Whoever used AndroDos in Hebrew has this in the settings, also from a version without a choice: it stays after an
        # update on a Windows in another language.
        saved = library / 'desktop-ui.json'
        preferences = json.loads(saved.read_text(encoding='utf-8-sig'))
        require(preferences.get('Language') is None, 'AndroDos saved a language that nobody chose: %r' % preferences.get('Language'))
        saved.write_text(json.dumps({**preferences, 'Language': 'he'}, indent=2, ensure_ascii=False), encoding='utf-8')
        setup_again('setup-update.log', '/LANG=en')
        require_words('he', 'After an update for a user of Hebrew')
        report['steps'].append({'step': 'the file menus follow the language', 'windows': spoken, 'setup': ['en', 'fr', 'he'], 'kept_for_hebrew_settings': True})

        # Notifications of closed apps: microG that stays, and AndroDos started for a message.
        require(starts_with_windows() is None, 'AndroDos starts with Windows, and nobody asked for it')
        command = '"%s" --root "%s" --background' % (manager_exe, profile)
        starts_with_windows(command)
        stays = StandIn(profile / 'data')
        setup_again('setup-background.log')
        stays.thread.join(5)
        require(stays.asked, 'Setup changed the files while microG ran')
        require(starts_with_windows() == command, 'Setup changed the start with Windows: %r' % starts_with_windows())
        quiet = lambda *more: subprocess.run([str(manager_exe), '--root', str(profile), *more], timeout=300).returncode
        require(quiet('--background') == 0 and starts_with_windows() is None, 'It still starts with Windows after it was turned off')
        record = {'step': 'notifications of closed apps', 'setup_ended_microg': True}
        doctor = subprocess.run([str(engine_dir / 'engine/AndroDos.Engine.exe'), 'doctor'], capture_output=True, text=True, encoding='utf-8', timeout=60)
        require(quiet('--wake', app_id) == 2 and not list((profile / 'logs').glob('*-woken-*')), 'An app was started for a message that nobody wants')
        if '"wakes_apps":true' in doctor.stdout:
            kept = (profile / 'settings.json').read_text(encoding='utf-8-sig')
            (profile / 'settings.json').write_text(json.dumps({**json.loads(kept), 'MicroG': True, 'MicroGAccount': True, 'MicroGPush': True}), encoding='utf-8')
            home = profile / 'data' / app_id
            woken = subprocess.Popen([str(manager_exe), '--root', str(profile), '--wake', app_id])
            until = time.time() + 180
            while time.time() < until and not app_event(home, 'hidden', 'is set') and woken.poll() is None:
                time.sleep(0.5)
            require(app_event(home, 'hidden', 'is set') and not app_windows(), 'The app was not started without a window: exit %r' % woken.poll())
            time.sleep(5)
            require(not app_windows() and woken.poll() is None, 'A window opened, or the app ended by itself: exit %r' % woken.poll())
            require(app_event(home, 'close', 'set') and woken.wait(120) == 0, 'The app that was started for a message did not close well')
            (profile / 'settings.json').write_text(kept, encoding='utf-8')
            require(len(list((profile / 'logs').glob('*-woken-%s.exit.json' % app_id))) == 1, 'No log of the run')
            record['app_started_without_a_window'] = True
        else:
            record['app_started_without_a_window'] = 'not checked: this engine cannot'
        report['steps'].append(record)
        starts_with_windows(command)  # as the user has it, for the uninstaller

        # Links that come back from a browser (AndroDos.Core AppLinks): an address of a running app's own kind, as a browser opens it.
        shell32 = ctypes.WinDLL('shell32')
        shell32.ShellExecuteW.argtypes = [wt.HWND, wt.LPCWSTR, wt.LPCWSTR, wt.LPCWSTR, wt.LPCWSTR, ctypes.c_int]
        shell32.ShellExecuteW.restype = ctypes.c_void_p
        kind = 'androdos.setup-test'
        stale = [(r'Software\AndroDos\Links', kind, str(profile)), (r'Software\Classes' + '\\' + kind, 'AndroDos', str(profile)), (r'Software\Classes' + '\\' + kind, 'URL Protocol', ''),
                 (r'Software\Classes' + '\\' + kind + r'\shell\open\command', '', '"%s" --root "%s" --link "%%1"' % (manager_exe, profile))]
        def told(path):
            try:
                winreg.CloseKey(winreg.OpenKey(winreg.HKEY_CURRENT_USER, path))
                return True
            except OSError:
                return False
        def tell():
            """What an app leaves that ended with the computer."""
            for path, name, value in stale:
                with winreg.CreateKeyEx(winreg.HKEY_CURRENT_USER, path) as key:
                    winreg.SetValueEx(key, name, 0, winreg.REG_SZ, value)
        tell()
        opened = shell32.ShellExecuteW(None, 'open', kind + ':/signed-in?code=1', None, None, 1)
        require((opened or 0) > 32, 'Windows did not open the address: %r' % opened)
        until = time.time() + 60
        while told(stale[1][0]) and time.time() < until:
            time.sleep(0.5)
        require(not told(stale[1][0]) and not app_windows(), 'An address of an app that does not run: Windows still knows it, or something opened')
        report['steps'].append({'step': 'an address of an app that ended is forgotten'})
        tell()  # for the uninstaller

        uninstaller = manager_dir / 'unins000.exe'
        proc = subprocess.run([str(uninstaller), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/LOG=' + str(out / 'uninstall.log')], timeout=600)
        require(proc.returncode == 0, 'Uninstall exit %d' % proc.returncode)
        for _ in range(60):  # Inno's uninstaller finishes from a temporary copy.
            if not manager_exe.exists() and entry(ENGINE_ID, 'DisplayVersion') is None:
                break
            time.sleep(2)
        require(not manager_exe.exists() and entry(MANAGER_ID, 'DisplayVersion') is None, 'The manager was not removed')
        require(entry(ENGINE_ID, 'DisplayVersion') is None and not (engine_dir / 'engine/AndroDos.Engine.exe').exists(), 'The engine was not removed')
        left = {e: (opens_with(e), app_menu(e)) for e in APP_FILES}
        require(not any(m or (g and Path(g).resolve() == manager_exe.resolve()) for g, m in left.values()), 'Windows still knows AndroDos for app files: %r' % left)
        require(starts_with_windows() is None, 'Windows still starts AndroDos: %r' % starts_with_windows())
        require(not told(stale[1][0]) and not told(r'Software\AndroDos\Links'), 'Windows still knows the addresses of AndroDos\'s apps')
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
