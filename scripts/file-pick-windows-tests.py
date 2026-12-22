"""Files of the Windows user (art/framework/ACTIVITY-HOST.md, "Files of the
Windows user"): the file pick fixture (samples/art-picker, built in CI by
scripts/picker-fixture.py) asks for a document with ACTION_OPEN_DOCUMENT at
start; run by run-app inside its AppContainer, driven from outside as a user
does. The engine must show Windows' own Open dialog (a #32770 window of the
run-app process, outside the AppContainer).

Runs:
- picked: the user types the path of a file with a Hebrew name (random
  content, in this process's temporary folder, outside anything the app can
  reach) and presses Open. The app must get it as a document of
  com.android.externalstorage.documents with the file's name and size
  (OpenableColumns) and its exact bytes (SHA-256) through the
  ContentResolver; writing to it must be refused (a read-only copy) and the
  read grant persistable. The user's file must be unchanged, the engine's
  copy must be first/picked/1/<name> (beside its answer, result.txt, and
  nothing else), and the engine's log must name the
  pick (ANDRODOS_FILE_PICK ... status=picked) but never the file's name.
- cancelled: the user presses Cancel. The app's shared storage has nothing
  to pick, so the picker must close and the app must get RESULT_CANCELED.

Both runs must end with a clean close (the proof passed, AppContainer).
No log may show a heap corruption (0xC0000374) or an engine fault.
"""
import argparse, ctypes, hashlib, importlib.util, json, os, platform, re, shutil, subprocess, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('framework_windows_tests', ROOT / 'scripts/framework-windows-tests.py')
tests = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tests)
require, sha = tests.require, tests.sha

APP_ID = 'com.androdos.pickerfixture'
FAULTS = re.compile(r'c0000374|ANDRODOS_(ENGINE_FAULT|ART_CRASH|ENGINE_CRASH|APP_NATIVE_CRASH)', re.I)
PICKED_NAME = 'ספר בדיקה – AndroDos.bin'
IDOK, IDCANCEL, WM_COMMAND, WM_SETTEXT, WM_CLOSE, BM_CLICK = 1, 2, 0x111, 0x000C, 0x10, 0x00F5


class Dialogs:
    """Windows' Open dialog of one process, as a user's tools see it."""
    def __init__(self):
        from ctypes import wintypes
        self.w = wintypes
        self.user = ctypes.WinDLL('user32', use_last_error=True)
        self.proc_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        self.user.EnumWindows.argtypes = [self.proc_type, wintypes.LPARAM]
        self.user.EnumChildWindows.argtypes = [wintypes.HWND, self.proc_type, wintypes.LPARAM]
        self.user.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
        self.user.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
        self.user.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
        self.user.IsWindowVisible.argtypes = [wintypes.HWND]
        self.user.IsWindow.argtypes = [wintypes.HWND]
        self.user.GetDlgItem.restype = wintypes.HWND
        self.user.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
        self.user.GetDlgCtrlID.argtypes = [wintypes.HWND]
        self.user.SendMessageW.restype = ctypes.c_ssize_t
        self.user.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]
        self.user.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]

    def class_name(self, h):
        b = ctypes.create_unicode_buffer(256)
        self.user.GetClassNameW(h, b, 256)
        return b.value

    def title(self, h):
        b = ctypes.create_unicode_buffer(512)
        self.user.GetWindowTextW(h, b, 512)
        return b.value

    def of_process(self, pid):
        found = []
        def each(h, _):
            owner = self.w.DWORD()
            self.user.GetWindowThreadProcessId(h, ctypes.byref(owner))
            if owner.value == pid and self.user.IsWindowVisible(h) and self.class_name(h) == '#32770':
                found.append(h)
            return True
        self.user.EnumWindows(self.proc_type(each), 0)
        return found

    def wait(self, pid, timeout):
        end = time.time() + timeout
        while time.time() < end:
            found = self.of_process(pid)
            if found:
                return found[0]
            time.sleep(0.25)
        return None

    def file_name_box(self, dialog):
        """The File name edit box (in the ComboBoxEx32 with id 0x47C), else the first visible edit."""
        boxes = []
        def each(h, _):
            if self.class_name(h) == 'Edit' and self.user.IsWindowVisible(h):
                boxes.append(h)
            return True
        combo = self.user.GetDlgItem(dialog, 0x47C)
        if combo:
            self.user.EnumChildWindows(combo, self.proc_type(each), 0)
        if not boxes:
            self.user.EnumChildWindows(dialog, self.proc_type(each), 0)
        return boxes[0] if boxes else None

    def open_file(self, dialog, path):
        box = self.file_name_box(dialog)
        require(box, 'No file name box in the Open dialog')
        text = ctypes.create_unicode_buffer(str(path))
        self.user.SendMessageW(box, WM_SETTEXT, 0, ctypes.cast(text, ctypes.c_void_p))
        self.press(dialog, IDOK)

    def save_as(self, dialog, path, suggested):
        """Types the path over the suggested name, as a user does (the Save dialog keeps its own name for a text set at
        once), and presses Save. Returns the texts of the dialog's edit boxes, and what was in the one used at the end."""
        boxes = []
        def text_of(h):
            b = ctypes.create_unicode_buffer(1024)
            self.user.SendMessageW(h, 0x000D, 1024, ctypes.cast(b, ctypes.c_void_p))  # WM_GETTEXT
            return b.value
        def each(h, _):
            if self.class_name(h) == 'Edit' and self.user.IsWindowVisible(h):
                boxes.append((h, text_of(h)))
            return True
        self.user.EnumChildWindows(dialog, self.proc_type(each), 0)
        found = [h for h, text in boxes if Path(text).stem == Path(suggested).stem]
        require(found, 'No box with the suggested name in the Save dialog: %r' % [text for _, text in boxes])
        self.user.SendMessageW(found[0], 0x00B1, 0, ctypes.c_void_p(-1))  # EM_SETSEL, all of it
        for unit in str(path):
            self.user.SendMessageW(found[0], 0x0102, ord(unit), None)  # WM_CHAR
        time.sleep(0.5)
        typed = text_of(found[0])
        self.press(dialog, IDOK)
        return [text for _, text in boxes], typed

    def press(self, dialog, command):
        button = self.user.GetDlgItem(dialog, command)
        self.user.PostMessageW(dialog, WM_COMMAND, command, button or 0)

    def gone(self, dialog, timeout):
        end = time.time() + timeout
        while time.time() < end:
            if not self.user.IsWindow(dialog) or not self.user.IsWindowVisible(dialog):
                return True
            time.sleep(0.25)
        return False


def read_report(path):
    rows = {}
    if path.is_file():
        for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
            if '=' in line:
                key, value = line.split('=', 1)
                rows[key] = value
    return rows


def wait(condition, timeout, step=0.5):
    end = time.time() + timeout
    while time.time() < end:
        if condition():
            return True
        time.sleep(step)
    return condition()


def run(name, engine, runtime, apk, framework, out, ui, dialogs, source, failures):
    root = Path(tempfile.gettempdir()) / ('AndroDos file pick שלום ' + name)
    profile = 'AndroDos.App.' + APP_ID
    shutil.rmtree(root, ignore_errors=True)
    tests.delete_app_profile(profile)
    files = root / APP_ID / 'first/user/0' / APP_ID / 'files'
    picked_dir = root / APP_ID / 'first/picked'
    record = {'run': name}
    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    env = dict(os.environ)
    for variable in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST'):
        env.pop(variable, None)
    started = time.time()
    proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(apk), str(framework), sha(framework), str(root), APP_ID],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
    output = {}
    readers = [threading.Thread(target=lambda key, stream: output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
               for key, stream in [('stdout', proc.stdout), ('stderr', proc.stderr)]]
    for reader in readers:
        reader.start()
    dialog = None
    try:
        h = ui.window(420)
        require(h, name + ': no app window')
        record['window_seconds'] = round(time.time() - started, 1)
        need(wait(lambda: (files / 'started.txt').is_file(), 180), 'the app did not ask for a document (started.txt)')
        dialog = dialogs.wait(proc.pid, 120)
        need(dialog, 'no Open dialog of the run-app process')
        if dialog:
            record['dialog_seconds'] = round(time.time() - started, 1)
            record['dialog_title'] = dialogs.title(dialog)
            time.sleep(1)
            if name == 'picked':
                dialogs.open_file(dialog, source)
            else:
                dialogs.press(dialog, IDCANCEL)
            record['dialog_closed'] = dialogs.gone(dialog, 30)
            need(record['dialog_closed'], 'the Open dialog stayed open')
        record['done'] = wait(lambda: read_report(files / 'picked.txt').get('end') == '1' or proc.poll() is not None, 180)
        record['report'] = read_report(files / 'picked.txt')
        if name == 'picked':
            copies = sorted(p.relative_to(picked_dir).as_posix() for p in picked_dir.rglob('*') if p.is_file()) if picked_dir.is_dir() else []
            record['engine_copies'] = copies
            copy = picked_dir / '1' / PICKED_NAME
            record['engine_copy_sha256'] = sha(copy) if copy.is_file() else None
        time.sleep(1)
        shown = ui.window(5)
        if shown:
            (out / (name + '-window.bmp')).write_bytes(ui.capture(shown))
        if proc.poll() is None:
            ui.close(shown or h)
        proc.wait(timeout=180)
    except Exception as error:
        record['error'] = '%s: %s' % (type(error).__name__, error)
        failures.append('%s: %s' % (name, record['error']))
    finally:
        for left in dialogs.of_process(proc.pid) if proc.poll() is None else []:
            dialogs.user.PostMessageW(left, WM_CLOSE, 0, 0)
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
    record['exit'] = proc.returncode
    stderr = output.get('stderr', '')
    (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
    (out / (name + '.stdout.log')).write_text(output.get('stdout', ''), encoding='utf-8')
    try:
        proof = json.loads(output.get('stdout', '') or 'null') or {}
    except ValueError:
        proof = {}
    record['proof'] = {k: proof.get(k) for k in ('passed', 'app_ran_and_closed', 'appcontainer', 'profile')}
    lines = stderr.splitlines()
    record['file_pick_lines'] = [l[l.index('ANDRODOS_FILE_PICK'):][:200] for l in lines if 'ANDRODOS_FILE_PICK' in l]
    need(proc.returncode == 0 and proof.get('passed') is True and proof.get('app_ran_and_closed') is True,
         'run failed: exit %r proof %r' % (proc.returncode, record['proof']))
    need(proof.get('appcontainer') == 1 and proof.get('profile') == profile, 'isolation %r' % record['proof'])
    need(not any('ANDRODOS_FILE_PICK unavailable' in l for l in lines), 'file picking unavailable: %r' % record['file_pick_lines'])
    faults = [l[:200] for l in lines if FAULTS.search(l)][:5]
    need(not faults, 'faults in the log: %r' % faults)
    report = record.get('report') or {}
    if name == 'picked':
        data = source.read_bytes()
        need(report.get('status') == 'picked', 'the app got no document: %r' % report)
        need(report.get('authority') == 'com.android.externalstorage.documents' and 'windows%3A1%2F' in report.get('uri', ''),
             'unexpected document %r' % report.get('uri'))
        need(report.get('name_hex') == PICKED_NAME.encode('utf-8').hex(), 'the document\'s name %r' % report.get('name_hex'))
        need(report.get('size') == str(len(data)) and report.get('read') == str(len(data)), 'size %r read %r, expected %d' % (report.get('size'), report.get('read'), len(data)))
        need(report.get('sha256') == hashlib.sha256(data).hexdigest(), 'the app read other bytes than the file\'s')
        need(report.get('write') == 'refused', 'the app could write to the picked copy')
        need(report.get('persisted') == '1', 'the read grant could not be persisted')
        need(record.get('engine_copies') == ['1/' + PICKED_NAME, 'result.txt'], 'engine copies %r' % record.get('engine_copies'))
        need(record.get('engine_copy_sha256') == hashlib.sha256(data).hexdigest(), 'the engine\'s copy differs')
        need(any(' status=picked ' in l for l in record['file_pick_lines']), 'no picked line from the engine')
        need(PICKED_NAME not in stderr and PICKED_NAME not in output.get('stdout', ''), 'the file\'s name is in the engine\'s log')
    else:
        need(report.get('status') == 'cancelled', 'the app did not get RESULT_CANCELED: %r' % report)
        need(any(' status=cancelled ' in l for l in record['file_pick_lines']), 'no cancelled line from the engine')
    return record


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
    fixture = Path(a.resource_fixture).resolve()
    fixture_report = json.loads((fixture / 'report.json').read_text())
    font_apk = fixture / 'resource-fixture.apk'
    require(fixture_report['official_apk_v2_verified'] and fixture_report['apk']['sha256'] == sha(font_apk), 'Changed signed resource APK')
    picker_dir = fixture / 'picker'
    picker_report = json.loads((picker_dir / 'report.json').read_text())
    row = picker_report['apps']['picker']
    apk = picker_dir / row['file']
    require(picker_report['official_apk_v2_verified'] and row['package'] == APP_ID and sha(apk) == row['sha256'], 'Unverified file pick fixture')
    source_dir = ROOT / 'samples/art-picker'
    require(sorted(picker_report['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source_dir).as_posix(), 'sha256': sha(f)}
            for f in source_dir.rglob('*') if f.is_file()], key=lambda r: r['file']), 'Changed file pick fixture sources')
    system = native / 'runtime/system'
    # The user's file: outside the app's data, a Hebrew name, random bytes.
    user_files = Path(tempfile.mkdtemp(prefix='AndroDos user files '))
    source = user_files / PICKED_NAME
    source.write_bytes(os.urandom(300 * 1024 + 17))
    before = sha(source)
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture': row, 'source_bytes': source.stat().st_size, 'source_sha256': before, 'runs': [], 'failures': []}
    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    ui = tests.ProductRunUser()
    dialogs = Dialogs()
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        save()
        for name in ['picked', 'cancelled']:
            record = run(name, engine, native / 'runtime', apk, framework, out, ui, dialogs, source, result['failures'])
            result['runs'].append(record)
            save()
            print(json.dumps({'run': name, 'failures': [f for f in result['failures'] if f.startswith(name + ':')]}, ensure_ascii=False), flush=True)
        result['source_unchanged'] = source.is_file() and sha(source) == before
        if not result['source_unchanged']:
            result['failures'].append('the user\'s file changed')
        result['passed'] = not result['failures'] and len(result['runs']) == 2
    except Exception as error:
        result['failures'].append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        shutil.rmtree(system, ignore_errors=True)
        shutil.rmtree(user_files, ignore_errors=True)
        save()
    require(result['passed'], 'File pick gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
