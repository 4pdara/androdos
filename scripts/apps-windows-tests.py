"""What real apps do that failed in beta 5 (art/framework/ACTIVITY-HOST.md,
"The Windows user's desktop"): the app patterns fixture (samples/art-apps,
built in CI by scripts/apps-fixture.py) run by run-app inside its
AppContainer in the automatic window mode, driven from outside as a user does.

The app itself checks what needs no user (colours, maps, sockets, /proc,
fonts, MediaStore, package lists ...) and writes name=ok to files/apps.txt.
From outside:
- a dialog shown before the activity's own window, with a popup over it, and
  a see-through activity must all stay in one desktop window of the app;
- Escape must leave the second screen (Back);
- ACTION_CREATE_DOCUMENT must show Windows' own Save dialog (a #32770 window
  of the run-app process, outside the AppContainer); the file the user names
  must hold exactly what the app wrote, with the mark of a downloaded file;
- a web link must ask the user first, with the address in the question, and
  do nothing when the user says no;
- run again at once after closing, the app must start again; that run draws on
  the GPU path (ANDRODOS_GPU=warp) and shows two TextureViews, one drawn with
  a Canvas and one with OpenGL ES: the window must show red above green; then
  it ends its own process, as an Exit button does, which is a normal end;
- a third run asks for the microphone, the camera and the location
  (art/framework/DEVICE-ACCESS.md): nothing is held before the question; closed
  without an answer it may ask again; No is kept and not asked about again; Yes
  is held, but not from a click in the question's first second; a decision
  taken back in the engine's file, as the manager writes it, is seen while the
  app runs. No device is opened here.
"""
import argparse, ctypes, importlib.util, json, os, platform, re, shutil, subprocess, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'scripts' / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


pick = load('file_pick_windows_tests', 'file-pick-windows-tests.py')
app_run = load('app_windows_run', 'app-windows-run.py')
split = load('split_apk_windows_tests', 'split-apk-windows-tests.py')
tests = pick.tests
require, sha, wait = tests.require, tests.sha, pick.wait

APP_ID = 'com.androdos.appsfixture'
CHECKS = ['dialog_popup', 'popup_shown', 'color_hsv', 'camera', 'path_iterator', 'region_decoder', 'mapped_file', 'expat', 'big_integer',
          'network_interfaces', 'pipe', 'pipe_streams', 'file_dup', 'audio_record', 'proc', 'package_lists', 'change_icon', 'features', 'media_store', 'bitmap_bytes', 'shared_memory', 'memory_info', 'pdf_document', 'animated_image', 'tone_generator', 'texture_image', 'emoji', 'scripts',
          'fonts', 'second_back', 'toast', 'settings', 'chooser', 'shared_text', 'save_asked', 'save', 'link']
SAVED_NAME = 'קובץ שמור.txt'
SAVED_TEXT = 'נשמר דרך Windows\n'.encode('utf-8')
IDYES, IDNO, VK_ESCAPE, BM_CLICK = 6, 7, 0x1B, 0x00F5
DEVICE_CHECKS = ['unasked', 'dismissed', 'denied', 'denied_kept', 'allowed', 'taken_back', 'devices_end']
SHOWN_NAME = 'בדיקת התקנים'
DEVICE_WORDS = {'microphone': ('microphone', 'במיקרופון'), 'camera': ('camera', 'במצלמה'), 'location': ('location', 'במיקום')}


def app_windows(dialogs):
    """The visible desktop windows of the app (its window class)."""
    found = []
    def each(h, _):
        if dialogs.user.IsWindowVisible(h) and dialogs.class_name(h) == 'AndroDosWindow':
            found.append(h)
        return True
    dialogs.user.EnumWindows(dialogs.proc_type(each), 0)
    return found


def message_text(dialogs, box):
    texts = []
    def each(h, _):
        texts.append(dialogs.title(h))
        return True
    dialogs.user.EnumChildWindows(box, dialogs.proc_type(each), 0)
    return '\n'.join(texts)


def start(engine, runtime, apk, framework, root, gpu=None):
    env = {k: v for k, v in os.environ.items() if k not in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST')}
    if gpu:
        env['ANDRODOS_GPU'] = gpu
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(apk), str(framework), sha(framework), str(root), APP_ID, '--window', 'auto'],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
    output = {}
    readers = [threading.Thread(target=lambda key, stream: output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
               for key, stream in [('stdout', proc.stdout), ('stderr', proc.stderr)]]
    for reader in readers:
        reader.start()
    return proc, output, readers


def devices_run(engine, runtime, apk, framework, root, files, dialogs, ui, out, result, need):
    """The third run: the user's decisions about the PC's devices, answered as a user does."""
    home, record = root / APP_ID, {}
    result['devices'] = record
    kept = home / 'device-access.txt'
    for name in ('textures', 'quit'):
        (files / name).unlink(missing_ok=True)
    (files / 'devices').write_text('')
    need(not kept.exists(), 'a decision before any question: %r' % (kept.read_text() if kept.exists() else None))
    (home / 'app-name.txt').write_text(SHOWN_NAME + '\n' + APP_ID + '\n', encoding='utf-8')  # the manager's part (DeviceAccess.WriteName)
    proc, output, readers = start(engine, runtime, apk, framework, root)
    said = lambda key: pick.read_report(files / 'apps.txt').get(key)
    alive = lambda: proc.poll() is None

    def question(device, answer):
        """One question: names the device and the app, then "close", "no" or "yes"."""
        box = dialogs.wait(proc.pid, 120) if alive() else None
        need(box, 'no question about the ' + device)
        if not box:
            return
        text = message_text(dialogs, box)
        record.setdefault('questions', []).append(text)
        need(any(word in text for word in DEVICE_WORDS[device]) and SHOWN_NAME in text and APP_ID in text, 'the question about the %s: %r' % (device, text))
        if answer == 'close':
            dialogs.user.PostMessageW(box, pick.WM_CLOSE, 0, 0)
        elif answer == 'no':
            dialogs.user.PostMessageW(dialogs.user.GetDlgItem(box, IDNO), BM_CLICK, 0, 0)
        else:
            yes = dialogs.user.GetDlgItem(box, IDYES)
            dialogs.user.PostMessageW(yes, BM_CLICK, 0, 0)  # too early: a click meant for the app
            time.sleep(0.3)
            need(dialogs.user.IsWindow(box) and dialogs.user.IsWindowVisible(box), 'a click in the first second was a Yes')
            time.sleep(1.5)
            dialogs.user.PostMessageW(yes, BM_CLICK, 0, 0)
        need(dialogs.gone(box, 30), 'the question about the %s stayed open' % device)

    try:
        question('microphone', 'close')
        need(wait(lambda: said('dismissed') or not alive(), 60) and said('dismissed'), 'no answer after the question was closed')
        need(not kept.exists(), 'a closed question was kept')
        question('microphone', 'no')
        question('camera', 'yes')
        question('location', 'yes')
        need(wait(lambda: said('allowed') or not alive(), 60) and said('allowed'), 'no answer after Yes')
        need(kept.is_file() and kept.read_bytes() == b'microphone=denied\nlocation=allowed\ncamera=allowed\n', 'kept: %r' % (kept.read_bytes() if kept.is_file() else None))
        shown = ui.window(5)
        kept.write_bytes(b'microphone=denied\nlocation=allowed\ncamera=denied\n')  # as DeviceAccess.Set writes it
        need(wait(lambda: said('devices_end') or not alive(), 180) and said('devices_end'), 'the app did not see the camera taken back')
        need(not dialogs.of_process(proc.pid), 'a kept No was asked about again')
        report = record['report'] = pick.read_report(files / 'apps.txt')
        for check in DEVICE_CHECKS:
            need(report.get(check) == 'ok', '%s: %r' % (check, report.get(check)))
        if shown and alive():
            ui.close(shown)
        proc.wait(timeout=180)
        for reader in readers:
            reader.join(30)
        need(proc.returncode == 0, 'the devices run ended with %r' % proc.returncode)
        stderr = output.get('stderr', '')
        lines = record['lines'] = [l[l.index('ANDRODOS_DEVICE_ACCESS'):][:200].strip() for l in stderr.splitlines() if 'ANDRODOS_DEVICE_ACCESS' in l]
        need(lines == ['ANDRODOS_DEVICE_ACCESS device=%s question=%s' % row for row in
                       [('microphone', 'dismissed'), ('microphone', 'denied'), ('camera', 'allowed'), ('location', 'allowed')]], 'the engine asked: %r' % lines)
        need(SHOWN_NAME not in stderr, 'the app\'s name is in the engine\'s log')
    finally:
        for left in dialogs.of_process(proc.pid) if alive() else []:
            dialogs.user.PostMessageW(left, pick.WM_CLOSE, 0, 0)
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        (out / 'devices.stderr.log').write_text(output.get('stderr', ''), encoding='utf-8')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'angle', 'output']:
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
    user_files = Path(tempfile.mkdtemp(prefix='AndroDos user files '))
    target = user_files / SAVED_NAME
    root = Path(tempfile.gettempdir()) / 'AndroDos app patterns שלום'
    profile = 'AndroDos.App.' + APP_ID
    files = root / APP_ID / 'first/user/0' / APP_ID / 'files'
    failures = []
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture': row, 'failures': failures}
    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    def need(ok, what):
        if not ok:
            failures.append(what)
    def said(key):
        return pick.read_report(files / 'apps.txt').get(key)
    ui, dialogs = tests.ProductRunUser(), pick.Dialogs()
    proc = None
    shutil.rmtree(root, ignore_errors=True)
    tests.delete_app_profile(profile)
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['angle'] = app_run.stage_angle(Path(a.angle).resolve(), native / 'runtime')
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        save()
        started = time.time()
        proc, output, readers = start(engine, native / 'runtime', apk, framework, root)
        h = ui.window(420)
        require(h, 'no app window')
        result['window_seconds'] = round(time.time() - started, 1)
        # One desktop window, whatever the app shows: counted twenty times a second to the end. While one screen
        # replaces another its new window is shown just before the old one goes: more than one, for how long at most.
        counts, counting, more = {}, [True], [0.0]
        def count():
            since = None
            while counting[0]:
                now, number = time.time(), len(app_windows(dialogs))
                counts[number] = counts.get(number, 0) + 1
                since = (since or now) if number > 1 else None
                more[0] = max(more[0], now - since if since else 0)
                time.sleep(0.05)
        counter = threading.Thread(target=count, daemon=True)
        counter.start()
        alive = lambda: proc.poll() is None
        need(wait(lambda: said('through') or not alive(), 240) and said('through'), 'the see-through screen did not show')
        shown = ui.window(5)
        if shown:
            (out / 'through.bmp').write_bytes(ui.capture(shown))
        need(wait(lambda: said('second') or not alive(), 60) and said('second'), 'the second screen did not show')
        time.sleep(1)
        shown = ui.window(5)
        if shown and alive():
            ui.key(shown, VK_ESCAPE)
        need(wait(lambda: said('second_back') or not alive(), 60) and said('second_back'), 'Escape did not go back')
        need(wait(lambda: said('save_asked') or not alive(), 120) and said('save_asked'), 'the app did not ask to save')
        dialog = dialogs.wait(proc.pid, 60) if alive() else None
        need(dialog, 'no Save dialog of the run-app process')
        if dialog:
            result['save_dialog_title'] = dialogs.title(dialog)
            time.sleep(1.5)
            result['save_dialog_boxes'], result['save_typed'] = dialogs.save_as(dialog, target, 'apps.txt')
            need(result['save_typed'] == str(target), 'the name typed: %r' % result['save_typed'])
            need(dialogs.gone(dialog, 30), 'the Save dialog stayed open')
        question = None
        if wait(lambda: said('link') or not alive(), 60) and alive():
            question = dialogs.wait(proc.pid, 60)
        need(question, 'no question before the link')
        if question:
            result['link_question'] = message_text(dialogs, question)
            need('https://example.com/?q=%D7%A9%D7%9C%D7%95%D7%9D' in result['link_question'], 'the question does not show the address: %r' % result['link_question'])
            time.sleep(1)
            dialogs.press(question, IDNO)
            need(dialogs.gone(question, 30), 'the question stayed open')
        need(wait(lambda: said('end') == '1' or not alive(), 60) and said('end') == '1', 'the app did not finish its list')
        counting[0] = False
        counter.join(5)
        result['desktop_windows'] = counts
        result['second_window_seconds'] = round(more[0], 3)
        need(set(counts) <= {0, 1, 2} and counts.get(1), 'the app had more than two desktop windows, or none: %r' % counts)
        need(more[0] < 0.5, 'the app had a second desktop window for %.2f seconds: %r' % (more[0], counts))
        report = result['report'] = pick.read_report(files / 'apps.txt')
        for check in CHECKS:
            need(report.get(check) == 'ok', '%s: %r' % (check, report.get(check)))
        result['saved_files'] = [f.read_text(encoding='utf-8') for f in root.rglob('saved-files.txt')]  # the engine's own list
        need(target.is_file() and target.read_bytes() == SAVED_TEXT, 'the saved file: %r' % (target.read_bytes()[:80] if target.is_file() else None))
        mark = Path(str(target) + ':Zone.Identifier')
        try:
            result['mark'] = mark.read_text()
        except OSError as error:
            result['mark'] = str(error)
        need('ZoneId=3' in result['mark'], 'the saved file is not marked as downloaded: %r' % result['mark'])
        shown = ui.window(5)
        if shown:
            size = ui.size(shown)
            result['client'] = list(size)
            need(size[0] < size[1], 'the automatic window is not a phone\'s: %r' % (size,))
            (out / 'end.bmp').write_bytes(ui.capture(shown))
        # Closed and opened again at once: the second run waits for the first to end.
        shutil.copy(files / 'apps.txt', out / 'apps.txt')
        (files / 'textures').write_text('')
        if alive() and shown:
            ui.close(shown)
        second, second_output, second_readers = start(engine, native / 'runtime', apk, framework, root, 'warp')
        try:
            proc.wait(timeout=180)
            for reader in readers:
                reader.join(30)
            again = wait(lambda: app_windows(dialogs) or second.poll() is not None, 300)
            result['reopened'] = bool(again and second.poll() is None and app_windows(dialogs))
            wait(lambda: 'texture_canvas' in pick.read_report(files / 'apps.txt') and said('end') == '1' or second.poll() is not None, 120)
            textures = result['textures'] = pick.read_report(files / 'apps.txt')
            for check in ('texture_canvas', 'texture_gl'):
                need(textures.get(check) == 'ok', '%s: %r %r' % (check, textures.get(check), textures.get(check + '_thread')))
            shown = ui.window(5)
            if shown and second.poll() is None:
                image = ui.capture(shown, True)  # as the desktop composed it: the frames are a GPU swap chain's
                (out / 'textures.bmp').write_bytes(image)
                width, height = ui.size(shown)
                colours = result['texture_colours'] = [split.bmp_pixel(image, width // 2, height * part // 4) for part in (1, 3)]
                need(split.close_to(colours[0], (255, 0, 0), 8) and split.close_to(colours[1], (0, 255, 0), 8), 'the TextureViews show %r' % colours)
            else:
                need(False, 'the TextureViews have no window')
            (files / 'quit').write_text('')  # its Exit button: Process.killProcess(Process.myPid())
            wait(lambda: second.poll() is not None, 60)
        finally:
            if second.poll() is None:
                second.kill()
                second.wait()
            for reader in second_readers:
                reader.join(30)
            (out / 'second.stderr.log').write_text(second_output.get('stderr', ''), encoding='utf-8')
        need('ANDRODOS_APP_KILLED_ITSELF signal=9' in second_output.get('stderr', ''), 'the app did not end its own process')
        need(result['reopened'] and second.returncode == 0, 'run again at once: opened %r exit %r' % (result['reopened'], second.returncode))
        devices_run(engine, native / 'runtime', apk, framework, root, files, dialogs, ui, out, result, need)
        stderr = output.get('stderr', '')
        try:
            proof = json.loads(output.get('stdout', '') or 'null') or {}
        except ValueError:
            proof = {}
        result['exit'] = proc.returncode
        need(proc.returncode == 0 and proof.get('passed') is True and proof.get('appcontainer') == 1, 'run failed: exit %r' % proc.returncode)
        lines = [l[l.index('ANDRODOS_DESKTOP'):][:200] for l in stderr.splitlines() if 'ANDRODOS_DESKTOP' in l]
        result['desktop_lines'] = lines
        for line in ('ANDRODOS_DESKTOP request=save answer=chosen', 'ANDRODOS_DESKTOP request=link answer=declined'):
            need(line in lines, 'missing %r in %r' % (line, lines))
        need(SAVED_NAME not in stderr and 'example.com' not in '\n'.join(lines), 'a name or an address is in the engine\'s log')
        faults = [l[:200] for l in stderr.splitlines() if pick.FAULTS.search(l)][:5]
        need(not faults, 'faults in the log: %r' % faults)
        result['passed'] = not failures
    except Exception as error:
        failures.append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        if proc is not None:
            for left in dialogs.of_process(proc.pid) if proc.poll() is None else []:
                dialogs.user.PostMessageW(left, pick.WM_CLOSE, 0, 0)
            if proc.poll() is None:
                proc.kill()
                proc.wait()
            for reader in readers:
                reader.join(30)
            (out / 'stderr.log').write_text(output.get('stderr', ''), encoding='utf-8')
            (out / 'stdout.log').write_text(output.get('stdout', ''), encoding='utf-8')
            if files.joinpath('apps.txt').is_file() and not (out / 'apps.txt').exists():
                shutil.copy(files / 'apps.txt', out / 'apps.txt')
        for name in ['libEGL.dll', 'libGLESv2.dll']:  # the next gates run without them
            (native / 'runtime' / name).unlink(missing_ok=True)
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
        shutil.rmtree(system, ignore_errors=True)
        shutil.rmtree(user_files, ignore_errors=True)
        save()
    print(json.dumps({'passed': result['passed'], 'failures': failures}, ensure_ascii=False), flush=True)
    require(result['passed'], 'App patterns gate failed:\n' + '\n'.join(failures))


if __name__ == '__main__':
    main()
