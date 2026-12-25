"""An app with ads, without and with the blocking (docs/ADS.md): the ads fixture
(samples/art-ads, built in CI by scripts/ads-fixture.py), which has Google's
published ad library and Google's own test ads, run twice by run-app inside its
AppContainer.

- shown: without the blocking. The ads must come, or the other run proves
  nothing: a banner, and an ad over the whole window, photographed.
- blocked: with it. No ad of any kind; every request is answered with a
  failure, soon; the app goes on, its window opens as fast, and it ends well.

The two runs' times and memory are written side by side.
"""
import argparse, importlib.util, json, os, platform, shutil, subprocess, sys, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'scripts' / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


webview = load('webview_windows_tests', 'webview-windows-tests.py')
pick = load('file_pick_windows_tests', 'file-pick-windows-tests.py')
app_run = load('app_windows_run', 'app-windows-run.py')
fixture = load('ads_fixture', 'ads-fixture.py')
tests = pick.tests
require, sha, wait = tests.require, tests.sha, pick.wait
APP_ID = fixture.PACKAGE
KINDS = ['banner', 'app_open', 'rewarded', 'interstitial']


def run(name, engine, runtime, apk, framework, out, ui, screen, failures):
    root = Path(tempfile.gettempdir()) / 'AndroDos ads שלום'
    shutil.rmtree(root, ignore_errors=True)
    written = root / APP_ID / 'first/user/0' / APP_ID / 'files/ads.txt'
    record = {'run': name}

    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))

    def lines():
        try:
            return written.read_text(encoding='utf-8', errors='replace').splitlines()
        except OSError:
            return []

    began = time.time()
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(apk), str(framework), sha(framework), str(root), APP_ID, '--internet'] + (['--block-ads'] if name == 'blocked' else []),
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace')
    output = {}
    readers = [threading.Thread(target=lambda key, stream: output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
               for key, stream in [('stdout', proc.stdout), ('stderr', proc.stderr)]]
    for reader in readers:
        reader.start()
    alive = lambda: proc.poll() is None

    def picture(label):
        h = ui.window(5)
        if h:
            (out / ('%s-%s.bmp' % (name, label))).write_bytes(ui.capture(h, composed=True))
            (out / ('%s-%s-screen.bmp' % (name, label))).write_bytes(screen.capture(h)[0])
    try:
        h = ui.window(180)
        require(h, 'no app window')
        need(wait(lambda: 'started' in lines() or not alive(), 60) and alive(), 'the app did not start')
        record['started_seconds'] = round(time.time() - began, 1)
        if name == 'shown':
            wait(lambda: 'banner loaded' in lines() or not alive(), 120)
            time.sleep(3)
            picture('banner')
            wait(lambda: any(l.startswith('interstitial ') and l != 'interstitial loaded' for l in lines()) or not alive(), 90)
            time.sleep(4)
            picture('interstitial')
        need(wait(lambda: 'done' in lines() or not alive(), 180), 'not every request for an ad was answered: %r' % lines()[-6:])
        record['answered_seconds'] = round(time.time() - began, 1)
        ticks = lambda: sum(l.startswith('alive ') for l in lines())
        before = ticks()
        need(wait(lambda: ticks() >= before + 3 or not alive(), 60) and ticks() >= before + 3, "the app's main thread stopped after the answers")
        picture('end')
        if alive():
            ui.close(ui.window(5) or h)
        proc.wait(timeout=120)
    except Exception as error:
        need(False, '%s: %s' % (type(error).__name__, error))
    finally:
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
    stderr = output.get('stderr', '')
    (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
    (out / (name + '.stdout.log')).write_text(output.get('stdout', ''), encoding='utf-8')
    said = record['app_said'] = [l for l in lines() if not l.startswith('alive ')]
    record['exit'] = proc.returncode
    need(proc.returncode == 0, 'exit %r' % proc.returncode)
    try:
        proof = json.loads(output.get('stdout', '') or 'null') or {}
    except ValueError:
        proof = {}
    record['peak_memory_mb'] = round(proof.get('peak_memory_bytes', 0) / 1048576, 1)
    record['cpu_ms'] = proof.get('cpu_user_ms', 0) + proof.get('cpu_kernel_ms', 0)
    faults = [l[:200] for l in stderr.splitlines() if pick.FAULTS.search(l)][:5]
    need(not faults, 'faults in the log: %r' % faults)
    counted = {}
    for l in stderr.splitlines():
        if l.startswith('ANDRODOS_ADS not-found='):
            host, _, count = l.split('not-found=', 1)[1].partition(' count=')
            counted[host] = int(count.split()[0])
    record['refused'] = counted
    loaded = [k for k in KINDS if k + ' loaded' in said]
    if name == 'shown':
        need('banner' in loaded and 'interstitial' in loaded, 'no ads without the blocking, so nothing is proven: %r' % said)
        need('interstitial shown' in said, 'the ad over the whole window was not shown: %r' % said)
        need('ANDRODOS_ADS' not in stderr, 'something was refused without the blocking')
    else:
        need('ANDRODOS_ADS blocked=1' in output.get('stdout', '') + stderr, 'the engine did not say that ads are blocked')
        need(not loaded, 'ads came through: %r' % loaded)
        need(all(any(l.startswith(k + ' failed') for l in said) for k in KINDS), 'the app was not told of every ad: %r' % said)
        need(counted, 'no ad server was refused')
    return record


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'webview-provider', 'webview-bridge', 'angle', 'output']:
        p.add_argument('--' + n, required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ['amd64', 'x86_64'], 'Actual Windows x64 required')
    engine, native = Path(a.engine).resolve(), Path(a.native_build).resolve()
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    framework_dir = Path(a.framework).resolve()
    manifest = json.loads((framework_dir / 'report.json').read_text())
    framework = framework_dir / manifest['output']['file']
    require(sha(framework) == manifest['output']['sha256'], 'Changed Framework candidate')
    fixtures = Path(a.resource_fixture).resolve()
    fixture_report = json.loads((fixtures / 'report.json').read_text())
    font_apk = fixtures / 'resource-fixture.apk'
    require(fixture_report['official_apk_v2_verified'] and fixture_report['apk']['sha256'] == sha(font_apk), 'Changed signed resource APK')
    row = json.loads((fixtures / 'ads/report.json').read_text())
    apk = fixtures / 'ads' / row['file']
    require(row['official_apk_v2_verified'] and row['package'] == APP_ID and sha(apk) == row['sha256'], 'Unverified ads fixture')
    require(row['sources'] == fixture.sources(), 'Changed ads fixture sources')
    system = native / 'runtime/system'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture': {k: row[k] for k in ('package', 'sha256', 'bytes')}, 'runs': [], 'failures': []}
    failures = result['failures']

    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    ui = tests.ProductRunUser()
    screen = webview.Screen(ui)
    profile, root = 'AndroDos.App.' + APP_ID, Path(tempfile.gettempdir()) / 'AndroDos ads שלום'
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        result['webview_provider'] = tests.stage_webview_provider(system, Path(a.webview_provider).resolve(), Path(a.webview_bridge).resolve(), framework_dir)
        # As in the product: an ad with a video asks for OpenGL (51618856391, Server 2025, ended the app without it).
        result['angle'] = app_run.stage_angle(Path(a.angle).resolve(), native / 'runtime')
        # A WebView2 runtime as a user's Windows has it: one of the images keeps an old one.
        result['webview_runtime'] = webview.runtime_facts()
        if (webview.version_tuple(result['webview_runtime']['best'] or '') or (0,)) < webview.MINIMUM:
            result['webview_update'] = webview.update_runtime(out)
        for name in ['shown', 'blocked']:
            tests.delete_app_profile(profile)
            result['runs'].append(run(name, engine, native / 'runtime', apk, framework, out, ui, screen, failures))
            save()
            print(json.dumps(result['runs'][-1], ensure_ascii=False), flush=True)
        shown, blocked = result['runs']
        # No slower to its first screen than without the blocking, beyond what two runs differ by themselves.
        if 'started_seconds' in shown and 'started_seconds' in blocked and blocked['started_seconds'] > shown['started_seconds'] * 1.5 + 3:
            failures.append('the blocking made the start slower: %r s, without it %r s' % (blocked['started_seconds'], shown['started_seconds']))
        result['passed'] = not failures and len(result['runs']) == 2
    except Exception as error:
        failures.append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
        shutil.rmtree(system, ignore_errors=True)
        for name in ['libEGL.dll', 'libGLESv2.dll']:  # the next gates run without them
            (native / 'runtime' / name).unlink(missing_ok=True)
        save()
    require(result['passed'], 'Ads gate failed:\n' + '\n'.join(failures))


if __name__ == '__main__':
    main()
