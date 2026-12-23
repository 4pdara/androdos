"""Window identity, display density and system languages of a run-app app as
a Windows user sees them (art/framework/WINDOW-HOST.md, "Window identity,
density and languages"), with the split fixture's accepted set (samples/
art-split: an app with neither a launcher icon nor an activity label of its
own), driven from outside as a user does. The resource fixture's product run
(framework-windows-tests.py, require_fidelity) checks the same with a Hebrew
language list, an adaptive launcher icon and an activity label.

Every run requires:
- the window's title is the application's label (the activity has none),
  read with GetWindowText;
- WM_GETICON gives a big and a small icon (the system's default app icon:
  the app has none), read back as pixels;
- the window's AppUserModelID (the shell's property store, by which the
  taskbar groups buttons) is AndroDos.App.<app id>, the app's own;
- the engine's display density is 160 x DPI / 96 of the window's monitor.

Runs:
- windows-languages: no stated languages: the engine reads the Windows
  user's display languages inside the AppContainer; they must be the ones
  this process reads (GetUserPreferredUILanguages), mapped as Android does
  (the same rules as HostLocaleManager.fromWindows), with the first
  language's layout direction;
- stated-languages: a list stated for the run (ANDRODOS_UI_LANGUAGES), the
  forced Windows language list: Arabic first (right to left), a Windows
  pseudo-locale, a sort suffix and a repeat;
- dpi-change: while the app runs, the primary monitor's scale is raised one
  step with DisplayConfig, the calls Windows' display settings make (and the
  resolution raised first if the runner's display allows no other scale).
  When Windows applies it, the window must get WM_DPICHANGED, the engine
  must give the app the new density (160 x DPI / 96) as a configuration
  change, and the app, relaunched by it, must draw again with its density
  split's drawable at the new density; then the scale goes back and the app
  follows again. A runner whose display offers no other scale is recorded
  (dpi_change: not possible) and the density check above stands.
No log may show a heap corruption or an engine fault.
"""
import argparse, ctypes, importlib.util, json, os, platform, re, shutil, subprocess, tempfile, threading, time
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('framework_windows_tests', ROOT / 'scripts/framework-windows-tests.py')
tests = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tests)
require, sha = tests.require, tests.sha

APP_ID = 'com.androdos.splitfixture'
LABEL = 'AndroDos split fixture'
STATED = 'ar-SA;qps-ploc;de-DE_phoneb;ar-SA'
FAULTS = re.compile(r'c0000374|ANDRODOS_(ENGINE_FAULT|ART_CRASH|ENGINE_CRASH)', re.I)


class DisplayScale:
    """The primary display's scale, in the steps Windows' display settings
    offer (DisplayConfigGetDeviceInfo/SetDeviceInfo with the DPI scale
    requests, relative to the recommended scale), and its resolution."""
    def __init__(self):
        self.user = ctypes.WinDLL('user32', use_last_error=True)
        self.changed_mode = False

    def source(self):
        paths, modes = ctypes.c_uint32(0), ctypes.c_uint32(0)
        require(self.user.GetDisplayConfigBufferSizes(2, ctypes.byref(paths), ctypes.byref(modes)) == 0, 'GetDisplayConfigBufferSizes')
        path_data = ctypes.create_string_buffer(72 * max(1, paths.value))
        mode_data = ctypes.create_string_buffer(64 * max(1, modes.value))
        require(self.user.QueryDisplayConfig(2, ctypes.byref(paths), path_data, ctypes.byref(modes), mode_data, None) == 0, 'QueryDisplayConfig')
        require(paths.value >= 1, 'No active display path')
        return path_data.raw[:12]  # the first path's source: adapter LUID and source id

    def get(self):
        """{minimum, current, maximum} steps relative to the recommended scale."""
        packet = ctypes.create_string_buffer(32)
        ctypes.memmove(packet, (-3).to_bytes(4, 'little', signed=True) + (32).to_bytes(4, 'little') + self.source(), 20)
        require(self.user.DisplayConfigGetDeviceInfo(packet) == 0, 'DisplayConfigGetDeviceInfo (DPI scale)')
        lo, cur, hi = [int.from_bytes(packet.raw[20 + 4 * i:24 + 4 * i], 'little', signed=True) for i in range(3)]
        return {'min': lo, 'current': cur, 'max': hi}

    def set(self, relative):
        packet = ctypes.create_string_buffer(24)
        ctypes.memmove(packet, (-4).to_bytes(4, 'little', signed=True) + (24).to_bytes(4, 'little') + self.source() + relative.to_bytes(4, 'little', signed=True), 24)
        return self.user.DisplayConfigSetDeviceInfo(packet)

    def raise_resolution(self, room=None):
        """The largest mode of the primary display, or the smallest with that room
        (width, height), applied for this session only (not saved)."""
        class DEVMODEW(ctypes.Structure):
            _fields_ = [('name', ctypes.c_wchar * 32), ('spec', ctypes.c_ushort), ('driver', ctypes.c_ushort), ('size', ctypes.c_ushort),
                        ('extra', ctypes.c_ushort), ('fields', ctypes.c_uint32), ('x', ctypes.c_long), ('y', ctypes.c_long),
                        ('orientation', ctypes.c_uint32), ('fixed', ctypes.c_uint32), ('color', ctypes.c_short), ('duplex', ctypes.c_short),
                        ('yres', ctypes.c_short), ('tt', ctypes.c_short), ('collate', ctypes.c_short), ('form', ctypes.c_wchar * 32),
                        ('logpixels', ctypes.c_ushort), ('bits', ctypes.c_uint32), ('width', ctypes.c_uint32), ('height', ctypes.c_uint32),
                        ('flags', ctypes.c_uint32), ('frequency', ctypes.c_uint32), ('rest', ctypes.c_uint32 * 8)]
        best, i = None, 0
        while True:
            mode = DEVMODEW()
            mode.size = ctypes.sizeof(DEVMODEW)
            if not self.user.EnumDisplaySettingsW(None, i, ctypes.byref(mode)):
                break
            i += 1
            if mode.bits < 32 or room and (mode.width < room[0] or mode.height < room[1]):
                continue
            if best is None or (mode.width * mode.height < best.width * best.height if room else mode.width * mode.height > best.width * best.height):
                best = mode
        if best is None:
            return None
        best.fields = 0x80000 | 0x100000 | 0x40000  # DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL
        if self.user.ChangeDisplaySettingsExW(None, ctypes.byref(best), None, 0x2, None) != 0:  # CDS_TEST
            return None
        if self.user.ChangeDisplaySettingsExW(None, ctypes.byref(best), None, 0, None) != 0:
            return None
        self.changed_mode = True
        return [best.width, best.height]

    def restore_resolution(self):
        if self.changed_mode:
            self.user.ChangeDisplaySettingsExW(None, None, None, 0, None)
            self.changed_mode = False


def primary_dpi():
    user = ctypes.WinDLL('user32')
    user.MonitorFromPoint.restype = ctypes.c_void_p
    shcore = ctypes.WinDLL('shcore')
    x, y = ctypes.c_uint(0), ctypes.c_uint(0)
    shcore.GetDpiForMonitor(ctypes.c_void_p(user.MonitorFromPoint(wintypes.POINT(0, 0), 1)), 0, ctypes.byref(x), ctypes.byref(y))
    return x.value


class Engine:
    """One run-app process of the split fixture, its stderr read as it comes."""
    def __init__(self, engine, runtime, install, framework, root, languages):
        env = dict(os.environ)
        for variable in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST', 'ANDRODOS_UI_LANGUAGES'):
            env.pop(variable, None)
        if languages is not None:
            env['ANDRODOS_UI_LANGUAGES'] = languages
        self.lines, self.stdout = [], ''
        self.proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(install), str(framework), sha(framework), str(root), APP_ID],
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
        self.readers = [threading.Thread(target=self.read_errors, daemon=True), threading.Thread(target=self.read_output, daemon=True)]
        for reader in self.readers:
            reader.start()

    def read_errors(self):
        for line in self.proc.stderr:
            self.lines.append(line.rstrip('\n'))

    def read_output(self):
        self.stdout = self.proc.stdout.read()

    def wait_line(self, prefix, timeout, after=0):
        end = time.time() + timeout
        while time.time() < end:
            # (wherever in a line another thread's output left it)
            found = [l[l.index(prefix):] for l in self.lines[after:] if prefix in l]
            if found:
                return found
            time.sleep(0.25)
        return []

    def finish(self):
        if self.proc.poll() is None:
            self.proc.kill()
        self.proc.wait()
        for reader in self.readers:
            reader.join(30)
        return '\n'.join(self.lines)


def wait(condition, timeout, step=0.5):
    end = time.time() + timeout
    while time.time() < end:
        if condition():
            return True
        time.sleep(step)
    return condition()


def run(name, engine, runtime, install, framework, out, ui, languages, failures, dpi_change=False):
    root = Path(tempfile.gettempdir()) / ('AndroDos fidelity שלום ' + name)
    profile = 'AndroDos.App.' + APP_ID
    shutil.rmtree(root, ignore_errors=True)
    tests.delete_app_profile(profile)
    files = root / APP_ID / 'first/user/0' / APP_ID / 'files'
    record = {'run': name, 'languages': languages}
    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    app = Engine(engine, runtime, install, framework, root, languages)
    try:
        h = ui.window(420)
        require(h, name + ': no app window')
        need(wait(lambda: (files / 'done.txt').is_file(), 180), 'the app did not draw its report (done.txt)')
        identity = tests.window_identity(h)
        record['identity'] = {'title': identity['title'], 'app_user_model_id': identity['app_user_model_id'], 'monitor_dpi': identity['monitor_dpi'],
                              'icon_big': identity['icon_big'] and identity['icon_big']['size'], 'icon_small': identity['icon_small'] and identity['icon_small']['size']}
        need(identity['title'] == LABEL, 'window title %r, expected the application label %r' % (identity['title'], LABEL))
        need(identity['app_user_model_id'] == profile, 'AppUserModelID %r, expected %r' % (identity['app_user_model_id'], profile))
        for kind in ('big', 'small'):
            icon = identity['icon_' + kind]
            need(icon and icon['size'][0] >= 16 and len({p for p in icon['rgba']}) > 2, '%s icon %r' % (kind, icon and icon['size']))
        dpi = identity['monitor_dpi']
        record['split_before'] = tests_read(files / 'split.txt')
        if dpi_change:
            record['dpi_change'] = change_dpi(app, h, ui, files, dpi, need)
        if app.proc.poll() is None:
            ui.close(ui.window(5) or h)
        app.proc.wait(timeout=180)
    except Exception as error:
        record['error'] = '%s: %s' % (type(error).__name__, error)
        failures.append('%s: %s' % (name, record['error']))
    finally:
        stderr = app.finish()
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
    (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
    record['exit'] = app.proc.returncode
    try:
        record['proof'] = json.loads(app.stdout or 'null')
    except ValueError:
        record['proof'] = None
    proof = record['proof'] or {}
    need(record['exit'] == 0 and proof.get('passed') is True and proof.get('app_ran_and_closed') is True, 'run failed: exit %r proof %r' % (record['exit'], proof.get('passed')))
    need(proof.get('appcontainer') == 1 and proof.get('profile') == profile, 'isolation %r' % {k: proof.get(k) for k in ('appcontainer', 'profile')})
    faults = [l[:200] for l in stderr.splitlines() if FAULTS.search(l)][:5]
    need(not faults, 'faults in the log: %r' % faults)
    try:
        display = tests.engine_line(stderr, 'ANDRODOS_DISPLAY')
        locales = tests.engine_line(stderr, 'ANDRODOS_LOCALES')
    except RuntimeError as error:
        failures.append('%s: %s' % (name, error))
        return record
    record['display'], record['locales'] = display, locales
    dpi = (record.get('identity') or {}).get('monitor_dpi') or 0
    need(display.get('windows_dpi') == str(dpi) and display.get('density') == str(tests.android_density(dpi)),
         'engine display %r for the window\'s monitor at %d DPI (density %d)' % (display, dpi, tests.android_density(dpi)))
    if languages is None:
        windows = tests.windows_ui_languages()
        source = 'windows'
    else:
        windows = languages.split(';')
        source = 'controller'
    android = tests.android_locales(windows)
    record['expected_locales'] = {'source': source, 'windows': ';'.join(windows), 'android': ','.join(android), 'layout': tests.layout_of(android)}
    need(locales == record['expected_locales'], 'engine locales %r, expected %r' % (locales, record['expected_locales']))
    return record


def tests_read(path):
    rows = {}
    if path.is_file():
        for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
            if '=' in line:
                key, value = line.split('=', 1)
                rows[key] = value
    return rows


def change_dpi(app, h, ui, files, dpi, need):
    """One scale step up and back while the app runs (see the module text).
    What the runner's display refuses is recorded (possible: false); once
    Windows applied a new scale, every check is required."""
    scale = DisplayScale()
    result = {'start_dpi': dpi, 'possible': False}
    try:
        try:
            steps = scale.get()
            result['steps'] = steps
            if steps['max'] <= steps['current']:
                result['resolution'] = scale.raise_resolution()
                time.sleep(3)
                steps = scale.get()
                result['steps_after_resolution'] = steps
            if steps['max'] <= steps['current']:
                result['reason'] = 'the display offers no larger scale'
                return result
            mark = len(app.lines)
            (files / 'done.txt').unlink(missing_ok=True)
            result['restore_to'] = steps['current']
            result['set'] = scale.set(steps['current'] + 1)
            new = 0
            end = time.time() + 20
            while time.time() < end and new in (0, dpi):
                time.sleep(0.5)
                new = primary_dpi()
            result['new_dpi'] = new
            if new in (0, dpi):
                result['reason'] = 'Windows did not apply the scale (set=%r)' % result['set']
                return result
        except Exception as error:
            result['reason'] = 'the runner refused: %s: %s' % (type(error).__name__, error)
            return result
        result['possible'] = True
        moved = app.wait_line('ANDRODOS_WINDOW_DPI ', 30, mark)
        changed = app.wait_line('ANDRODOS_DISPLAY_CHANGED ', 30, mark)
        result['lines'] = moved + changed
        need(moved and moved[0].endswith('to=%d' % new), 'no WM_DPICHANGED for %d DPI: %r' % (new, moved))
        need(changed and ' density=%d ' % tests.android_density(new) in changed[0] + ' ', 'no density change to %d: %r' % (tests.android_density(new), changed))
        # The relaunched activity drew again: its density split's drawable at the new density.
        need(wait(lambda: (files / 'done.txt').is_file(), 120), 'the app did not draw again after the density change')
        after = tests_read(files / 'split.txt')
        result['drawable_size'] = after.get('drawable_size')
        side = (48 * tests.android_density(new) + 80) // 160
        need(after.get('drawable_size') in ('%dx%d' % (side, side), '%dx%d' % (side - 1, side - 1), '%dx%d' % (side + 1, side + 1)),
             'drawable %r at density %d, expected about %dx%d' % (after.get('drawable_size'), tests.android_density(new), side, side))
        need(app.proc.poll() is None and ui.window(5), 'the app did not keep running')
        mark = len(app.lines)
        result['restore'] = scale.set(steps['current'])
        back = app.wait_line('ANDRODOS_DISPLAY_CHANGED ', 30, mark)
        result['lines'] += back
        need(back and ' density=%d ' % tests.android_density(dpi) in back[0] + ' ', 'no density change back to %d: %r' % (tests.android_density(dpi), back))
        return result
    except Exception as error:
        result['error'] = '%s: %s' % (type(error).__name__, error)
        need(False, 'DPI change: %s' % result['error'])
        return result
    finally:
        try:
            if 'restore_to' in result and scale.get()['current'] != result['restore_to']:
                scale.set(result['restore_to'])
        except Exception:
            pass
        scale.restore_resolution()
        time.sleep(2)
        result['end_dpi'] = primary_dpi()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'output']:
        p.add_argument('--' + n, required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ['amd64', 'x86_64'], 'Actual Windows x64 required')
    # Per-monitor aware (v2), as the engine's windows: sizes and DPIs as they are.
    ctypes.WinDLL('user32').SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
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
    split_dir = fixture / 'split'
    split_report = json.loads((split_dir / 'report.json').read_text())
    require(split_report['official_apk_v2_verified'] and split_report['package'] == APP_ID, 'Unverified split fixture')
    for row in split_report['sets']['set']:
        require(sha(split_dir / 'set' / row['file']) == row['sha256'], 'Changed signed split fixture APK: ' + row['file'])
    system = native / 'runtime/system'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'windows_ui_languages': tests.windows_ui_languages(), 'primary_dpi': primary_dpi(), 'runs': [], 'failures': []}
    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    ui = tests.ProductRunUser()
    try:
        shutil.rmtree(system, ignore_errors=True)
        tests.stage_system_fonts(system, font_apk)
        tests.stage_system_bionic(system, Path(a.bionic).resolve())
        for name, languages, dpi_change in [('windows-languages', None, False), ('stated-languages', STATED, False), ('dpi-change', None, True)]:
            record = run(name, engine, native / 'runtime', split_dir / 'set', framework, out, ui, languages, result['failures'], dpi_change)
            result['runs'].append(record)
            save()
            print(json.dumps({'run': name, 'failures': [f for f in result['failures'] if f.startswith(name + ':')]}, ensure_ascii=False), flush=True)
        result['passed'] = not result['failures'] and len(result['runs']) == 3
    except Exception as error:
        result['failures'].append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        shutil.rmtree(system, ignore_errors=True)
        save()
    require(result['passed'], 'Window identity, density and languages gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
