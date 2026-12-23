"""Text to speech with Windows' own voices (art/framework/SPEECH-HOST.md): the
app patterns fixture (samples/art-apps/Speech.java, built in CI by
scripts/apps-fixture.py) run by run-app inside its AppContainer.

Runs:
- voices: the voices of this Windows. This script reads which there are from
  Windows' registry. If there is one, the app must have voices and speak: start
  and end in order, a queue, a stop in the middle, a file whose sound is not
  silence and has a plausible length. A Windows without any voice proves
  nothing about speech: the run then expects an app without voices, the report
  says so (windows_voices_proven false), and with --need-voices the gate fails.
- test: the engine's test source (ANDRODOS_SPEECH_TEST=1): every sample, word
  and duration is known.
- none: a PC without any voice (ANDRODOS_SPEECH_TEST=off): as a phone without
  data. An error for each text, no crash.
In each, the app opens the text to speech settings: the user must be asked
first, and says no. The text said must not be in the logs.
"""
import argparse, importlib.util, json, os, platform, re, shutil, tempfile, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('apps_windows_tests', ROOT / 'scripts/apps-windows-tests.py')
apps = importlib.util.module_from_spec(spec)
spec.loader.exec_module(apps)
pick, tests = apps.pick, apps.tests
require, sha, wait = tests.require, tests.sha, pick.wait
APP_ID = apps.APP_ID
COMMON = ['speech_engine', 'speech_init', 'speech_voices', 'speech_languages', 'speech_check_data', 'speech_shutdown', 'speech_settings']
SOUND = ['speech_set_language', 'speech_speak', 'speech_queue', 'speech_stop', 'speech_file', 'speech_nothing']
SILENT = ['speech_no_voice']


def installed_voices():
    """The voices Windows knows: its own (OneCore) and SAPI 5's, by the names of their registry keys."""
    import winreg
    found = {}
    for kind, path in [('windows', r'SOFTWARE\Microsoft\Speech_OneCore\Voices\Tokens'), ('sapi', r'SOFTWARE\Microsoft\Speech\Voices\Tokens')]:
        found[kind] = []
        try:
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, path) as key:
                found[kind] = [winreg.EnumKey(key, i) for i in range(winreg.QueryInfoKey(key)[0])]
        except OSError:
            pass
    return found


def run(name, engine, runtime, apk, framework, out, ui, dialogs, failures, installed):
    root = Path(tempfile.gettempdir()) / ('AndroDos speech שלום ' + name)
    profile = 'AndroDos.App.' + APP_ID
    files = root / APP_ID / 'first/user/0' / APP_ID / 'files'
    spoken = name == 'test' or name == 'voices' and any(installed.values())
    record = {'run': name, 'spoken': spoken}
    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    def said(key):
        return pick.read_report(files / 'apps.txt').get(key)
    shutil.rmtree(root, ignore_errors=True)
    tests.delete_app_profile(profile)
    files.mkdir(parents=True)
    (files / 'speech').write_text(name if spoken else 'none')
    proc, output, readers = apps.start(engine, runtime, apk, framework, root, extra={'ANDRODOS_SPEECH_TEST': {'test': '1', 'none': 'off'}.get(name, '0')})
    alive = lambda: proc.poll() is None
    try:
        h = ui.window(420)
        require(h, name + ': no app window')
        need(wait(lambda: said('speech_end') or not alive(), 420) and said('speech_end'), 'the app did not finish its list')
        box = dialogs.wait(proc.pid, 60) if alive() and said('speech_settings_asked') else None
        need(box, 'no question before the settings')
        if box:
            record['question'] = apps.message_text(dialogs, box)
            need('speech' in record['question'] or 'הדיבור' in record['question'], 'the question: %r' % record['question'])
            time.sleep(1)
            dialogs.press(box, apps.IDNO)
            need(dialogs.gone(box, 30), 'the question stayed open')
        time.sleep(1)
        shown = ui.window(5)
        if alive():
            ui.close(shown or h)
        proc.wait(timeout=180)
    except Exception as error:
        need(False, '%s: %s' % (type(error).__name__, error))
    finally:
        for left in dialogs.of_process(proc.pid) if alive() else []:
            dialogs.user.PostMessageW(left, pick.WM_CLOSE, 0, 0)
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        report = record['report'] = pick.read_report(files / 'apps.txt')
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
    stderr = output.get('stderr', '')
    (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
    (out / (name + '.stdout.log')).write_text(output.get('stdout', ''), encoding='utf-8')
    record['exit'] = proc.returncode
    need(proc.returncode == 0, 'run failed: exit %r' % proc.returncode)
    for check in COMMON + (SOUND if spoken else SILENT):
        need(report.get(check) == 'ok', '%s: %r' % (check, report.get(check)))
    need('speech_failure' not in report, 'the app: %r' % report.get('speech_failure'))
    lines = record['lines'] = [l[l.index('ANDRODOS_SPEECH '):][:200].strip() for l in stderr.splitlines() if 'ANDRODOS_SPEECH ' in l]
    voices = next((l for l in lines if l.startswith('ANDRODOS_SPEECH voices ')), '')
    counts = dict((key, int(value)) for key, value in re.findall(r'(\w+)=(\d+)', voices))
    if name == 'voices':
        need(set(counts) == {'windows', 'sapi'} and bool(sum(counts.values())) == spoken, 'the engine found %r, Windows has %r' % (voices, installed))
        need(bool(counts.get('windows')) == bool(installed['windows']), 'Windows\' own voices: %r of %r' % (voices, installed['windows']))
    else:
        need(counts == {'test': 2 if spoken else 0}, 'the test source: %r' % voices)
    end = next((l for l in lines if l.startswith('ANDRODOS_SPEECH end ')), '')
    need(not spoken or re.search(r'said=[1-9]\d* failed=0$', end), 'the engine said: %r' % lines)
    need('ANDRODOS_DESKTOP request=settings answer=declined' in stderr, 'the settings were not declined')
    need('hundred metres' not in stderr and 'main road' not in stderr, 'the text is in the log')
    faults = [l[:200] for l in stderr.splitlines() if pick.FAULTS.search(l)][:5]
    need(not faults, 'faults in the log: %r' % faults)
    return record


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'output']:
        p.add_argument('--' + n, required=True)
    p.add_argument('--need-voices', action='store_true')
    a = p.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ['amd64', 'x86_64'], 'Actual Windows x64 required')
    engine, native = Path(a.engine).resolve(), Path(a.native_build).resolve()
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
    apps_report = json.loads((fixture / 'apps/report.json').read_text())
    row = apps_report['apps']['apps']
    apk = fixture / 'apps' / row['file']
    require(apps_report['official_apk_v2_verified'] and row['package'] == APP_ID and sha(apk) == row['sha256'], 'Unverified app patterns fixture')
    source_dir = ROOT / 'samples/art-apps'
    require(sorted(apps_report['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source_dir).as_posix(), 'sha256': sha(f)}
            for f in source_dir.rglob('*') if f.is_file()], key=lambda r: r['file']), 'Changed app patterns fixture sources')
    system = native / 'runtime/system'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture': row, 'runs': [], 'failures': []}
    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    result['voices_of_windows'] = installed_voices()
    ui, dialogs = tests.ProductRunUser(), pick.Dialogs()
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        save()
        for name in ['voices', 'test', 'none']:
            result['runs'].append(run(name, engine, native / 'runtime', apk, framework, out, ui, dialogs, result['failures'], result['voices_of_windows']))
            save()
            print(json.dumps({'run': name, 'failures': [f for f in result['failures'] if f.startswith(name + ':')]}, ensure_ascii=False), flush=True)
        real = result['runs'][0]
        result['windows_voices_proven'] = real['spoken'] and not any(f.startswith('voices:') for f in result['failures'])
        if a.need_voices and not real['spoken']:
            result['failures'].append('voices: this Windows has no voice, so nothing was proven about its speech')
        print(json.dumps({'voices_of_windows': result['voices_of_windows'], 'windows_voices_proven': result['windows_voices_proven']}), flush=True)
        result['passed'] = not result['failures'] and len(result['runs']) == 3
    except Exception as error:
        result['failures'].append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        shutil.rmtree(system, ignore_errors=True)
        save()
    require(result['passed'], 'Speech gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
