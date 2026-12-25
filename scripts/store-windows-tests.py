"""The store as a user meets it (docs/STORE.md), in the installed manager,
against the real F-Droid: before the user's click nothing is on the disk; the
click brings the signed catalog and the cards' icons; the search finds an
app; its button, and the confirmation, install it into the library. The
window is pictured (store-*.png) with the real names and icons, and so is
the library with two installed apps' own icons.
"""
import argparse, importlib.util, json, os, platform, shutil, subprocess, tempfile, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('update_windows_tests', ROOT / 'scripts/update-windows-tests.py')
base = importlib.util.module_from_spec(spec)
spec.loader.exec_module(base)
require, wait = base.require, base.wait
PACKAGE, DRAWN = 'app.olauncher', 'org.fossify.clock'
LARGE, QUEUED = 'io.anuke.mindustry', 'org.fossify.math'  # both in the tested list the store opens with
PICTURE = r'''
param([int]$Process, [string]$Path)
Add-Type -AssemblyName System.Drawing
Add-Type 'using System; using System.Runtime.InteropServices; public struct R { public int L, T, Rt, B; } public static class W {
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out R r);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags); }'
$h = (Get-Process -Id $Process).MainWindowHandle
$r = New-Object R; [void][W]::GetWindowRect($h, [ref]$r)
$b = New-Object System.Drawing.Bitmap ($r.Rt - $r.L), ($r.B - $r.T)
$g = [System.Drawing.Graphics]::FromImage($b); $dc = $g.GetHdc(); [void][W]::PrintWindow($h, $dc, 2); $g.ReleaseHdc($dc)
$b.RotateFlip('RotateNoneFlipX') # a right-to-left window prints mirrored
$b.Save($Path)
'''
# UI Automation: set a text box's value (the search box).
SET = base.UIA.replace("if ($Action -eq 'text')", "if ($Action -like 'set:*') { $found.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern).SetValue($Action.Substring(4)); 'set'; exit 0 }\n      if ($Action -eq 'expand') { $found.GetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern).Expand(); 'open'; exit 0 }\n      if ($Action -eq 'text')")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--setup', required=True)
    p.add_argument('--output', required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows', 'Windows required')
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='AndroDos store '))
    (work / 'ui.ps1').write_text(SET, encoding='utf-8-sig')
    (work / 'picture.ps1').write_text(PICTURE, encoding='utf-8-sig')
    root, app = work / 'library שלום', Path(os.environ['LOCALAPPDATA']) / 'Programs/AndroDos'
    result, manager = {'passed': False, 'windows': platform.platform()}, None

    def ps(script, *arguments):
        return subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(work / script), *map(str, arguments)],
                              capture_output=True, text=True, encoding='utf-8')

    def ui(action, control, seconds=60):
        r = ps('ui.ps1', '-Process', manager.pid, '-Action', action, '-Id', control, '-Seconds', seconds)
        return r.stdout.strip() if r.returncode == 0 else None

    def picture(name):
        ps('picture.ps1', '-Process', manager.pid, '-Path', out / name)
        require((out / name).stat().st_size > 20000, 'no picture ' + name)

    try:
        code = subprocess.run([str(Path(a.setup).resolve()), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'], timeout=900).returncode
        require(code == 0, 'Setup failed: %r' % code)
        root.mkdir()
        # In Hebrew, as the settings of everyone from before the other languages say, on a Windows in English.
        (root / 'desktop-ui.json').write_text(json.dumps({'Language': 'he', 'FirstRunCompleted': True, 'AutoUpdatesEnabled': False, 'CompatibilityListEnabled': True, 'LastSeenVersion': '9999.0.0'}), encoding='utf-8')
        manager = subprocess.Popen([str(app / 'AndroDos.exe'), '--root', str(root)])
        require(wait((root / 'compat/compat.json').is_file, 120), 'the compatibility list did not arrive')
        # Everyone is asked once about ads (docs/ADS.md); the store comes after the answer.
        asked = ui('text', 'TitleText', 90)
        require(asked and 'פרסומות' in asked, 'the question about ads did not come: %r' % asked)
        picture('ads-question.png')
        require(ui('press', 'PrimaryActionButton'), 'the answer about ads')
        require(wait(lambda: ui('text', 'TitleText', 0) is None, 20) and json.loads((root / 'settings.json').read_text(encoding='utf-8-sig')).get('BlockAds') is True, 'the answer about ads was not kept')
        require(ui('press', 'StoreNav') and ui('text', 'StartStoreButton'), 'the store page did not open')
        time.sleep(3)
        require(not (root / 'store').exists(), 'the store fetched something before the user agreed')
        picture('store-welcome.png')
        require(ui('press', 'StartStoreButton'), 'the start button')
        require(wait((root / 'store/catalog.json').is_file, 300, 2), 'no catalog')
        title = ui('text', 'ResultsTitle')
        icons = root / 'store/icons'
        require(wait(lambda: icons.is_dir() and len(list(icons.iterdir())) >= 20, 180, 2), 'icons did not arrive')
        time.sleep(5)
        picture('store-real.png')
        result.update(title=title, icons=len(list(icons.iterdir())))
        apps = root / 'apps.json'

        def arrived(package, seconds):
            # The confirmation is closed by now: a message that is open says why the app was not installed.
            time.sleep(2)
            there = lambda: apps.is_file() and package in apps.read_text(encoding='utf-8')
            wait(lambda: there() or ui('text', 'MessageText', 0), seconds, 1)
            if not there():
                said = ui('text', 'MessageText', 0)
                if said:
                    ui('expand', 'TechnicalExpander', 5)
                    said += ' | %s' % ui('text', 'TechnicalDetailsText', 5)
                raise RuntimeError('the app was not installed: %s: %s' % (package, said))

        def install(package, words):
            require(ui('set:' + words, 'StoreSearchBox'), 'the search box')
            time.sleep(3)
            picture('store-search-%s.png' % words.split()[0])
            require(ui('press', 'Store-' + package), 'the app was not found: ' + package)
            require(ui('text', 'TitleText'), 'no confirmation')
            require(ui('press', 'PrimaryActionButton'), 'the confirmation')
            arrived(package, 180)
            time.sleep(2)

        install(PACKAGE, 'olauncher')
        picture('store-installed.png')
        installed = json.loads(apps.read_text(encoding='utf-8'))
        require(len(installed) == 1 and (root / 'apks' / (installed[0]['Sha256'] + '.apk')).is_file(), 'library %r' % installed)
        # An app whose icon is only drawn in its code (adaptive, vector): the library shows it, not a letter.
        install(DRAWN, 'fossify clock')
        # A second app chosen while a large one (75 MB) downloads waits for its turn, says so, and is installed after it.
        def choose(package, words):
            require(ui('set:' + words, 'StoreSearchBox'), 'the search box')
            time.sleep(1.5)
            require(ui('press', 'Store-' + package) and ui('press', 'PrimaryActionButton'), 'could not choose ' + package)

        choose(LARGE, 'mindustry')
        choose(QUEUED, 'fossify math')
        said = ui('text', 'Store-' + QUEUED)
        during = LARGE not in apps.read_text(encoding='utf-8')
        picture('store-queue.png')
        require(not during or 'ממתין בתור' in (said or ''), 'the waiting app does not say so: %r' % said)
        for package in (LARGE, QUEUED):
            arrived(package, 400)
        result['queue'] = {'said': said, 'chosen_during_download': during}
        time.sleep(2)
        require(ui('press', 'LibraryNav'), 'the library page')
        time.sleep(3)
        picture('library-icons.png')
        result.update(installed={'package': PACKAGE, 'version': installed[0]['Identity']['VersionName'], 'sha256': installed[0]['Sha256']}, passed=True)
    except Exception as error:
        result['error'] = '%s: %s' % (type(error).__name__, error)
        if manager and manager.poll() is None:
            ps('picture.ps1', '-Process', manager.pid, '-Path', out / 'failed.png')
        raise
    finally:
        if manager and manager.poll() is None:
            manager.kill()
            manager.wait()
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
        if (app / 'unins000.exe').is_file():
            subprocess.run([str(app / 'unins000.exe'), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'], timeout=600)
        shutil.rmtree(work, ignore_errors=True)
    print(json.dumps(result, ensure_ascii=False))


if __name__ == '__main__':
    main()
