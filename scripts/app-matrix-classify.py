"""M3 app matrix (docs/APP-COMPATIBILITY.md): the first failure reason of one
smoke pass, classified from the run's own record (scripts/app-windows-run.py
run_once) and the engine's log. Pure functions, used on Windows by
app-matrix-run.py and on Linux by app-matrix-report.py and app-matrix-tests.py.

A class names what must change for the app to pass, not a guess at a fix:

  abi-not-run         the APK's native code is for x86 or another processor only
                      (the engine runs x86_64 and translates ARM code,
                      docs/ARM-TRANSLATION.md; until 25 December 2026 this class
                      was abi-arm-only)
  gms-required        the app needs Google Play services (not on AndroDos)
  missing-service     a system service or a Binder method the app called is
                      missing on the host
  missing-jni         a Framework or libcore native method has no
                      registered implementation
  missing-ndk-library the app's x86_64 library needs an Android system
                      library AndroDos does not provide yet (libandroid,
                      libEGL/libGLESv2, libOpenSLES, libmediandk, ...)
  native-loader       the app's own x86_64 library did not load otherwise
  unsupported-feature a platform feature the engine refuses by name (asset
                      file descriptors, a WebView method, a path namespace)
  missing-syscall     a system call or bionic function the app's native code
                      needs is not implemented (-ENOSYS, unimplemented)
  crash-native        a native fault (access violation, abort) in the app
  crash-java          an uncaught Java exception ended the app
  no-launcher         no MAIN/LAUNCHER activity (run-app has nothing to start)
  timeout             no window, no first frame in the limit, or no exit
                      after the window was closed
  blank-window        the window never showed more than two colours
  input               the click or the key did not reach the app's window
  guest-environment   the app saw a host path or a non-Android environment
  gpu-path            a check of the GPU (WARP) pass failed
  jit                 the boot image or ART's JIT check failed
  other               none of the above (the record says what failed)
  infrastructure      the APK could not be fetched or verified (not an app
                      result: rerun only on HTTP 429/503 from f-droid.org)
"""
import re

CLASSES = ['abi-not-run', 'gms-required', 'missing-service', 'missing-jni', 'missing-ndk-library', 'native-loader', 'unsupported-feature', 'missing-syscall',
           'crash-native', 'crash-java', 'no-launcher', 'timeout', 'blank-window', 'input', 'guest-environment',
           'gpu-path', 'jit', 'other', 'infrastructure']

EXCEPTION = re.compile(r'^(?:\S.*?: )?((?:[a-zA-Z_$][\w$]*\.)+[A-Z][\w$]*(?:Exception|Error)(?:\$\w+)?)(?::\s?(.*))?$')
NO_SERVICE = re.compile(r'No service published for: (\S+)')
SERVICE_NOT_FOUND = re.compile(r'ServiceNotFoundException: No service published for: (\S+)')
SYSCALL = re.compile(r'ANDRODOS_BIONIC_SYSCALL_UNIMPLEMENTED nr=(\d+) name=(\S+)')
UNIMPLEMENTED_NATIVE = re.compile(r'ANDRODOS_APP_NATIVE (?:unimplemented function called|FORTIFY|abort|stack corruption)(?::\s*(.*))?')
GMS = re.compile(r'com\.google\.android\.gms|GooglePlayServices|Google Play services|FirebaseApp|com\.google\.firebase|com\.android\.vending')
HOST_FRAME = re.compile(r'\bat (?:com\.androdos\.host\.|android\.app\.SystemServiceRegistry|android\.os\.ServiceManager)')
NDK_LIBRARY = re.compile(r'needs the Android system library (lib[\w+.-]+\.so)')
# UnsatisfiedLinkErrors every run logs and survives (class initialisers the
# Framework catches): not evidence about the app.
NOISE = re.compile(r'UnixNativeDispatcher|IncrementalManager\.nativeUnsafeGetFileSignature')
NULL_MANAGER = re.compile(r"(?:null cannot be cast to non-null type|on a null object reference).*?\bandroid\.[a-z.]+\.[A-Z]\w*(?:Manager|Service)\b|\bandroid\.[a-z.]+\.[A-Z]\w*(?:Manager|Service)\.\w+\(.*on a null object reference|null cannot be cast to non-null type android\.[a-z.]+\.[A-Z]\w*(?:Manager|Service)")
UNSUPPORTED = re.compile(r'UnsupportedOperationException: (?:.*(?:Windows|not supported by the current version of the framework|AndroDos).*)|Unsupported Windows path')
LOG_PREFIX = re.compile(r'^\d\d-\d\d \d\d:\d\d:\d\d\.\d+\s+\d+\s+\d+\s+[VDIWEF]\s+')


def strip(line):
    return LOG_PREFIX.sub('', line).rstrip()


def first_exception(lines):
    """The first uncaught-looking Java exception and its cause chain: an
    exception line followed by 'at' frames, in the order they were printed.
    Returns (index, [exception, first frames..., Caused by...]) or None.
    Exceptions an app logged and handled are printed the same way; the run's
    own record decides whether the run failed, this names the first one."""
    for i, raw in enumerate(lines):
        line = strip(raw)
        m = EXCEPTION.match(line)
        if not m:
            continue
        frames = [strip(l) for l in lines[i + 1:i + 40]]
        if not frames or not frames[0].lstrip().startswith('at '):
            continue
        block = [line] + [f for f in frames if f.lstrip().startswith(('at ', 'Caused by:'))][:12]
        # The whole cause chain: every 'Caused by' up to the end of the trace
        # (the root cause is the last one).
        causes = []
        for raw2 in lines[i + 1:i + 600]:
            l2 = strip(raw2)
            if l2.startswith('Caused by:'):
                causes.append(l2)
            elif not (l2.lstrip().startswith(('at ', '... ')) or l2.startswith('Suppressed:') or not l2.strip()):
                break
        return i, block + [c for c in causes if c not in block][-4:]
    return None


def static_abi(abis):
    """The APK's packaged native ABIs (F-Droid's nativecode list, checked again
    on the fetched APK): java, x86_64, or arm-only/no-x86_64."""
    if not abis:
        return 'java'
    if 'x86_64' in abis:
        return 'x86_64'
    return 'arm-only' if not any(a.startswith('x86') for a in abis) else 'no-x86_64'


def fatal_exception(lines):
    """The exception that ended the app, when the log names one: the
    activity host's failure (ANDRODOS_ACTIVITY_RESULT=failed: ...) or
    Android's own uncaught handler (FATAL EXCEPTION)."""
    for i, raw in enumerate(lines):
        line = strip(raw)
        if 'FATAL EXCEPTION' in line or line.startswith('ANDRODOS_ACTIVITY_RESULT=failed'):
            found = first_exception(lines[i:]) if 'FATAL EXCEPTION' in line else None
            return i, line, found[1] if found else None
    return None


def summary_from_checks(record):
    """A run record rebuilt from a pass's stored checks (reports without run_summary)."""
    checks = record.get('checks') or {}
    if not checks:
        return {}
    return {'window_seconds': record.get('window_seconds'), 'colors': record.get('colors'), 'exit': record.get('exit'),
            'crash': {'summary': record['crash'], 'frames': []} if record.get('crash') else None,
            'timeout': None if checks.get('no_harness_error', True) else 'harness error or no exit',
            'guest_paths_ok': checks.get('guest_paths_ok'), 'gpu': {'passed': checks.get('gpu_checks')},
            'jit': {'passed': checks.get('boot_image_and_jit')}}


def classify(record, stderr, abis, limits=None):
    """record: the smoke verdict of one pass (app-matrix-run.py smoke()), with
    the run record of scripts/app-windows-run.py in record['run'].
    Returns {'class', 'reason', 'lines'}; class None when the pass passed."""
    limits = limits or {}
    lines = stderr.splitlines()
    run = record.get('run') or record.get('run_summary') or summary_from_checks(record)
    warnings = sorted(set(NO_SERVICE.findall(stderr)))
    syscalls = sorted(set('%s(%s)' % (name, nr) for nr, name in SYSCALL.findall(stderr)))
    if record.get('passed'):
        return {'class': None, 'reason': None, 'lines': [], 'missing_services_seen': warnings, 'unimplemented_syscalls_seen': syscalls}
    out = {'missing_services_seen': warnings, 'unimplemented_syscalls_seen': syscalls}

    def result(cls, reason, evidence):
        out.update({'class': cls, 'reason': reason, 'lines': [l[:400] for l in evidence if l][:16]})
        return out

    if record.get('infrastructure'):
        return result('infrastructure', record['infrastructure'], [])
    abi = static_abi(abis)
    native_lines = [strip(l) for l in lines if 'UnsatisfiedLinkError' in l or 'dlopen failed' in l or "couldn't find \"lib" in l]
    native_lines = [l for l in native_lines if not NOISE.search(l)]
    if abi == 'no-x86_64' and not any(a.startswith(('arm64', 'armeabi')) for a in abis) and (native_lines or run.get('crash') or not any(l.lstrip().startswith('at ') for l in lines)):
        return result('abi-not-run', 'the APK has native code only for %s; only x86_64 and ARM code run' % ','.join(abis), native_lines[:6])
    ndk = [l for l in lines if NDK_LIBRARY.search(l)]
    if ndk:
        names = sorted(set(m for l in ndk for m in NDK_LIBRARY.findall(l)))
        return result('missing-ndk-library', 'needs the Android system library %s (not provided yet)' % ', '.join(names), [strip(l) for l in ndk][:4] + native_lines[:3])
    if any('APK has no launcher Activity' in l for l in lines):
        return result('no-launcher', 'no MAIN/LAUNCHER activity in the manifest', [strip(l) for l in lines if 'APK has no launcher Activity' in l][:2])
    fatal = fatal_exception(lines)
    exception = (fatal[2] if fatal and fatal[2] else None)
    if exception is None:
        # ActivityThread's own fatal wrapper ("Unable to create application /
        # start activity / create service / start receiver ...") is the
        # exception that ended the app; exceptions logged before it were handled.
        found, start, first = None, 0, None
        while start < len(lines):
            found = first_exception(lines[start:])
            if not found:
                break
            first = first or found
            if found[1][0].startswith('java.lang.RuntimeException: Unable to '):
                break
            start += found[0] + 1
            found = None
        found = found or first
        exception = found[1] if found else None
    head = '\n'.join(exception or [])
    result_lines = [strip(l) for l in lines if l.startswith(('ANDRODOS_ACTIVITY_RESULT=failed', 'ANDRODOS_ACTIVITY_FAILURE_LINE', 'ANDRODOS_APP_FAILURE_LINE'))][:3]
    crash = run.get('crash')
    native_fail = [m.group(0) for m in map(UNIMPLEMENTED_NATIVE.search, lines) if m]
    if exception and GMS.search(head):
        return result('gms-required', 'the app needs Google Play services: ' + exception[0], exception + result_lines)
    if exception and 'UnsatisfiedLinkError' in exception[0]:
        if 'No implementation found' in head:
            return result('missing-jni', exception[0], exception + result_lines)
        return result('native-loader', exception[0], exception + native_lines[:4] + result_lines)
    if exception and UNSUPPORTED.search(head):
        return result('unsupported-feature', next((l for l in exception if UNSUPPORTED.search(l)), exception[0]), exception + result_lines)
    # A null manager behind a plain NullPointerException (Objects.requireNonNull,
    # Kotlin's !!): a service the host did not publish was asked for first.
    # netstats is asked for (and missing) in every run, passing ones included.
    asked = [n for n in warnings if n not in ('netstats',)]
    null_npe = bool(exception) and 'NullPointerException' in head and bool(asked)
    if SERVICE_NOT_FOUND.search(head) or (exception and HOST_FRAME.search(head)) or (exception and NULL_MANAGER.search(head)) or null_npe:
        names = SERVICE_NOT_FOUND.findall(head) or warnings
        return result('missing-service', '%s (services not published: %s)' % (exception[0], ', '.join(names) or 'none'), exception + result_lines)
    if any(l.startswith('ANDRODOS_HOST_UNSUPPORTED') for l in lines) and not exception:
        return result('missing-service', 'the host refused a call it does not support', [strip(l) for l in lines if l.startswith('ANDRODOS_HOST_UNSUPPORTED')][:4])
    if native_fail:
        return result('missing-syscall', native_fail[0], native_fail[:6] + [l for l in lines if l.startswith('ANDRODOS_BIONIC_SYSCALL_UNIMPLEMENTED')][:6])
    if crash:
        summary = crash.get('summary') or []
        unimpl = [l for l in lines if l.startswith('ANDRODOS_BIONIC_SYSCALL_UNIMPLEMENTED')]
        if unimpl:
            return result('missing-syscall', 'native fault after unimplemented system calls: ' + ', '.join(syscalls), unimpl[:6] + summary[:4])
        return result('crash-native', (summary or ['native fault'])[0], summary[:6] + [f.get('name', str(f)) if isinstance(f, dict) else str(f) for f in (crash.get('frames') or [])[:8]])
    if exception and (fatal or result_lines or run.get('exit') not in (0, None)):
        return result('crash-java', exception[0], exception + result_lines)
    # A missing native method that ended the app before any trace was printed
    # (the exception left the main looper): the first one the log names.
    jni = [strip(l) for l in lines if 'UnsatisfiedLinkError: No implementation found for' in l and not NOISE.search(l)]
    if not exception and jni:
        return result('missing-jni', jni[0][jni[0].find('java.lang.'):][:300], jni[:4] + result_lines)
    if not run.get('window_seconds'):
        return result('timeout', 'no app window within %s s' % limits.get('window_seconds', '?'), result_lines + [strip(l) for l in lines[-6:]])
    if record.get('first_frame_ms') is None or record.get('first_frame_over_limit'):
        return result('timeout', 'no first frame within %s ms (got %s)' % (limits.get('first_frame_ms', '?'), record.get('first_frame_ms')), result_lines)
    if run.get('timeout'):
        return result('timeout', run['timeout'], result_lines)
    if (run.get('colors') or 0) <= 2:
        return result('blank-window', 'the window showed %s colours' % run.get('colors'), result_lines)
    if record.get('input_ok') is False:
        return result('input', 'the click or key did not reach the window (dispatched=%s)' % record.get('input_dispatched'), [])
    if run.get('guest_paths_ok') is False:
        return result('guest-environment', run.get('guest_paths_error', ''), [])
    if (run.get('gpu') or {}).get('passed') is False:
        return result('gpu-path', (run.get('gpu') or {}).get('error', ''), (run.get('gpu') or {}).get('lines', [])[:6])
    if run.get('jit') and run['jit'].get('passed') is False:
        return result('jit', 'boot image or JIT check: %r' % {k: run['jit'].get(k) for k in ('status', 'art')}, [])
    if exception:
        return result('crash-java', exception[0], exception + result_lines)
    failed = [k for k in ('exit', 'proof_passed', 'app_ran_and_closed', 'no_close_fault', 'appcontainer', 'host_read', 'webview_ok', 'host_calls_ok', 'steps_ok', 'native_ok')
              if record.get('checks', {}).get(k) is False]
    return result('other', 'failed checks: ' + (', '.join(failed) or 'unknown'), result_lines + [str(run.get('error') or '')])
