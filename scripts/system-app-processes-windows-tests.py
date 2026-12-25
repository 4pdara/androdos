"""System apps in processes of their own, on Windows (art/framework/SYSTEM-APPS.md
"Processes of their own"): part of the system apps gate. The fixture
(samples/art-system-processes, built in CI by scripts/system-app-processes-fixture.py)
is delivered to the manager's own import as an owner would deliver Google's
packages, and what the manager installed is run by run-app, driven from outside
as a user does.

Accepted:
- the manager's import (src/AndroDos.Core GooglePackages, through
  tests/AndroDos.Tests --google-import) of the four pinned facts of every file;
- run 1: the client registers for push and gets its token and message as
  broadcasts, reads the provider, signs in on the authenticator's screen (its
  window belongs to the system app's process, in the system app's
  AppContainer, and is clicked here), gets a token made by the system app's
  native library, chooses the account in Android's own chooser (a screen of the
  accounts' process, so an app cannot choose for the user), asks for "the account" with a feature (the user
  chooses between two, and shows it one that it did not see), opens a screen that is not exported through its
  PendingIntent, and is told when the service's process ends and gets it again,
  and when the sign-in screen fails and takes the accounts' process with it;
- what must fail: see check_client;
- the data folder of each system user names that user's AppContainer in its ACL
  and never the app's; the hub ends by itself after the app;
- run 2, same data: the account is still there;
- run 3, opened again at once, while the system processes still have the app's
  APK mapped; run 4, the same with an APK signed by another key, which the push
  service must see as the new signer's. Runs 2 to 4 share one
  hub when each starts within its 30 seconds. Each is closed while the sign-in
  screen it opened is there: that screen closes with it, while its process
  runs on;
- a last run, where the push service stays without an app and may start one:
  messages sent to the client after it was closed start it without a window,
  by the launcher the manager would have named. After the first it ends by
  itself; the second shows a notification, so it stays until its user opens
  it, which shows its window. The hub runs all the time, ends when the manager
  says so, and system-start brings it and the push service back without an app;
- run 5, two apps at once, both with a sign-in screen open: the screen of the
  one that is closed goes, the other's stays until its app is closed.

Refused by the manager, with nothing kept: a changed file, a missing file, a
file signed by another key (its digest pinned, so only the signature is wrong).
Refused by the engine before the app starts: a changed file, a missing file.
Refused by the process that loads it: a package whose manifest names another
Android user than the engine's manifest does.
"""
import argparse, ctypes, importlib.util, json, os, platform, re, shutil, subprocess, sys, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), ROOT / 'scripts' / (name + '.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


tests, split = load('framework-windows-tests'), load('split-apk-windows-tests')
require, sha = tests.require, tests.sha
bmp_pixel, close_to, read_report, wait = split.bmp_pixel, split.close_to, split.read_report, split.wait

CLIENT = 'com.androdos.processclient'
SECOND = CLIENT + '2'
ACCOUNTS, SETTINGS, PUSH = 'com.androdos.accountfixture', 'com.androdos.settingsfixture', 'com.androdos.pushfixture'
SHARED = 'com.androdos.uid.fixture'
ACCOUNT, HIDDEN = 'someone@example.invalid', 'hidden@example.invalid'
CLIENT_TITLE, SIGN_IN_TITLE = 'AndroDos process client', 'AndroDos accounts fixture'
BUTTON = (255, 0, 255)
FAULTS = re.compile(r'c0000374|ANDRODOS_(ENGINE_FAULT|ART_CRASH|ENGINE_CRASH)', re.I)


def check_client(s, signer, need):
    """What the client wrote, every line of it. `s`: read_report's lists; `signer`: the client's certificate digest."""
    one = lambda key: (s.get(key) or [None])[-1]
    starts = lambda key, text: need((one(key) or '').startswith(text), '%s %r, expected %r...' % (key, one(key), text))
    equal = lambda key, value: need(one(key) == value, '%s %r, expected %r' % (key, one(key), value))
    need('error' not in s, 'the app reported errors: %r' % s.get('error'))
    uid, client_pid = (one('client') or '0 0').split(' ')
    need(10600 <= int(uid) <= 19999, 'the app\'s UID %r' % uid)
    # The provider, in a process of its own, sees the caller the hub stamped.
    row = re.fullmatch(r'answer:42;caller:%s;caller_uid:%s;pid:(\d+);uid:(\d+);' % (re.escape(CLIENT), uid), one('settings') or '')
    need(row, 'provider rows %r' % one('settings'))
    shared_pid, shared_uid = row.groups() if row else (None, None)
    need(shared_pid != client_pid and shared_uid != uid, 'the provider ran in the app\'s process')
    equal('settings_call', 'read:one:' + CLIENT)
    # File descriptors between the two processes: the provider's file, a pipe it writes while the app reads, and
    # what the app hands over (a file from where it had read to, a socket pair, memory with and without writing).
    equal('fd_read', 'written by the provider')
    starts('fd_write', 'SecurityException Permission Denial: writing')
    equal('fd_pipe', '1200000')
    equal('fd_pipe_closed', 'IOException')
    equal('fd_given', '456789|refused|answer to hello|100000 5 6|77|9 refused|true|by the provider')
    equal('fd_network', 'null')
    # Addresses given between packages: nothing before, the one address for reading only, nothing after it was taken back;
    # and one of theirs, which comes with their screen's result.
    equal('address', 'SecurityException|mine two|SecurityException|SecurityException|SecurityException')
    starts('address_theirs', 'SecurityException Permission Denial: opening provider com.androdos.settingsfixture.GivenProvider')
    equal('address_result', 'theirs one')
    # The accounts' package's code and native library in the app's process, as the app's user.
    equal('package_code', 'native-token:here:7:%s' % uid)
    # Code the provider's package unpacked into its own data for every app: read and run in the app's process, not changed; the rest of that data is not there.
    module = '/data/user/0/%s/app_chimera/m/00000001/module.apk' % SETTINGS
    equal('module', '%s|%s|true|module 7 %s' % (module, module, uid))
    starts('module_write', 'FileNotFoundException')
    equal('module_replace', 'false false true')
    starts('module_beside', 'FileNotFoundException')
    # What an app must not reach.
    starts('settings_write', 'SecurityException Permission Denial: writing')
    starts('settings_secret', 'SecurityException Permission Denial: opening provider com.androdos.settingsfixture.PrivateProvider')
    starts('hidden_bind', 'SecurityException Not allowed to bind to service')
    starts('hidden_activity', 'SecurityException Permission Denial: starting Intent')
    equal('send_permission', 'false')
    starts('account_forged', 'SecurityException uid %s cannot explicitly add accounts' % uid)
    # The push service: a process of its own, which knows the app by its package and certificate.
    who = '%s %s %s' % (CLIENT, uid, signer)
    equal('bind', 'true')
    equal('service_connected', PUSH + '/.PushService')
    push_pid, push_uid = one('service_pid'), one('service_uid')
    need(push_pid not in (None, client_pid, shared_pid) and push_uid not in (None, uid, shared_uid), 'the push service shares a process or a UID: %r %r' % (push_pid, push_uid))
    # A store of the system's, in its process: it may install, AndroDos asks its user, and it hears only the end.
    equal('store_install', 'true %s 0 INSTALL_SUCCEEDED com.example.one;' % PUSH)
    equal('register', 'ComponentInfo{%s/%s.PushService}' % (PUSH, PUSH))
    equal('push_registration', 'token for ' + who)
    equal('push_message', 'pushed from pid %s' % push_pid)
    need('plain_receiver' not in s, 'somebody sent the app\'s PendingIntent')
    # Accounts.
    equal('account_types', 'com.androdos.fixture %s true;' % ACCOUNTS)
    equal('accounts_before', '0')
    starts('account_foreign_screen', 'AuthenticatorException')
    # A sign-in in two steps: the app holds a name for the first one, and only a real one is finished, for the app that asks.
    equal('account_first_step', 'null null')
    equal('account_first_step_says', 'false')
    starts('account_forged_step', 'AuthenticatorException failed to decrypt session bundle')
    equal('account_second_step', 'steps:one:null:%s com.androdos.fixture' % CLIENT)
    equal('account_second_step_token', 'null')
    equal('account_added', ACCOUNT + ' com.androdos.fixture')
    starts('account_detail', 'added=true caller=%s ' % CLIENT)
    equal('accounts_after', '1 ' + ACCOUNT)
    starts('account_password', 'SecurityException')
    starts('account_data', 'SecurityException')
    starts('account_remove', 'SecurityException')
    # The native library's token names the caller and the UID it ran as; one BOOT_COMPLETED, not the app's.
    equal('token', 'native-token:%s:%s:%s:boots=1:pid=%s' % (ACCOUNT, uid, shared_uid, shared_pid))
    equal('resolution_creator', ACCOUNTS + ' true true')
    equal('resolution_result', '77 -1 given pid=%s' % shared_pid)
    # Android's own account chooser, confirmed by the driver.
    equal('choose_account', 'started')
    equal('account_chosen', '-1 %s com.androdos.fixture' % ACCOUNT)
    # One account of those with a feature, chosen by the user, and seen by the app from then on.
    equal('account_hidden', HIDDEN + ' com.androdos.fixture')
    equal('accounts_hidden', '1')
    for feature, chosen in (('hidden', HIDDEN), ('fixture', ACCOUNT)):
        equal('chosen_' + feature, chosen + ' com.androdos.fixture')
        equal('chosen_%s_token' % feature, 'true')
        equal('chosen_%s_visible' % feature, '2')
    # The service's process ends, and the platform starts it again.
    equal('service_disconnected', PUSH + '/.PushService')
    equal('service_connected_again', PUSH + '/.PushService')
    again = one('service_again_pid')
    need(again not in (None, push_pid, client_pid, shared_pid), 'the push service did not start again: %r' % again)
    for prefix in ('service_', 'service_again_'):
        equal(prefix + 'who', who)
        equal(prefix + 'uid', push_uid)
        equal(prefix + 'settings', 'answer:42;caller:%s;caller_uid:%s;pid:%s;uid:%s;' % (PUSH, push_uid, shared_pid, shared_uid))
        equal(prefix + 'hidden', '0')
    # A sign-in screen that fails ends the accounts' process: the app hears it, and the next process has the account.
    equal('account_screen_failed', 'AuthenticatorException disconnected')
    equal('accounts_after_failure', '2')
    return {'client': client_pid, 'shared': shared_pid, 'push': push_pid, 'push_again': again}


class Windows:
    """What Windows says about a process and a folder."""
    def __init__(self):
        from ctypes import wintypes as w
        self.w = w
        self.kernel, self.advapi = ctypes.WinDLL('kernel32', use_last_error=True), ctypes.WinDLL('advapi32', use_last_error=True)
        self.user, self.userenv = ctypes.WinDLL('user32', use_last_error=True), ctypes.WinDLL('userenv')
        self.kernel.OpenProcess.restype, self.kernel.OpenProcess.argtypes = w.HANDLE, [w.DWORD, w.BOOL, w.DWORD]
        self.kernel.CloseHandle.argtypes = [w.HANDLE]
        self.kernel.LocalFree.argtypes = [ctypes.c_void_p]
        self.advapi.OpenProcessToken.argtypes = [w.HANDLE, w.DWORD, ctypes.POINTER(w.HANDLE)]
        self.advapi.GetTokenInformation.argtypes = [w.HANDLE, ctypes.c_int, ctypes.c_void_p, w.DWORD, ctypes.POINTER(w.DWORD)]
        self.advapi.ConvertSidToStringSidW.argtypes = [ctypes.c_void_p, ctypes.POINTER(w.LPWSTR)]
        self.advapi.FreeSid.argtypes = [ctypes.c_void_p]
        self.advapi.GetNamedSecurityInfoW.argtypes = [w.LPCWSTR, ctypes.c_int, w.DWORD] + [ctypes.c_void_p] * 4 + [ctypes.POINTER(ctypes.c_void_p)]
        self.advapi.ConvertSecurityDescriptorToStringSecurityDescriptorW.argtypes = [ctypes.c_void_p, w.DWORD, w.DWORD, ctypes.POINTER(w.LPWSTR), ctypes.c_void_p]
        self.userenv.DeriveAppContainerSidFromAppContainerName.argtypes = [w.LPCWSTR, ctypes.POINTER(ctypes.c_void_p)]
        self.user.GetWindowThreadProcessId.argtypes = [w.HWND, ctypes.POINTER(w.DWORD)]
        self.user.FindWindowExW.restype, self.user.FindWindowExW.argtypes = w.HWND, [w.HWND, w.HWND, w.LPCWSTR, w.LPCWSTR]
        self.user.IsWindow.argtypes = [w.HWND]

    def sid_text(self, sid):
        text = self.w.LPWSTR()
        require(self.advapi.ConvertSidToStringSidW(sid, ctypes.byref(text)), 'ConvertSidToStringSid')
        value = text.value
        self.kernel.LocalFree(text)
        return value

    def profile_sid(self, name):
        sid = ctypes.c_void_p()
        require(self.userenv.DeriveAppContainerSidFromAppContainerName(name, ctypes.byref(sid)) == 0, 'DeriveAppContainerSid ' + name)
        value = self.sid_text(sid)
        self.advapi.FreeSid(sid)
        return value

    def container(self, pid):
        """The AppContainer SID of a running process, or None."""
        process = self.kernel.OpenProcess(0x1000, False, pid)
        require(process, 'OpenProcess %d: %d' % (pid, ctypes.get_last_error()))
        token = self.w.HANDLE()
        try:
            require(self.advapi.OpenProcessToken(process, 8, ctypes.byref(token)), 'OpenProcessToken: %d' % ctypes.get_last_error())
            buffer, size = ctypes.create_string_buffer(256), self.w.DWORD()
            require(self.advapi.GetTokenInformation(token, 31, buffer, len(buffer), ctypes.byref(size)), 'TokenAppContainerSid: %d' % ctypes.get_last_error())
            sid = ctypes.c_void_p.from_buffer(buffer).value
            return self.sid_text(sid) if sid else None
        finally:
            if token:
                self.kernel.CloseHandle(token)
            self.kernel.CloseHandle(process)

    def acl(self, path):
        descriptor, text = ctypes.c_void_p(), self.w.LPWSTR()
        require(self.advapi.GetNamedSecurityInfoW(str(path), 1, 4, None, None, None, None, ctypes.byref(descriptor)) == 0, 'GetNamedSecurityInfo')
        require(self.advapi.ConvertSecurityDescriptorToStringSecurityDescriptorW(descriptor, 1, 4, ctypes.byref(text), None), 'Security descriptor text')
        value = text.value
        self.kernel.LocalFree(text)
        self.kernel.LocalFree(descriptor)
        return value

    def window(self, title):
        h = self.user.FindWindowW('AndroDosWindow', title)
        return h if h and self.user.IsWindowVisible(h) else None

    def windows(self, title):
        """Every visible window with this title."""
        found, h = [], None
        while True:
            h = self.user.FindWindowExW(None, h, 'AndroDosWindow', title)
            if not h:
                return found
            if self.user.IsWindowVisible(h):
                found.append(h)

    def there(self, h):
        return bool(self.user.IsWindow(h))

    def window_pid(self, h):
        pid = self.w.DWORD()
        self.user.GetWindowThreadProcessId(h, ctypes.byref(pid))
        return pid.value


class Run:
    """One run-app process over DATA_ROOT `root`."""
    def __init__(self, name, engine, runtime, client, framework, root, folder, manifest_sha256, out, package=CLIENT, extra=()):
        self.name, self.root, self.out = name, root, out
        self.files = root / package / 'first/user/0' / package / 'files'
        for name in ('system.txt', 'done.txt'):  # of the run before
            (self.files / name).unlink(missing_ok=True)
        env = dict(os.environ)
        for variable in ('ANDRODOS_GPU', 'ANDRODOS_GPU_TEST'):
            env.pop(variable, None)
        self.started = time.time()
        self.proc = subprocess.Popen([str(engine), 'run-app', str(runtime), str(client), str(framework), sha(framework), str(root), package,
                                      '--system-apps', str(folder), manifest_sha256, *extra],
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding='utf-8', errors='replace', env=env)
        self.output = {}
        self.readers = [threading.Thread(target=lambda key, stream: self.output.__setitem__(key, stream.read()), args=(key, stream), daemon=True)
                        for key, stream in [('stdout', self.proc.stdout), ('stderr', self.proc.stderr)]]
        for reader in self.readers:
            reader.start()

    def report(self):
        return read_report(self.files / 'system.txt')

    def until(self, condition, timeout):
        return wait(lambda: condition() or self.proc.poll() is not None, timeout) and bool(condition())

    def end(self, record):
        if self.proc.poll() is None:
            self.proc.kill()
            self.proc.wait()
        for reader in self.readers:
            reader.join(30)  # the hub and the system processes must not hold these pipes
        record['streams_closed'] = not any(r.is_alive() for r in self.readers)
        record['exit'] = self.proc.returncode
        for key in ('stdout', 'stderr'):
            (self.out / ('%s.%s.log' % (self.name, key))).write_text(self.output.get(key, ''), encoding='utf-8')
        logs = self.root / '.system'
        for log in sorted(logs.rglob('*.log*')) if logs.is_dir() else []:
            if len(log.relative_to(logs).parts) <= 2:
                try:
                    shutil.copyfile(log, self.out / ('%s.%s' % (self.name, '-'.join(log.relative_to(logs).parts))))
                except OSError as error:
                    record.setdefault('log_errors', []).append(str(error))
        lines = self.output.get('stderr', '').splitlines()
        try:
            record['proof'] = json.loads(self.output.get('stdout', '') or 'null')
        except ValueError:
            record['proof'] = None
        pick = lambda prefix: [l for l in lines if l.startswith(prefix)]
        record['staged'] = pick('ANDRODOS_SYSTEM_APPS_STAGED ')
        record['host'] = pick('ANDRODOS_SYSTEM_HOST ')
        record['installed'] = pick('ANDRODOS_SYSTEM_PACKAGE_INSTALLED ')
        record['package_refused'] = pick('ANDRODOS_SYSTEM_PACKAGE_REFUSED ')
        record['engine_message'] = [l for l in lines if 'system apps' in l.lower() and not l.startswith('ANDRODOS_')][:5]
        record['faults'] = ['%s: %s' % (path.name, line[:200]) for path in self.out.glob(self.name + '.*') for line in
                            path.read_text(encoding='utf-8', errors='replace').splitlines() if FAULTS.search(line)][:5]


def hub_log(root):
    log = root / '.system/hub.log'
    try:
        return log.read_text(encoding='utf-8', errors='replace').splitlines()
    except OSError:
        return []


def accepted_run(ui, windows, run, record, need, signer):
    """Run 1, up to its close."""
    need(run.until(lambda: windows.window(CLIENT_TITLE), 420), 'no app window')
    record['window_seconds'] = round(time.time() - run.started, 1)
    need(run.until(lambda: windows.window(SIGN_IN_TITLE), 300), 'no sign-in window')
    h = windows.window(SIGN_IN_TITLE)
    if not h:
        record['system'] = run.report()
        return
    def drawn():
        width, height = ui.size(h)
        return close_to(bmp_pixel(ui.capture(h), width // 4, height * 3 // 4), BUTTON, 8)
    need(run.until(drawn, 60), 'the sign-in button is not in its window')
    (run.out / (run.name + '-sign-in.bmp')).write_bytes(ui.capture(h))
    # Whose window, in which AppContainer.
    pid, client = windows.window_pid(h), windows.window_pid(windows.window(CLIENT_TITLE))
    record['containers'] = {'sign_in_pid': pid, 'sign_in': windows.container(pid), 'client_pid': client, 'client': windows.container(client)}
    width, height = ui.size(h)
    ui.click(h, width // 4, height * 3 // 4)
    # Android's account chooser, in the process that holds the accounts and never in the app's; the account is marked.
    choosers = lambda: [w for w in windows.windows(None) if w != h and windows.window_pid(w) == pid] if 'choose_account' in run.report() else []
    need(run.until(choosers, 240), 'no account chooser of the system app\'s process')
    chooser = (choosers() or [None])[0]
    if chooser:
        time.sleep(5)
        (run.out / (run.name + '-choose-account.bmp')).write_bytes(ui.capture(chooser))
        # Its OK button is the outer one of the two at the bottom: at the right edge from left to right, at the
        # left edge from right to left (nothing is at the other edge then, and Cancel is at neither).
        width, height = ui.size(chooser)
        button = None
        for x, up in [(x, up) for x in (width - 40, 40) for up in range(16, 112, 16)]:
            if not windows.there(chooser) or 'account_chosen' in run.report():
                break
            ui.click(chooser, x, height - up)
            button = (x, up)
            time.sleep(0.7)
        # "The account" with a feature: the first row is the account that the app does not see yet, and then the older of two.
        record['choosers'] = {}
        for feature in ('hidden', 'fixture'):
            picked = lambda: 'chosen_' + feature in run.report()
            later = lambda: [w for w in windows.windows(None) if w not in (h, chooser) and windows.window_pid(w) == pid] if 'choose_' + feature in run.report() else []
            need(run.until(lambda: later() or picked(), 120) and not picked(), 'no chooser for the feature %s: %r' % (feature, run.report().get('chosen_' + feature)))
            screen = (later() or [None])[0]
            if not screen or not button:
                break
            time.sleep(5)
            (run.out / ('%s-choose-%s.bmp' % (run.name, feature))).write_bytes(ui.capture(screen))
            width, height = ui.size(screen)
            for y in range(40, height - 120, 24):  # nothing is marked: OK does nothing until a row is
                if not windows.there(screen) or picked():
                    break
                ui.click(screen, width // 2, y)
                time.sleep(0.4)
                ui.click(screen, button[0], height - button[1])
                time.sleep(0.7)
                record['choosers'][feature] = y
            need(run.until(picked, 60), 'nothing was chosen for the feature ' + feature)
            chooser = screen
    record['done'] = run.until(lambda: (run.files / 'done.txt').is_file(), 240)
    record['system'] = run.report()
    need(record['done'], 'the client did not finish its report')
    pids = check_client(record['system'], signer, need)
    need(str(pid) == pids['shared'] and str(client) == pids['client'], 'the sign-in window is not the system app\'s: %r %r' % (record['containers'], pids))
    apps, shared = windows.profile_sid('AndroDos.App.' + CLIENT), windows.profile_sid('AndroDos.System.' + SHARED)
    push = windows.profile_sid('AndroDos.System.' + PUSH)
    need(len({apps, shared, push}) == 3 and record['containers']['client'] == apps and record['containers']['sign_in'] == shared,
         'AppContainers %r, expected %r and %r' % (record['containers'], shared, apps))
    record['push_container'] = windows.container(int(pids['push_again'])) if pids['push_again'] else None
    need(record['push_container'] == push, 'the push service\'s AppContainer %r, expected %r' % (record['push_container'], push))
    # No one else's SID on a system user's data; ALL APPLICATION PACKAGES (S-1-15-2-1, "AC") neither.
    record['acl'] = {}
    for user, own in ((SHARED, shared), (PUSH, push)):
        folder = run.root / '.system' / user / 'first'
        for path in [folder, folder / 'user/0'] + ([folder / 'system/androdos-accounts.json'] if user == SHARED else []):
            text = windows.acl(path)
            record['acl'][path.relative_to(run.root).as_posix()] = text
            granted = set(re.findall(r'S-1-15-[0-9-]+', text)) | ({'AC'} if ';AC)' in text else set())
            need(granted == {own}, 'ACL of %s: %s' % (path.relative_to(run.root).as_posix(), text))
    text = windows.acl(run.root / CLIENT / 'first')
    need(apps in text and shared not in text and push not in text, 'ACL of the app\'s data: ' + text)


def logged(root, prefix):
    """How many lines with this prefix the accounts' process that runs now wrote."""
    try:
        return (root / '.system' / SHARED / 'process.log').read_text(encoding='utf-8', errors='replace').count(prefix)
    except OSError:
        return 0


def ended_requests(root):
    """How many account requests ended with the app that made them."""
    return logged(root, 'ANDRODOS_ACCOUNT_REQUEST_ENDED ')


def closed_screens(root):
    """How many times the screens of an app that ended were closed with it."""
    return logged(root, 'ANDRODOS_TASK_CLOSED ')


def screen_closes(windows, h, requests, run, record, need):
    """The screen a closed app had opened in a system app's process: gone with it, as is its account request, and not
    because that process ended. `requests`: ended_requests before the app was closed."""
    closed = time.time()
    gone = wait(lambda: not windows.there(h), 10)
    record['screen_closed_seconds'] = round(time.time() - closed, 2) if gone else None
    need(gone, 'the closed app\'s sign-in screen is left')
    need(wait(lambda: ended_requests(run.root) == requests + 1, 10), 'account requests that ended: %d, expected %d' % (ended_requests(run.root), requests + 1))
    log = hub_log(run.root)
    need(not any(l.startswith('ANDRODOS_HUB ended') for l in log), 'the hub had ended: %r' % log[-5:])


WAKE = '''import json, subprocess, sys, time
from pathlib import Path
config = json.loads(Path(sys.argv[1]).read_text(encoding='utf-8'))
out = Path(config['out'])
number = len(list(out.glob('woken-*.start.json'))) + 1
command = config['command'] + [sys.argv[2]] + config['options'] + ['--start-hidden']
(out / ('woken-%d.start.json' % number)).write_text(json.dumps({'command': command, 'at': time.time()}), encoding='utf-8')
with open(out / ('woken-%d.stdout.log' % number), 'wb') as o, open(out / ('woken-%d.stderr.log' % number), 'wb') as e:
    code = subprocess.run(command, stdout=o, stderr=e).returncode
(out / ('woken-%d.exit.json' % number)).write_text(json.dumps({'exit': code, 'at': time.time()}), encoding='utf-8')
'''


class Events:
    """The events of an app's engine, or of the hub, by its folder (AppBackground.EventName in AndroDos.Core)."""
    def __init__(self, windows, folder):
        self.kernel, data, value = windows.kernel, str(folder).encode('utf-16-le'), 14695981039346656037
        self.kernel.OpenEventW.restype = windows.w.HANDLE
        self.kernel.OpenEventW.argtypes = [windows.w.DWORD, windows.w.BOOL, windows.w.LPCWSTR]
        self.kernel.WaitForSingleObject.argtypes = [windows.w.HANDLE, windows.w.DWORD]
        self.kernel.SetEvent.argtypes = [windows.w.HANDLE]
        for i in range(0, len(data), 2):
            unit = int.from_bytes(data[i:i + 2], 'little')
            value = ((value ^ (unit + 32 if 65 <= unit <= 90 else unit)) * 1099511628211) & 0xffffffffffffffff
        self.name = 'Local\\AndroDos.App.%d.' % value

    def use(self, name, act=False):
        """None: there is no such event, so nothing of the sort runs. Else whether it is set, or was set here."""
        handle = self.kernel.OpenEventW(0x100002, False, self.name + name)
        if not handle:
            return None
        try:
            return bool(self.kernel.SetEvent(handle)) if act else self.kernel.WaitForSingleObject(handle, 0) == 0
        finally:
            self.kernel.CloseHandle(handle)


def closed_app_run(ui, windows, start, engine_command, root, folder, out, record, need):
    """A message pushed to an app that does not run starts it (SYSTEM-APPS.md "Apps that wake others")."""
    stays = out / 'stays'
    shutil.copytree(folder, stays)
    manifest = stays / 'system-apps.sha256'
    text = manifest.read_text(encoding='ascii')
    require(text.count(' persistent\n') == 1, 'One persistent package expected')
    manifest.write_text(text.replace(' persistent\n', ' stays\n'), encoding='ascii', newline='\n')
    digest = sha(manifest)
    (root / '.system').mkdir(parents=True)
    script, config = out / 'wake.py', out / 'wake.json'
    script.write_text(WAKE, encoding='utf-8')
    command = engine_command(CLIENT)
    config.write_text(json.dumps({'out': str(out), 'command': command, 'options': ['--system-apps', str(stays), digest]}), encoding='utf-8')
    (root / '.system/launcher.txt').write_bytes(('androdos-launcher 1\n%s\n%s\n%s\n' % (sys.executable, script, config)).encode('utf-8'))
    app, hub = Events(windows, root / CLIENT), Events(windows, root / '.system')
    woken = lambda: (root / CLIENT / 'first/user/0' / CLIENT / 'files/woken.txt')
    lines = lambda: woken().read_text(encoding='utf-8').splitlines() if woken().is_file() else []
    ended = lambda number: (out / ('woken-%d.exit.json' % number)).is_file()
    record['opened'] = []
    for name in ('push-closed-first', 'push-closed-registers'):
        run, part = start(name, stays, digest), {}
        try:
            need(run.until(lambda: 'push_message' in run.report(), 420), name + ': no message while it runs')
            close_client(ui, windows, run, part, need)
        finally:
            run.end(part)
            record['opened'].append(part)
        need(part['exit'] == 0 and not part['faults'], '%s: exit %r, faults %r' % (name, part['exit'], part['faults']))
        if name == 'push-closed-first':
            (root / CLIENT / 'notifications.txt').write_bytes(b'notifications=allowed\n')
            (run.files / 'later.txt').write_text('quiet:75 notify:300')
            time.sleep(40)  # longer than a hub that does not stay
            need(not any(l.startswith('ANDRODOS_HUB ended') for l in hub_log(root)) and hub.use('close') is False, 'the hub ended with its last app')
    registered = time.time()
    need(app.use('open') is None and not lines(), 'the app runs, or was sent something before: %r' % lines())
    # The first message: the app comes without a window, gets it, and goes.
    need(wait(lambda: len(lines()) == 1, 200), 'the closed app was not started: %r' % hub_log(root)[-8:])
    record['woken_after_seconds'] = round(time.time() - registered, 1)
    time.sleep(5)
    record['first'] = {'line': lines()[:1], 'hidden': app.use('hidden'), 'windows': len(windows.windows(CLIENT_TITLE))}
    need(re.fullmatch(r'quiet=\d+ activity=false', (lines() or [''])[0]) and record['first']['hidden'] is True and not record['first']['windows'],
         'the woken app: %r' % record['first'])
    need(wait(lambda: ended(1), 150), 'the woken app did not end by itself')
    record['first']['ran_seconds'] = round(json.loads((out / 'woken-1.exit.json').read_text())['at'] - json.loads((out / 'woken-1.start.json').read_text())['at'], 1) if ended(1) else None
    # The second: its notification is there, so the app is, until its user opens it.
    need(wait(lambda: len(lines()) == 2, 330), 'the closed app was not started again: %r' % hub_log(root)[-8:])
    time.sleep(80)
    record['second'] = {'line': lines()[1:], 'hidden': app.use('hidden'), 'windows': len(windows.windows(CLIENT_TITLE)), 'ended': ended(2)}
    need(re.fullmatch(r'notify=\d+ activity=false', (lines()[1:] or [''])[0]) and record['second']['hidden'] is True and not record['second']['windows']
         and not ended(2), 'the app with a notification: %r' % record['second'])
    need(app.use('open', True), 'the woken app cannot be opened')
    need(wait(lambda: windows.window(CLIENT_TITLE), 60), 'the woken app shows no window when it is opened')
    h = windows.window(CLIENT_TITLE)
    if h:
        time.sleep(3)
        (out / 'push-closed-opened.bmp').write_bytes(ui.capture(h))
        need(app.use('hidden') is False, 'the opened app is still in the background')
        ui.close(h)
    need(wait(lambda: ended(2), 120), 'the opened app did not close')
    record['woken'] = [json.loads(p.read_text())['exit'] for p in sorted(out.glob('woken-*.exit.json'))]
    need(record['woken'] == [0, 0], 'the woken runs ended with %r' % record['woken'])
    log = hub_log(root)
    record['hub'] = [l for l in log if ' wake ' in l]
    need(len(record['hub']) == 2 and all(l.endswith(' started') for l in record['hub']), 'the hub: %r' % record['hub'])
    # The manager ends the hub, and starts it without an app, as after Windows started.
    end = lambda: hub.use('close', True) and wait(lambda: any(l.startswith('ANDRODOS_HUB ended') for l in hub_log(root)), 40)
    need(end(), 'the hub does not end: %r' % hub_log(root)[-5:])
    started = subprocess.run([command[0], 'system-start', *command[2:3], *command[4:7], str(stays), digest], capture_output=True, text=True, timeout=60)
    need(started.returncode == 0, 'system-start: %r %s' % (started.returncode, started.stderr[-400:]))
    need(wait(lambda: any(l.startswith('ANDRODOS_HUB connected system ') for l in hub_log(root)), 180), 'the push service does not run without an app: %r' % hub_log(root)[-5:])
    record['hub_alone'] = hub_log(root)
    need(end(), 'the hub that runs alone does not end: %r' % hub_log(root)[-5:])
    record['faults'] = ['%s: %s' % (p.name, l[:200]) for p in out.glob('woken-*.log') for l in p.read_text(encoding='utf-8', errors='replace').splitlines() if FAULTS.search(l)][:5]
    need(not record['faults'], 'faults in a log: %r' % record['faults'])


def close_client(ui, windows, run, record, need, h=None):
    h = h or windows.window(CLIENT_TITLE)
    if h and run.proc.poll() is None:
        ui.close(h)
    try:
        run.proc.wait(timeout=180)
    except subprocess.TimeoutExpired:
        need(False, 'the app did not close')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'manager-tests', 'output']:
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
    resources = Path(a.resource_fixture).resolve()
    resource_report = json.loads((resources / 'report.json').read_text())
    font_apk = resources / 'resource-fixture.apk'
    require(resource_report['official_apk_v2_verified'] and resource_report['apk']['sha256'] == sha(font_apk), 'Changed signed resource APK')
    fixture = resources / 'system-app-processes'
    report = json.loads((fixture / 'report.json').read_text())
    source = ROOT / 'samples/art-system-processes'
    require(report['official_apk_v2_verified'] and report['client_package'] == CLIENT, 'Unverified fixture')
    require(sorted(report['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)} for f in source.rglob('*') if f.is_file()], key=lambda r: r['file']),
            'Changed fixture sources')
    client = fixture / report['client']['file']
    require(sha(client) == report['client']['sha256'] and sha(fixture / 'set/system-apps.sha256') == report['manifest_sha256'], 'Changed fixture')
    signer = report['certificate_sha256']['client']
    other_client, other_signer = fixture / report['client_other']['file'], report['other_certificate_sha256']
    require(sha(other_client) == report['client_other']['sha256'] and other_signer != signer, 'Changed fixture')
    second_client = fixture / report['client_second']['file']
    require(sha(second_client) == report['client_second']['sha256'] and report['client_second']['package'] == SECOND, 'Changed fixture')
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture': {k: report[k] for k in ('manifest_sha256', 'client', 'certificate_sha256', 'negative')}, 'imports': [], 'runs': [], 'failures': []}

    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    def needs(name):
        def need(ok, what):
            if not ok:
                result['failures'].append('%s: %s' % (name, what))
        return need
    def done(name):
        save()
        print(json.dumps({'run': name, 'failures': [f for f in result['failures'] if f.startswith(name + ':')]}, ensure_ascii=False), flush=True)

    root = Path(tempfile.gettempdir()) / 'AndroDos system processes שלום'
    managers = Path(tempfile.gettempdir()) / 'AndroDos manager שלום'  # outside the checkout: the import refuses to write into one
    shutil.rmtree(managers, ignore_errors=True)
    profiles = ['AndroDos.App.' + CLIENT, 'AndroDos.App.' + SECOND] + ['AndroDos.System.' + n for n in (SHARED, PUSH, SETTINGS)]
    system = native / 'runtime/system'

    def fresh():
        """No hub, no data, no profile of an earlier run."""
        wait(lambda: not hub_log(root) or any(l.startswith('ANDRODOS_HUB ended') for l in hub_log(root)), 60)
        def writable(remove, path, error):
            # An app may make its files read-only (the unpacked module): as the program's own FileTree.Delete.
            try:
                os.chmod(path, 0o700)
                remove(path)
            except OSError:
                pass  # still in use: tried again
        require(wait(lambda: not (shutil.rmtree(root, onerror=writable) or root.exists()), 30), 'data of an earlier run is left: %r' % [str(p) for p in root.rglob('*')][:20])
        for profile in profiles:
            tests.delete_app_profile(profile)

    def deliver(name, lock, delivered, expected):
        """The manager's import: accepted, or refused for `expected` (reason, file)."""
        need = needs(name)
        home = managers / name
        done_process = subprocess.run(['dotnet', str(Path(a.manager_tests).resolve() / 'AndroDos.Tests.dll'), '--google-import', str(lock), str(delivered), str(home)],
                                      capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=300)
        try:
            answer = json.loads(done_process.stdout)
        except ValueError:
            answer = {}
        result['imports'].append({'import': name, 'exit': done_process.returncode, 'answer': answer, 'stderr': done_process.stderr[-2000:]})
        if expected is None:
            need(done_process.returncode == 0 and answer.get('Installed') is True, 'not installed: %r %s' % (answer, done_process.stderr[-500:]))
        else:
            need(done_process.returncode == 3 and answer.get('Installed') is False and answer.get('Kept') is False
                 and (answer.get('Refused'), answer.get('Files')) == (expected[0], [expected[1]]) and expected[1] in answer.get('Text', ''),
                 'expected the refusal %r, got %r %s' % (expected, answer, done_process.stderr[-500:]))
        done(name)
        return answer

    ui, windows = tests.ProductRunUser(), Windows()
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        delivery = fixture / 'delivery'
        lock = delivery / 'lock.json'
        installed = deliver('import', lock, delivery, None)
        altered = out / 'altered'
        shutil.copytree(delivery, altered)
        data = bytearray((altered / 'push.apk').read_bytes())
        data[len(data) // 2] ^= 1
        (altered / 'push.apk').write_bytes(data)
        deliver('import-changed', lock, altered, ('Changed', 'push.apk'))
        (altered / 'push.apk').unlink()
        deliver('import-missing', lock, altered, ('Missing', 'push.apk'))
        deliver('import-signer', fixture / 'delivery-signer/lock.json', fixture / 'delivery-signer', ('Signer', 'push.apk'))
        shutil.rmtree(altered)
        require(installed.get('Folder'), 'The manager installed nothing to run')
        folder, digest = Path(installed['Folder']), installed['ManifestSha256']

        def start(name, folder, digest, apk=client, package=CLIENT):
            return Run(name, engine, native / 'runtime', apk, framework, root, folder, digest, out, package)

        # Run 1: everything. Run 2: the account is still there. Runs 3 and 4: while the hub of run 2 lives.
        fresh()
        # AndroDos's part for a store of the system's, as the program writes it (AppInstalls.WriteSystemLauncher); scripts/install-answer.py stands for the program.
        store = root / '.system' / PUSH
        store.mkdir(parents=True)
        (store / 'installer.txt').write_bytes('\n'.join(['androdos-launcher 1', sys.executable, str(ROOT / 'scripts/install-answer.py'), '--root', str(root),
                                                         '--install-from', 'system:' + PUSH, '']).encode())
        for name in ('processes', 'processes-again', 'processes-reopened', 'processes-other-signer'):
            need, record = needs(name), {'run': name}
            result['runs'].append(record)
            other = name == 'processes-other-signer'
            run = start(name, folder, digest, other_client if other else client)
            try:
                if name == 'processes':
                    accepted_run(ui, windows, run, record, need, signer)
                    seen = store / 'installs-seen.txt'
                    record['store'] = [json.loads(l) for l in seen.read_text(encoding='utf-8').splitlines()] if seen.is_file() else []
                    need(record['store'] == [{'number': '1', 'option': '--install-from', 'files': {'1.apk': "an app of the system's store"}, 'changed': False}], 'what AndroDos was given: %r' % record['store'])
                else:
                    need(run.until(lambda: 'accounts_before' in run.report(), 420), 'no accounts')
                    record['system'] = run.report()
                    who = (record['system'].get('service_who') or [''])[-1].split(' ')
                    need(who[0] == CLIENT and who[-1] == (other_signer if other else signer), 'the push service saw %r' % who)
                    need(other or record['system'].get('accounts_before') == ['2'], 'the account is gone: %r' % record['system'].get('accounts_before'))
                    need(run.until(lambda: windows.window(SIGN_IN_TITLE), 120), 'no sign-in window')
                screen, requests = windows.window(SIGN_IN_TITLE), ended_requests(root)
                close_client(ui, windows, run, record, need)
                if name != 'processes':
                    screen_closes(windows, screen, requests, run, record, need)
                if name in ('processes', 'processes-other-signer'):  # the others leave theirs to the next run
                    closed = time.time()
                    record['hub_ended'] = wait(lambda: any(l.startswith('ANDRODOS_HUB ended') for l in hub_log(root)), 90)
                    record['hub_seconds'] = round(time.time() - closed, 1)
                    need(record['hub_ended'], 'the hub still runs: %r' % hub_log(root)[-5:])
                    # 3 when each start came within the hub's 30 seconds.
                    record['apps_joined_hub'] = sum(l.startswith('ANDRODOS_HUB connected app ') for l in hub_log(root))
                need(not windows.window(SIGN_IN_TITLE), 'a system app\'s window is left')
            except Exception as error:
                need(False, '%s: %s' % (type(error).__name__, error))
            finally:
                run.end(record)
            proof = record.get('proof') or {}
            need(record['exit'] == 0 and proof.get('passed') is True and proof.get('app_ran_and_closed') is True and proof.get('appcontainer') == 1,
                 'the app did not run and close cleanly: exit %r' % record['exit'])
            need(proof.get('system_processes') == 2 and proof.get('system_app_files') == 4, 'system processes and files %r %r' % (proof.get('system_processes'), proof.get('system_app_files')))
            need(record['staged'] == ['ANDRODOS_SYSTEM_APPS_STAGED files=4 bytes=%d libraries=1 manifest=%s users=2' % (sum(f.stat().st_size for f in folder.rglob('*') if f.is_file() and f.name != 'system-apps.sha256'), digest)], 'staging %r' % record['staged'])
            need(record['host'] == ['ANDRODOS_SYSTEM_HOST connected'] and record['streams_closed'], 'hub %r, streams closed %r' % (record['host'], record['streams_closed']))
            need(len(record['installed']) == 3 and not record['package_refused'], 'packages %r %r' % (record['installed'], record['package_refused']))
            need(not record['faults'], 'faults in a log: %r' % record['faults'])
            done(name)

        # Run 5: two apps at once. One process shows both apps' screens, the last one in front (SYSTEM-APPS.md, "Limits"):
        # the covered screen has no window until it is in front again. What an app opened goes with it, covered or not;
        # what the other opened stays.
        name = 'processes-two-apps'
        need, record = needs(name), {'run': name}
        result['runs'].append(record)
        running = []
        try:
            def open_app(apk, package):
                before, screens = windows.windows(CLIENT_TITLE), windows.windows(SIGN_IN_TITLE)
                run, part = start('%s-%d' % (name, len(running) + 1), folder, digest, apk, package), {}
                running.append((run, part))
                fresh_window = lambda title, known: next((h for h in windows.windows(title) if h not in known), None)
                require(run.until(lambda: fresh_window(SIGN_IN_TITLE, screens), 420), 'no sign-in window of app %d' % len(running))
                part['window'], part['screen'] = fresh_window(CLIENT_TITLE, before), fresh_window(SIGN_IN_TITLE, screens)
                part['process'] = windows.window_pid(part['screen'])
                return run, part

            def close_app(run, part):
                requests, screens = ended_requests(root), closed_screens(root)
                close_client(ui, windows, run, part, need, part['window'])
                screen_closes(windows, part['screen'], requests, run, part, need)
                need(wait(lambda: closed_screens(root) == screens + 1, 10), 'the closed app\'s screen did not end')

            only = lambda h: wait(lambda: windows.windows(SIGN_IN_TITLE) == [h], 30)
            first, one = open_app(client, CLIENT)
            last, two = open_app(second_client, SECOND)
            need(one['process'] == two['process'], 'the screens are in two processes')
            need(only(two['screen']), 'the second app\'s sign-in screen is not the only one in front: %r' % windows.windows(SIGN_IN_TITLE))
            close_app(last, two)
            back = wait(lambda: len(windows.windows(SIGN_IN_TITLE)) == 1, 30)
            need(back and first.proc.poll() is None, 'the first app\'s sign-in screen did not come back: %r' % windows.windows(SIGN_IN_TITLE))
            one['screen'] = windows.window(SIGN_IN_TITLE)
            require(one['screen'] and windows.window_pid(one['screen']) == one['process'], 'the screen that came back is in another process')
            last, three = open_app(second_client, SECOND)
            need(only(three['screen']), 'the second app\'s new sign-in screen is not the only one in front: %r' % windows.windows(SIGN_IN_TITLE))
            close_app(first, one)  # its screen is covered
            time.sleep(2)
            need(last.proc.poll() is None and windows.windows(SIGN_IN_TITLE) == [three['screen']], 'the other app\'s sign-in screen went too')
            close_app(last, three)
            time.sleep(2)
            need(not windows.windows(SIGN_IN_TITLE), 'a system app\'s window is left')
        except Exception as error:
            need(False, '%s: %s' % (type(error).__name__, error))
        finally:
            for run, part in running:
                run.end(part)
        record['apps'] = [part for run, part in running]
        need([(p.get('exit'), p.get('faults')) for p in record['apps']] == [(0, [])] * 3, 'an app did not close cleanly: %r' % record['apps'])
        done(name)

        name = 'push-closed-app'
        need, record = needs(name), {'run': name}
        result['runs'].append(record)
        fresh()
        try:
            closed_app_run(ui, windows, start, lambda package: [str(engine), 'run-app', str(native / 'runtime'), str(client), str(framework), sha(framework), str(root)],
                           root, folder, out, record, need)
        except Exception as error:
            need(False, '%s: %s' % (type(error).__name__, error))
        finally:
            for events in (Events(windows, root / CLIENT), Events(windows, root / '.system')):
                events.use('close', True)
        done(name)

        # The engine refuses the folder before anything runs.
        for name in ('negative-changed', 'negative-missing'):
            fresh()
            need, record = needs(name), {'run': name}
            result['runs'].append(record)
            run = start(name, fixture / name, report['negative'][name]['manifest_sha256'])
            record['window_appeared'] = run.until(lambda: windows.window(CLIENT_TITLE), 300)
            if record['window_appeared']:
                close_client(ui, windows, run, record, need)
            run.end(record)
            need(record['exit'] not in (0, None) and record['proof'] is None and not record['window_appeared'] and not record['installed'], 'the folder was not refused: exit %r' % record['exit'])
            need(record['engine_message'] == [report['negative'][name]['message']], 'engine message %r' % record['engine_message'])
            need(not hub_log(root), 'a hub was started')
            done(name)

        # A package that is another Android user's than the manifest says is not loaded, anywhere.
        fresh()
        name = 'negative-package'
        need, record = needs(name), {'run': name}
        result['runs'].append(record)
        run = start(name, fixture / name, report['negative'][name]['manifest_sha256'])
        try:
            need(run.until(lambda: 'push_message' in run.report(), 420), 'the client did not get this far')
            record['system'] = run.report()
            need('answer:42' not in ''.join(record['system'].get('settings', [])), 'the refused package answered: %r' % record['system'].get('settings'))
            close_client(ui, windows, run, record, need)
        finally:
            run.end(record)
        refused = 'ANDRODOS_SYSTEM_PACKAGE_REFUSED directory=/system/priv-app/AndroDosSettingsFixture message=Not the package or user the manifest names: %s %s' % (SETTINGS, SHARED)
        need(record['package_refused'] == [refused], 'refusal %r' % record['package_refused'])
        need(not record['faults'], 'faults in a log: %r' % record['faults'])
        done(name)
        result['passed'] = not result['failures'] and len(result['runs']) == 9 and len(result['imports']) == 4
    except Exception as error:
        result['failures'].append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        try:
            fresh()
        finally:
            shutil.rmtree(system, ignore_errors=True)
            shutil.rmtree(managers, ignore_errors=True)
            save()
    require(result['passed'], 'System app processes gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
