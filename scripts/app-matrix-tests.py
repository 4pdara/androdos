"""Checks of the M3 app matrix's own parts that need no Windows: the lock
(art/framework/app-matrix.lock.json) is complete and well formed, and the
failure classifier (scripts/app-matrix-classify.py) names the first failure of
representative engine logs. Run in CI before the APKs are fetched."""
import importlib.util, json, re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('app_matrix_classify', ROOT / 'scripts/app-matrix-classify.py')
c = importlib.util.module_from_spec(spec)
spec.loader.exec_module(c)


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def check_lock():
    lock = json.loads((ROOT / 'art/framework/app-matrix.lock.json').read_text())
    apps = lock['apps']
    require(len(apps) == 50 and len({a['id'] for a in apps}) == 50, 'The matrix pins 50 distinct apps')
    hexa = re.compile(r'^[0-9a-f]{64}$')
    for a in apps:
        require(hexa.match(a['sha256']) and a['signer_sha256'] and all(hexa.match(s) for s in a['signer_sha256']), a['id'] + ': hashes')
        require(a['bytes'] > 0 and isinstance(a['version_code'], int) and a['file'].endswith('.apk') and '/' not in a['file'], a['id'] + ': file')
        require(a['urls'] and a['urls'][0] == 'https://f-droid.org/repo/' + a['file'] and all(u.startswith('https://') and u.endswith('/' + a['file']) for u in a['urls']), a['id'] + ': urls')
        require(a['abi_class'] == {'java': 'java', 'x86_64': 'x86_64', 'arm-only': 'arm-only', 'no-x86_64': 'no-x86_64'}[c.static_abi(a['abis'])], a['id'] + ': abi class')
    require(set(lock['regression']) <= {a['id'] for a in apps}, 'Regression apps must be matrix apps')
    require(lock['smoke']['window_seconds'] > 0 and lock['smoke']['first_frame_ms'] > 0, 'Smoke limits')
    w = lock['closed_source']['whatsapp']
    require(w['page'].startswith('https://www.whatsapp.com/') and all(hexa.match(s) for s in w['signing_lineage_sha256']), 'WhatsApp pin')
    return len(apps)


def check_arm_lock():
    """The apps with native code for ARM only (docs/ARM-TRANSLATION.md)."""
    lock = json.loads((ROOT / 'art/framework/app-arm64.lock.json').read_text())
    apps = {a['id']: a for a in lock['apps']}
    hexa = re.compile(r'^[0-9a-f]{64}$')
    require(len(apps) == len(lock['apps']), 'ARM apps: an id twice')
    for a in lock['apps']:
        require(hexa.match(a['sha256']) and a['signer_sha256'] and all(hexa.match(s) for s in a['signer_sha256']), a['id'] + ': hashes')
        require(a['bytes'] > 0 and a['urls'][0] == 'https://f-droid.org/repo/' + a['file'] and all(u.endswith('/' + a['file']) for u in a['urls']), a['id'] + ': file')
        require('arm64-v8a' in a['abis'] and 'x86_64' not in a['abis'] and a['abi_class'] == c.static_abi(a['abis']), a['id'] + ': has x86_64 code')
        require(all(sum(k in s for k in ('click', 'drag', 'key', 'type')) == 1 for s in a.get('steps', [])), a['id'] + ': steps')
    # The goal's acceptance: at least five, each opened and used beyond its first screen.
    require(len(set(lock['regression'])) >= 5 and set(lock['regression']) <= set(apps), 'At least five required ARM apps')
    require(all(any('changes' in s for s in apps[i].get('steps', [])) for i in lock['regression']), 'A required ARM app has no step that must change the picture')
    return len(apps)


def check_arm32_lock():
    """The apps with native code for 32-bit ARM only."""
    lock = json.loads((ROOT / 'art/framework/app-arm32.lock.json').read_text())
    apps = {a['id']: a for a in lock['apps']}
    hexa = re.compile(r'^[0-9a-f]{64}$')
    require(len(apps) == len(lock['apps']), '32-bit apps: an id twice')
    for a in lock['apps']:
        require(hexa.match(a['sha256']) and a['signer_sha256'] and all(hexa.match(s) for s in a['signer_sha256']), a['id'] + ': hashes')
        require(a['bytes'] > 0 and a['urls'] and all(re.match(r'https://f-droid\.org/(repo|archive)/', u) and u.endswith('/' + a['file']) for u in a['urls']), a['id'] + ': file')
        require(set(a['abis']) & {'armeabi-v7a', 'armeabi'} and not set(a['abis']) & {'x86_64', 'arm64-v8a'} and a['abi_class'] == c.static_abi(a['abis']), a['id'] + ': has 64-bit code')
        require(all(sum(k in s for k in ('click', 'drag', 'key', 'type')) == 1 for s in a.get('steps', [])), a['id'] + ': steps')
    require(set(lock['regression']) <= set(apps) and all(any('changes' in s for s in apps[i]['steps']) for i in lock['regression']), '32-bit apps: the required ones')
    return len(apps)


def passing(**extra):
    record = {'passed': False, 'run': {'window_seconds': 3.0, 'colors': 400, 'exit': 0, 'gpu': {'passed': True}, 'guest_paths_ok': True}, 'first_frame_ms': 900, 'input_ok': True, 'checks': {}}
    record['run'].update(extra.pop('run', {}))
    record.update(extra)
    return record


TRACE = '\tat com.example.App.onCreate(App.java:10)\n\tat android.app.Instrumentation.callApplicationOnCreate(Instrumentation.java:1)\n'
CASES = [
    ('abi-not-run', passing(), 'java.lang.UnsatisfiedLinkError: dlopen failed: library "libfoo.so" not found\n' + TRACE, ['x86']),
    ('native-loader', passing(run={'exit': 1}), 'java.lang.UnsatisfiedLinkError: dlopen failed: library "libfoo.so" not found\n' + TRACE, ['armeabi-v7a']),
    ('native-loader', passing(run={'exit': 1}), 'java.lang.UnsatisfiedLinkError: dlopen failed: library "libfoo.so" not found\n' + TRACE, ['arm64-v8a']),
    ('gms-required', passing(run={'exit': 1}), 'ANDRODOS_ACTIVITY_RESULT=failed: x\njava.lang.IllegalStateException: Default FirebaseApp is not initialized in this process com.google.firebase\n' + TRACE, []),
    ('missing-jni', passing(run={'exit': 1}), 'java.lang.UnsatisfiedLinkError: No implementation found for void android.os.Foo.bar() (tried Java_android_os_Foo_bar)\n' + TRACE, []),
    ('native-loader', passing(run={'exit': 1}), 'java.lang.UnsatisfiedLinkError: dlopen failed: cannot locate symbol "foo"\n' + TRACE, ['x86_64']),
    ('missing-service', passing(run={'exit': 1}), "W SystemServiceRegistry: No service published for: shortcut\njava.lang.NullPointerException: Attempt to invoke virtual method 'boolean android.content.pm.ShortcutManager.setDynamicShortcuts(java.util.List)' on a null object reference\n" + TRACE, []),
    ('missing-service', passing(run={'exit': 1}), 'android.os.ServiceManager$ServiceNotFoundException: No service published for: clipboard\n' + TRACE, []),
    ('missing-ndk-library', passing(run={'exit': 1}), 'ANDRODOS_APP_NATIVE failed libgame.so: libgame.so needs the Android system library libGLESv2.so, which AndroDos does not provide yet\njava.lang.UnsatisfiedLinkError: dlopen failed\n' + TRACE, ['x86_64']),
    ('missing-service', passing(run={'exit': 1}), 'java.lang.RuntimeException: Unable to create application x.App: java.lang.NullPointerException: null cannot be cast to non-null type android.net.ConnectivityManager\n' + TRACE + 'Caused by: java.lang.NullPointerException: null cannot be cast to non-null type android.net.ConnectivityManager\n' + TRACE, []),
    ('unsupported-feature', passing(run={'exit': 1}), 'java.lang.RuntimeException: Unable to create application x: java.lang.UnsupportedOperationException: Asset file descriptors require the owned Windows libcore backend\n' + TRACE, []),
    ('crash-java', passing(run={'exit': 1}), 'W x: java.lang.UnsatisfiedLinkError: No implementation found for int sun.nio.fs.UnixNativeDispatcher.init()\njava.lang.IllegalStateException: boom\n' + TRACE, ['arm64-v8a']),
    ('missing-service', passing(run={'exit': 1}), 'java.util.NoSuchElementException\n' + TRACE + 'java.lang.RuntimeException: Unable to start activity ComponentInfo{a/a.Main}: android.view.InflateException: x\n' + TRACE + 'Caused by: java.lang.NullPointerException: null cannot be cast to non-null type android.app.admin.DevicePolicyManager\n' + TRACE, []),
    ('missing-jni', passing(run={'window_seconds': None}), 'ANDRODOS_ACTIVITY_FAILURE_LINE=131\n\njava.lang.UnsatisfiedLinkError: No implementation found for void sun.nio.ch.FileKey.init(java.io.FileDescriptor)\n', ['x86_64']),
    ('missing-syscall', passing(run={'exit': 1}), 'ANDRODOS_APP_NATIVE unimplemented function called: timerfd_create\n', ['x86_64']),
    ('crash-native', passing(run={'exit': -1, 'crash': {'summary': ['ANDRODOS_ENGINE_FAULT code=0xc0000005'], 'frames': []}}), '', ['x86_64']),
    ('crash-java', passing(run={'exit': 1}), 'ANDRODOS_ACTIVITY_RESULT=failed: java.lang.IllegalStateException\njava.lang.IllegalStateException: boom\n' + TRACE, []),
    ('no-launcher', passing(run={'exit': 1}), 'java.lang.IllegalStateException: APK has no launcher Activity\n' + TRACE, []),
    ('timeout', passing(run={'window_seconds': None}), '', []),
    ('blank-window', passing(run={'colors': 1}), '', []),
    ('input', passing(input_ok=False), '', []),
    ('gpu-path', passing(run={'gpu': {'passed': False, 'error': 'EGL error'}}), '', []),
    ('infrastructure', {'infrastructure': 'HTTP 429 from https://f-droid.org/repo/x.apk'}, '', []),
]


def check_classifier():
    for want, record, log, abis in CASES:
        got = c.classify(record, log, abis, {'window_seconds': 150, 'first_frame_ms': 60000})
        require(got['class'] == want, 'expected %s, got %r' % (want, got))
    ok = c.classify({'passed': True}, 'W SystemServiceRegistry: No service published for: textservices\n', [])
    require(ok['class'] is None and ok['missing_services_seen'] == ['textservices'], 'A passing run has no class: %r' % ok)
    return len(CASES)


def check_frame_reports():
    """The engine's frame report lines are parsed by the gate's parser: a line
    another thread's output was written into (Olauncher dying before its first
    frame, run 49181225572 on windows-2022) is a named RuntimeError, which
    app-windows-run.py records as a failed GPU check, never a harness error."""
    spec = importlib.util.spec_from_file_location('framework_windows_tests', ROOT / 'scripts/framework-windows-tests.py')
    tests = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(tests)
    stages = ' '.join('%s=none' % k for k in tests.FRAME_STAGES)
    good = ('ANDRODOS_FRAME_STATS software=0 hwui=0 renderer=software presenter=gdi software_ms=none hwui_ms=none producer=0\n'
            'ANDRODOS_FRAME_STAGES renderer=software presenter=gdi ' + stages + '\n')
    stats = tests.frame_stats(good)
    require(stats['software'] == 0 and stats['stages']['renderer'] == 'software' and stats['stages']['stages']['total'] is None, 'Frame report parse: %r' % stats)
    interleaved = ('ANDRODOS_FRAME_STATS software=0 hwui=0 renderer=software presenter=gdi software_ms=none hwui_ms=none producer=0\n'
                   'ANDRODOS_FRAME_STAGES renderer=software java.lang.NullPointerException: Attempt to get length of null array\n'
                   'presenter=gdi ui=none sync=none\tat android.os.UserManager.convertUserIdsToUserHandles(UserManager.java:5632)\n')
    try:
        tests.frame_stats(interleaved)
    except RuntimeError as error:
        require('Malformed report line' in str(error), 'Unexpected error: %s' % error)
    else:
        raise RuntimeError('An interleaved frame report line was accepted')
    return 2


def check_software_windows():
    """The GPU pass's decision (owner decision, 15 December 2026;
    framework-windows-tests.py, require_hwui_frames with software_windows):
    the GPU-accelerated fixture still fails on any software frame or readback;
    only a window that asked for software drawing is exempt, and only its own
    software frames."""
    spec = importlib.util.spec_from_file_location('framework_tests', ROOT / 'scripts/framework-windows-tests.py')
    t = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(t)
    ms = 'avg=1.00,p50=1.00,p95=1.00,max=1.00,n=%d'
    stages = ' '.join('%s=%s' % (k, 'none' if k in ('readback', 'present_readback') else ms % 10) for k in t.FRAME_STAGES)

    def log(software, readback=0, windows=(), frames=()):
        lines = ['ANDRODOS_FRAME_STATS software=%d hwui=100 renderer=hwui presenter=egl software_ms=%s hwui_ms=%s producer=0'
                 % (software, (ms % software) if software else 'none', ms % 100),
                 'ANDRODOS_FRAME_STAGES renderer=hwui presenter=egl ' + stages,
                 'ANDRODOS_GPU_FRAME_PATH=hwui-shared rows=bottom-up', 'ANDRODOS_GPU_FRAME_PATH=presenter-shared',
                 'ANDRODOS_GPU_FRAMES=shared=%d readback=%d fallback=%d reads=capture:0,window:0,compose:0 presenter_readbacks=0'
                 % (100 - readback, readback, readback)]
        lines += ['ANDRODOS_WINDOW_RENDERING layer=%s type=1 component=%s hardware_accelerated=%d activity_hardware_accelerated=%s software_requested_by=%s'
                  % (layer, layer, hw, act, reason) for layer, hw, act, reason in windows]
        lines += ['ANDRODOS_SOFTWARE_WINDOW_FRAMES layer=%s frames=%d' % f for f in frames]
        return '\n'.join(lines) + '\n'

    def decide(stderr):
        try:
            return t.require_hwui_frames(stderr, 'case', software_windows=True)['software_windows']
        except RuntimeError:
            return None
    fixture = ('com.androdos.resourcefixture%2Fcom.androdos.resourcefixture.ResourceActivity', 1, '1', '-')
    main = ('com.whatsapp%2Fcom.whatsapp.Main', 0, '0', 'activity-info')
    home = ('com.whatsapp%2Fcom.whatsapp.HomeActivity', 1, '1', '-')
    cases = {
        'fixture, all HWUI': (log(0, windows=[fixture]), True),
        'fixture, one software frame': (log(1, windows=[fixture], frames=[(fixture[0], 1)]), False),
        'fixture, one readback': (log(0, 1, windows=[fixture]), False),
        'fixture, a software frame no window reported': (log(1, windows=[fixture]), False),
        'software activity window exempt': (log(1, windows=[main, home], frames=[(main[0], 1)]), True),
        'software activity window, another window software': (log(2, windows=[main, home], frames=[(main[0], 1), (home[0], 1)]), False),
        'software activity window, a readback': (log(1, 1, windows=[main, home], frames=[(main[0], 1)]), False),
        'same layer once accelerated': (log(1, windows=[main, (main[0], 1, '1', '-')], frames=[(main[0], 1)]), False),
    }
    for name, (stderr, ok) in cases.items():
        result = decide(stderr)
        require((result is not None) == ok, 'software windows decision, %s: %r' % (name, result))
    exempt = decide(cases['software activity window exempt'][0])
    require(exempt == [{'layer': 'com.whatsapp/com.whatsapp.Main', 'component': 'com.whatsapp/com.whatsapp.Main', 'reason': 'activity-info', 'software_frames': 1}],
            'exempt window report: %r' % exempt)
    return len(cases)


if __name__ == '__main__':
    print(json.dumps({'lock_apps': check_lock(), 'arm_lock_apps': check_arm_lock(), 'arm32_lock_apps': check_arm32_lock(), 'classifier_cases': check_classifier(), 'frame_report_cases': check_frame_reports(),
                      'software_window_cases': check_software_windows(), 'passed': True}))
