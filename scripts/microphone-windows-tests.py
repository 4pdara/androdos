"""The PC's microphone (art/framework/MEDIA-HOST.md, "The microphone"): the
app patterns fixture (samples/art-apps/Microphone.java, built in CI by
scripts/apps-fixture.py) run by run-app inside its AppContainer.

Runs:
- tone: the engine gives its test tone instead of a device
  (ANDRODOS_MICROPHONE_TEST=1), so every sample is known. Before the user
  decided, the app sees that there is a microphone but AudioRecord is
  uninitialized and MediaRecorder refuses the source, and the engine starts no
  recording. The app asks, this script answers Yes, and then AudioRecord must
  give the tone exactly (16-bit, float, bytes; blocking and not), with its
  positions, timestamp and routed device, and MediaRecorder an AAC file (MP4
  and 3GP) that decodes to the tone. Its window is minimised while the app
  records: the recording goes on (DEVICE-ACCESS.md). The permission is taken back while the
  app records: silence. The app is closed while it records: the engine must
  stop that recording, and every other one.
- real: allowed before, without the tone: the PC's own microphone, or none (a
  CI runner). The feature, the input devices and AudioRecord must agree.
No sound may be in the logs, and none is kept in the results.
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
CHECKS = {'tone': ['listed', 'refused_record', 'refused_recorder', 'answer', 'tone_short', 'tone_float', 'not_blocking', 'callbacks',
                   'recorder_mp4', 'recorder_pause', 'recorder_limit', 'recorder_amr', 'left_open', 'microphone_end', 'silenced'],
          'real': ['real', 'microphone_end']}


def run(name, engine, runtime, apk, framework, out, ui, dialogs, failures):
    root = Path(tempfile.gettempdir()) / ('AndroDos microphone שלום ' + name)
    profile = 'AndroDos.App.' + APP_ID
    home = root / APP_ID
    files = home / 'first/user/0' / APP_ID / 'files'
    record = {'run': name}
    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    def said(key):
        return pick.read_report(files / 'apps.txt').get(key)
    shutil.rmtree(root, ignore_errors=True)
    tests.delete_app_profile(profile)
    files.mkdir(parents=True)
    (files / 'microphone').write_text('ask' if name == 'tone' else '')
    if name == 'real':
        (home / 'device-access.txt').write_bytes(b'microphone=allowed\n')  # as the manager writes a decision
    proc, output, readers = apps.start(engine, runtime, apk, framework, root, extra={'ANDRODOS_MICROPHONE_TEST': '1' if name == 'tone' else '0'})
    alive = lambda: proc.poll() is None
    try:
        h = ui.window(420)
        require(h, name + ': no app window')
        if name == 'tone':
            box = dialogs.wait(proc.pid, 120)
            need(box, 'no question about the microphone')
            if box:
                record['question'] = apps.message_text(dialogs, box)
                need(any(word in record['question'] for word in apps.DEVICE_WORDS['microphone']), 'the question: %r' % record['question'])
                need(said('refused_recorder') == 'ok', 'the app asked before its first checks')
                time.sleep(1.5)  # Yes is disabled for the first second
                dialogs.user.PostMessageW(dialogs.user.GetDlgItem(box, apps.IDYES), apps.BM_CLICK, 0, 0)
                need(dialogs.gone(box, 30), 'the question stayed open')
        need(wait(lambda: said('microphone_end') or not alive(), 240) and said('microphone_end'), 'the app did not finish its list')
        if name == 'tone' and alive():
            dialogs.user.ShowWindow(h, 6)  # SW_MINIMIZE
            time.sleep(3)
            need(dialogs.user.IsIconic(h) and said('silenced') is None, 'silence before the permission was taken back, or the window was not minimised')
            dialogs.user.ShowWindow(h, 9)  # SW_RESTORE
            (home / 'device-access.txt').write_bytes(b'microphone=denied\n')  # as the manager writes it
            need(wait(lambda: said('silenced') or not alive(), 30) and said('silenced'), 'the recording went on after the permission was taken back')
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
        shutil.rmtree(root, ignore_errors=True)  # with the recorded files
    stderr = output.get('stderr', '')
    (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
    (out / (name + '.stdout.log')).write_text(output.get('stdout', ''), encoding='utf-8')
    record['exit'] = proc.returncode
    need(proc.returncode == 0, 'run failed: exit %r' % proc.returncode)
    for check in CHECKS[name]:
        need(report.get(check) == 'ok', '%s: %r' % (check, report.get(check)))
    lines = record['lines'] = [l[l.index('ANDRODOS_MICROPHONE '):][:200].strip() for l in stderr.splitlines() if 'ANDRODOS_MICROPHONE ' in l]
    starts = [l for l in lines if re.match(r'ANDRODOS_MICROPHONE start .*answer=ok$', l)]
    stops = [l for l in lines if l.startswith('ANDRODOS_MICROPHONE stop stream=')]
    need(not any(word in l for l in lines for word in ('unavailable', 'invalid', 'late')), 'the broker: %r' % lines)
    need(len(starts) == len(stops), 'recordings started %d, stopped %d' % (len(starts), len(stops)))
    if name == 'tone':
        need(any(l.endswith('allowed=withdrawn') for l in lines), 'no line about the permission taken back')
        need(len(starts) >= 8 and all('source=tone' in l for l in starts), 'the recordings: %r' % starts)
        asked = [i for i, l in enumerate(stderr.splitlines()) if 'ANDRODOS_DEVICE_ACCESS device=microphone question=allowed' in l]
        first = [i for i, l in enumerate(stderr.splitlines()) if 'ANDRODOS_MICROPHONE start ' in l and 'answer=ok' in l]
        need(asked and first and asked[0] < first[0], 'a recording before the user allowed it')
    faults = [l[:200] for l in stderr.splitlines() if pick.FAULTS.search(l)][:5]
    need(not faults, 'faults in the log: %r' % faults)
    return record


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'output']:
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
    ui, dialogs = tests.ProductRunUser(), pick.Dialogs()
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        save()
        for name in ['tone', 'real']:
            result['runs'].append(run(name, engine, native / 'runtime', apk, framework, out, ui, dialogs, result['failures']))
            save()
            print(json.dumps({'run': name, 'failures': [f for f in result['failures'] if f.startswith(name + ':')]}, ensure_ascii=False), flush=True)
        result['passed'] = not result['failures'] and len(result['runs']) == 2
    except Exception as error:
        result['failures'].append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        shutil.rmtree(system, ignore_errors=True)
        save()
    require(result['passed'], 'Microphone gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
