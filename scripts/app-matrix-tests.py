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


def passing(**extra):
    record = {'passed': False, 'run': {'window_seconds': 3.0, 'colors': 400, 'exit': 0, 'gpu': {'passed': True}, 'guest_paths_ok': True}, 'first_frame_ms': 900, 'input_ok': True, 'checks': {}}
    record['run'].update(extra.pop('run', {}))
    record.update(extra)
    return record


TRACE = '\tat com.example.App.onCreate(App.java:10)\n\tat android.app.Instrumentation.callApplicationOnCreate(Instrumentation.java:1)\n'
CASES = [
    ('abi-arm-only', passing(), 'java.lang.UnsatisfiedLinkError: dlopen failed: library "libfoo.so" not found\n' + TRACE, ['arm64-v8a']),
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


if __name__ == '__main__':
    print(json.dumps({'lock_apps': check_lock(), 'classifier_cases': check_classifier(), 'frame_report_cases': check_frame_reports(), 'passed': True}))
