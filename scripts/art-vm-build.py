#!/usr/bin/env python3
"""Reproduce the Linux/x64 trusted-fixture ART JNI probe from verified inputs.

This is an original ART host bring-up, not Android Activity or Windows execution.
Input reports are evidence from the repository's pinned builders, not signatures
from untrusted publishers. Never use this driver to accept arbitrary APKs.
"""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path, PurePosixPath
import platform
import re
import selectors
import shlex
import shutil
import signal
import stat
import subprocess
import sys
import time
import zipfile

REPO = Path(__file__).resolve().parents[1]
ORDER = ('core-oj', 'core-libart', 'okhttp', 'bouncycastle', 'apache-xml', 'core-icu4j', 'conscrypt')
MAX_MEMBERS = 100000
MAX_FILE = 256 * 1024 * 1024
MAX_TREE = 3 * 1024 * 1024 * 1024
MAX_LOG = 16 * 1024 * 1024
INCLUDES = '''art art/runtime art/libartbase art/libdexfile art/libdexfile/external/include
art/libprofile art/libartpalette/include art/libnativebridge/include art/libnativeloader/include
system/libbase/include system/logging/liblog/include system/core/libcutils/include
system/core/libutils/include system/core/libsystem/include system/libziparchive/include
system/libziparchive/incfs_support/include external/fmtlib/include libnativehelper/include
libnativehelper/include_jni libnativehelper/header_only_include libnativehelper/include_platform
libnativehelper/include_platform_header_only external/tinyxml2 system/unwinding/libunwindstack/include
bionic/libc/platform bionic/libc/async_safe/include external/dlmalloc
art/tools/cpp-define-generator art/cmdline art/libelffile art/sigchainlib art/odrefresh/include
art/compiler/jit'''.split()


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def file_hash(path):
    h = hashlib.sha256()
    with path.open('rb') as f:
        for block in iter(lambda: f.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def canonical(value):
    return json.dumps(value, sort_keys=True, separators=(',', ':')).encode()


def name(value):
    require(isinstance(value, str) and 0 < len(value) <= 4096, 'Invalid member path length')
    require('\\' not in value and '\0' not in value and ':' not in value,
            'Noncanonical member path: ' + value)
    p = PurePosixPath(value)
    require(not p.is_absolute() and p.as_posix() == value and
            all(x not in ('', '.', '..') for x in value.split('/')),
            'Noncanonical member path: ' + value)
    return value


def regular(root, relative):
    """Reject symlinks at every component; checking resolve alone allows aliases."""
    relative = name(relative)
    current = root
    require(root.is_dir() and not root.is_symlink(), 'Invalid input root: ' + str(root))
    for part in relative.split('/'):
        current = current / part
        require(not current.is_symlink(), 'Symlink input: ' + str(current))
    require(current.is_file(), 'Missing regular input: ' + str(current))
    require(stat.S_ISREG(current.stat().st_mode), 'Nonregular input: ' + str(current))
    return current


def read_json(path):
    require(path.stat().st_size <= 64 * 1024 * 1024, 'Oversize JSON: ' + str(path))
    def pairs(rows):
        d = {}
        for k, v in rows:
            require(k not in d, 'Duplicate JSON key: ' + k)
            d[k] = v
        return d
    return json.loads(path.read_text(), object_pairs_hook=pairs)


def rows_check(rows):
    require(isinstance(rows, list) and 0 < len(rows) <= MAX_MEMBERS, 'Invalid manifest member count')
    seen = set()
    total = 0
    for row in rows:
        require(isinstance(row, dict), 'Invalid manifest row')
        n = name(row['file'])
        require(n.casefold() not in seen, 'Duplicate/case-colliding manifest path: ' + n)
        seen.add(n.casefold())
        require(type(row.get('bytes')) is int and 0 <= row['bytes'] <= MAX_FILE, 'Invalid member size: ' + n)
        h = row.get('sha256')
        require(isinstance(h, str) and len(h) == 64 and all(c in '0123456789abcdef' for c in h),
                'Invalid member digest: ' + n)
        total += row['bytes']
        require(total <= MAX_TREE, 'Manifest expanded size exceeded')
    return rows


def verified_bytes(root, row):
    p = regular(root, row['file'])
    require(p.stat().st_size == row['bytes'], 'Input size mismatch: ' + str(p))
    with p.open('rb') as f:
        data = f.read(row['bytes'] + 1)
    require(len(data) == row['bytes'] and digest(data) == row['sha256'], 'Input SHA256 mismatch: ' + str(p))
    return data


def materialize(root, rows, destination):
    """Copy exactly verified bytes, never extra files from an input directory."""
    for row in rows_check(rows):
        data = verified_bytes(root, row)
        target = destination / name(row['file'])
        target.parent.mkdir(parents=True, exist_ok=True)
        with target.open('xb') as f:
            f.write(data)


def snapshot(root, lock):
    rows = rows_check(read_json(regular(root, 'source-manifest.json')))
    require(len(rows) == lock['files'], 'Pinned source manifest member count mismatch')
    h = digest(canonical(sorted(rows, key=lambda x: x['file'])))
    require(h == lock['manifest_sha256'], 'Pinned source manifest SHA256 mismatch')
    require(all(x['file'].startswith('source/') for x in rows), 'Unexpected source manifest prefix')
    return rows, h


def foundation(root):
    r = read_json(regular(root, 'report.json'))
    require(r.get('status') == 'host-dex-and-profile-linked-and-tested', 'Foundation build did not pass')
    require(r.get('aconfig_mode') == 'production', 'Foundation flags must use production mode')
    require(r.get('automatic_stack_initialization') == 'zero',
            'Foundation must use the original zero automatic-stack-initialization contract')
    require(r.get('source_verification') is True and r.get('arch') == 'x64', 'Invalid foundation source/architecture evidence')
    rows = rows_check(r['libraries'])
    required = {'libartbase.so', 'libartpalette.so', 'libartpalette-system.so', 'libbase.so',
                'libdexfile.so', 'liblog.so', 'libprofile.so', 'libziparchive.so'}
    require({Path(x['file']).name for x in rows} == required, 'Unexpected foundation libraries')
    for row in rows:
        require(row.get('elf_machine') == 62, 'Foundation ELF architecture mismatch')
        verified_bytes(root, row)
    return r, rows


def java_inputs(root):
    r = read_json(regular(root, 'java-build-report.json'))
    require(r.get('status') == 'passed' and r.get('runtime_api_stubs') is False,
            'Java source build did not pass or contains runtime API stubs')
    require(r.get('builder_sha256') == file_hash(REPO / 'scripts/art-vm-java.py'), 'Java builder evidence mismatch')
    require(r.get('lock_sha256') == file_hash(REPO / 'art/vm/java-inputs.lock.json'), 'Java source lock mismatch')
    require(r.get('profile_sha256') == file_hash(REPO / 'art/vm/java-source-profile.json'), 'Java profile mismatch')
    profile = read_json(REPO / 'art/vm/java-source-profile.json')
    require(r.get('host_sources', []) == profile.get('host_sources', []), 'Hosted Java source provenance mismatch')
    for source in profile.get('host_sources', []):
        require(file_hash(regular(REPO, source['file'])) == source['sha256'], 'Hosted Java source changed')
    require(r.get('host_patches', []) == [{k: p[k] for k in ['file', 'original_sha256', 'patched_sha256']} for p in profile.get('host_patches', [])], 'Java host patch provenance mismatch')
    lock = read_json(REPO / 'art/vm/java-inputs.lock.json')
    require({x['id']: x['tree_sha256'] for x in r['sources']} ==
            {x['id']: x['tree_sha256'] for x in lock['archives']}, 'Java source provenance mismatch')
    rows = rows_check(r['libraries'])
    require(tuple(x['name'] for x in rows) == ORDER, 'Incorrect seven-jar bootclasspath order')
    for row in rows:
        require(row['file'] == 'bootclasspath/' + row['name'] + '.jar', 'Unexpected Java jar path')
        require(row.get('all_javac_classes_retained') is True and row.get('class_files', 0) > 0,
                'Java classes lost during DEX compilation')
        verified_bytes(root, row)
    generated = rows_check(r['generated_inputs'])
    for row in generated:
        verified_bytes(root, row)
    return r, rows, generated


def fixtures(root):
    r = read_json(regular(root, 'manifest.json'))
    require(r.get('official_apk_v2_verified') is True, 'Fixture official APK v2 verification missing')
    require(len(r.get('certificate_sha256', '')) == 64, 'Missing fixture signer digest')
    rows = rows_check(r['files'])
    require({x['file'] for x in rows} == {'classes.dex', 'secondary.dex', 'multidex.jar', 'java-fixture.apk'},
            'Unexpected trusted fixture member set')
    for row in rows:
        verified_bytes(root, row)
    sources = r['sources']
    require({x['file'] for x in sources} == {'AndroidManifest.xml', 'Bootstrap.java', 'ProbeActivity.java', 'Secondary.java'},
            'Unexpected trusted fixture sources')
    for row in sources:
        p = regular(REPO / 'samples/art-java', row['file'])
        require(file_hash(p) == row['sha256'], 'Fixture source mismatch: ' + row['file'])
    return r, rows


def patch_sources(base, extra, security=False, write=True):
    policy = 'art/vm/security-backports.json' if security else 'art/vm/host-patches.json'
    patches = read_json(REPO / policy)
    if security:
        require({x['file'] for x in patches} == {
            'art/runtime/jni/jni_internal.cc', 'art/runtime/jni/check_jni.cc',
            'art/runtime/runtime_image.cc'}, 'Incomplete security backport profile')
        require({x['security_fix']['cve'] for x in patches} == {
            'CVE-2025-48543', 'CVE-2026-28664'}, 'Unexpected security backport identity')
    else:
        require(len(patches) >= 5, 'Incomplete original host patch profile')
    applied = []
    seen = set()
    for patch in patches:
        path = name(patch['file'])
        require(path not in seen, 'Duplicate host patch: ' + path)
        seen.add(path)
        root = base if (base / path).is_file() else extra
        p = regular(root, path)
        raw = p.read_bytes()
        require(digest(raw) == patch['original_sha256'], 'Host patch original SHA mismatch: ' + path)
        for edit in patch['edits']:
            old, new = edit['old'].encode(), edit['new'].encode()
            require(old and raw.count(old) == 1, 'Host patch occurrence mismatch: ' + path)
            raw = raw.replace(old, new, 1)
        require(digest(raw) == patch['patched_sha256'], 'Host patch final SHA mismatch: ' + path)
        if write:
            p.write_bytes(raw)
        row = {'file': path, 'original_sha256': patch['original_sha256'], 'patched_sha256': digest(raw)}
        if security:
            row['security_fix'] = patch['security_fix']
        applied.append(row)
    return applied


def source_lists(base, extra, flags, output):
    profile = read_json(REPO / 'art/vm/source-profile.json')
    sources = [regular(base, 'art/runtime/' + name(x)) for x in profile['runtime_sources']]
    require(len(sources) == len(set(sources)), 'Duplicate runtime source')
    includes = [base / n for n in INCLUDES] + [extra / 'external/cpu_features/include',
               extra / 'system/unwinding/libunwindstack/include', flags / 'include']
    for p in sources + includes:
        require(p.exists(), 'Missing runtime input: ' + str(p))
        require(not any(c in str(p) for c in '\n\r;"$'), 'Unsafe CMake path')
    output.write_text('set(RUNTIME_SOURCES\n' + ''.join(' "' + str(p) + '"\n' for p in sources) +
                      ')\nset(RUNTIME_INCLUDES\n' + ''.join(' "' + str(p) + '"\n' for p in includes) + ')\n')
    return len(sources)


class Commands:
    def __init__(self, output, report):
        self.output, self.report = output, report
        (output / 'logs').mkdir()

    def run(self, label, args, *, env=None, timeout=1800, expected=0):
        args = [str(x) for x in args]
        env = dict(os.environ if env is None else env)
        for variable in ('LD_PRELOAD', 'LD_AUDIT'):
            env.pop(variable, None)
        index = len(self.report['commands'])
        record = {'label': label, 'argv': args, 'exit_code': None}
        self.report['commands'].append(record)
        logs = [self.output / 'logs' / f'{index:02d}-{label}.{s}.log' for s in ('stdout', 'stderr')]
        handles = [x.open('xb') for x in logs]
        p = None
        sel = None
        problem = None
        started = time.monotonic()
        try:
            p = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env,
                                 cwd=self.output, start_new_session=True)
            sel = selectors.DefaultSelector()
            totals = [0, 0]
            for i, pipe in enumerate((p.stdout, p.stderr)):
                os.set_blocking(pipe.fileno(), False)
                sel.register(pipe, selectors.EVENT_READ, i)
            deadline = started + timeout
            while sel.get_map() or p.poll() is None:
                require(time.monotonic() < deadline, 'Command timeout: ' + label)
                for key, _ in sel.select(min(0.2, max(0, deadline - time.monotonic()))):
                    block = os.read(key.fileobj.fileno(), 65536)
                    if not block:
                        sel.unregister(key.fileobj)
                        key.fileobj.close()
                        continue
                    i = key.data
                    totals[i] += len(block)
                    require(totals[i] <= MAX_LOG, 'Command output budget exceeded: ' + label)
                    handles[i].write(block)
            record['exit_code'] = p.wait(timeout=2)
        except Exception as exc:
            problem = exc
            if p is not None:
                try:
                    os.killpg(p.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                p.wait(timeout=5)
                record['exit_code'] = p.returncode
        finally:
            if sel is not None:
                sel.close()
            if p is not None:
                for pipe in (p.stdout, p.stderr):
                    if pipe is not None:
                        pipe.close()
            for h in handles:
                h.close()
            record['seconds'] = round(time.monotonic() - started, 3)
            for stream, path in zip(('stdout', 'stderr'), logs):
                record[stream] = {'file': str(path.relative_to(self.output)), 'bytes': path.stat().st_size,
                                  'sha256': file_hash(path)}
        if problem:
            record['error'] = str(problem)
            raise problem
        require(record['exit_code'] == expected,
                f'{label}: expected exit {expected}, got {record["exit_code"]}; see {logs[1]}')
        return logs[0].read_bytes(), logs[1].read_bytes()


def executable(value):
    p = Path(shutil.which(value) or value).absolute()
    require(p.is_file() and os.access(p, os.X_OK), 'Missing executable: ' + value)
    require(not any(c in str(p) for c in '\n\r;"$'), 'Unsafe tool path')
    return p


def validate_probe(result):
    require(isinstance(result, dict) and result.get('status') == 'real-art-java-executed', 'Probe status mismatch')
    for key in ('vm_created', 'vm_destroyed', 'array_hash_checked', 'java_exception_checked',
                'thread_joined', 'thread_result_checked', 'gc_requested'):
        require(result.get(key) is True, 'Probe did not confirm: ' + key)
    for key, expected in (('answer', 42), ('dynamic_add_cases', 4), ('allocated_bytes', 67108864),
                          ('jni_non_instantiable_cases', 3)):
        require(type(result.get(key)) is int and result[key] == expected, 'Probe result mismatch: ' + key)
    require(result.get('android_activity_started') is False and result.get('windows_runtime') is False,
            'Unexpected probe platform/scope claim')



def build_worker(java_root, java_report, output, commands, report):
    """Compile only our test class; Android's source-built image is compile-only."""
    source = regular(REPO / 'samples/art-vm', 'ManagedWorker.java')
    worker = output / 'managed-worker'
    worker.mkdir()
    frozen_source = worker / source.name
    frozen_source.write_bytes(source.read_bytes())
    compilers = java_report['compilers']
    selected = {}
    for key in ('javac', 'java'):
        row = compilers[key]
        tool = executable(row['path'])
        require(file_hash(tool) == row['sha256'], 'Java compiler changed: ' + key)
        selected[key] = tool
    d8 = regular(java_root, 'tools/r8.jar')
    lock = read_json(REPO / 'art/vm/java-inputs.lock.json')
    d8_lock = next(x for x in lock['files'] if x['id'] == 'd8')
    require(file_hash(d8) == d8_lock['sha256'], 'Pinned D8 hash mismatch')
    core = regular(java_root, 'core-all.classes.jar')
    require(core.stat().st_size <= MAX_FILE, 'Oversize compile-only core classes')
    image = java_root / 'bootstrap/system'
    require(image.is_dir() and not image.is_symlink(), 'Missing source-built compile image')
    image_rows = []
    for path in sorted(image.rglob('*')):
        require(not path.is_symlink(), 'Symlink in compile-only image')
        if path.is_file():
            rel = name(path.relative_to(image).as_posix())
            image_rows.append({'file': rel, 'bytes': path.stat().st_size, 'sha256': file_hash(path)})
    rows_check(image_rows)
    image_copy = worker / 'compile-system'
    materialize(image, image_rows, image_copy)
    core_copy = worker / 'compile-core-all.jar'
    core_copy.write_bytes(core.read_bytes())
    classes = worker / 'classes'
    classes.mkdir()
    env = os.environ.copy()
    for key in ('JAVA_TOOL_OPTIONS', '_JAVA_OPTIONS', 'JDK_JAVA_OPTIONS', 'CLASSPATH', 'LD_PRELOAD', 'LD_AUDIT'):
        env.pop(key, None)
    env['LD_LIBRARY_PATH'] = str(selected['java'].resolve().parent.parent / 'lib') + (':' + env['LD_LIBRARY_PATH'] if env.get('LD_LIBRARY_PATH') else '')
    commands.run('managed-worker-javac', [selected['javac'], '--system', image_copy,
                 '-source', '21', '-target', '21', '-XDstringConcat=inline', '-proc:none',
                 '-implicit:none', '-d', classes, frozen_source], env=env, timeout=120)
    emitted = sorted(classes.rglob('*.class'))
    require([x.relative_to(classes).as_posix() for x in emitted] == ['com/androdos/artvm/ManagedWorker.class'],
            'Managed worker compilation emitted unexpected classes')
    classjar = worker / 'worker.classes.jar'
    with zipfile.ZipFile(classjar, 'x', compression=zipfile.ZIP_STORED) as z:
        info = zipfile.ZipInfo('com/androdos/artvm/ManagedWorker.class', (1980, 1, 1, 0, 0, 0))
        z.writestr(info, emitted[0].read_bytes())
    dex = worker / 'dex'
    dex.mkdir()
    commands.run('managed-worker-d8', [selected['java'], '-Xmx512m', '-cp', d8, 'com.android.tools.r8.D8',
                 '--release', '--min-api', '26', '--lib', core_copy, '--output', dex, classjar], env=env, timeout=120)
    require([x.name for x in dex.iterdir()] == ['classes.dex'], 'Unexpected managed worker D8 output')
    spec = importlib.util.spec_from_file_location('androdos_java_verifier', REPO / 'scripts/art-vm-java.py')
    verifier = importlib.util.module_from_spec(spec)
    previous_bytecode_setting = sys.dont_write_bytecode
    try:
        sys.dont_write_bytecode = True
        spec.loader.exec_module(verifier)
    finally:
        sys.dont_write_bytecode = previous_bytecode_setting
    definitions = verifier.dex_classes((dex / 'classes.dex').read_bytes())
    require(definitions == ['Lcom/androdos/artvm/ManagedWorker;'], 'Managed worker DEX class proof failed')
    jar = worker / 'managed-worker.jar'
    with zipfile.ZipFile(jar, 'x', compression=zipfile.ZIP_STORED) as z:
        z.writestr(zipfile.ZipInfo('classes.dex', (1980, 1, 1, 0, 0, 0)), (dex / 'classes.dex').read_bytes())
    report['managed_worker'] = {
        'source': 'samples/art-vm/ManagedWorker.java', 'source_sha256': file_hash(frozen_source),
        'file': str(jar.relative_to(output)), 'sha256': file_hash(jar),
        'javac_sha256': file_hash(selected['javac']), 'java_sha256': file_hash(selected['java']),
        'd8_sha256': file_hash(d8), 'compile_core_sha256': file_hash(core_copy),
        'compile_system_manifest_sha256': digest(canonical(image_rows)),
        'compile_system_files': len(image_rows), 'runtime_class_descriptors': sorted(definitions),
        'compile_dependencies_in_runtime': False}
    return jar



def verify_compile_contract(build, contract):
    require(contract.get('automatic_stack_initialization') == 'zero' and
            contract.get('required_c_and_cxx_flag') == '-ftrivial-auto-var-init=zero',
            'Unsupported original C/C++ compiler contract')
    path = regular(build, 'compile_commands.json')
    units = read_json(path)
    require(isinstance(units, list) and 0 < len(units) <= MAX_MEMBERS, 'Invalid native compile database')
    checked, assembly = 0, 0
    for unit in units:
        suffix = Path(unit['file']).suffix
        if suffix.lower() == '.s':
            assembly += 1
            continue
        require(suffix in ('.c', '.cc', '.cpp', '.cxx', '.C'), 'Unknown native compilation language: ' + unit['file'])
        argv = unit.get('arguments')
        if argv is None:
            argv = shlex.split(unit['command'])
        require(isinstance(argv, list) and all(isinstance(x, str) for x in argv), 'Invalid native compiler arguments')
        flags = [x for x in argv if x.startswith('-ftrivial-auto-var-init=')]
        require(flags and all(x == contract['required_c_and_cxx_flag'] for x in flags),
                'Native unit violates original zero initialization: ' + unit['file'])
        require(not any(x.startswith(('-ftrivial-auto-var-init-stop-after=', '-ftrivial-auto-var-init-max-size=')) for x in argv),
                'Native unit limits automatic zero initialization: ' + unit['file'])
        checked += 1
    require(checked > 0, 'No C/C++ compilation units verified')
    return {'automatic_stack_initialization': 'zero', 'zero_init_verified': True,
            'c_and_cxx_units': checked, 'assembly_units_exempt': assembly,
            'compile_commands_sha256': file_hash(path)}



def validate_palette_smoke(result):
    require(isinstance(result, dict) and result.get('status') == 'linux-host-palette-verified',
            'Linux host palette smoke status mismatch')
    require(type(result.get('checks')) is int and result['checks'] == 15, 'Incomplete Linux host palette checks')
    for key in ('kernel_nice_verified', 'errno_propagated', 'unsupported_preserved'):
        require(result.get(key) is True, 'Linux host palette check missing: ' + key)
    require(type(result.get('priority_raise_denied')) is bool, 'Missing actual OS priority permission result')


def validate_origin(stderr, expected):
    prefix = 'ANDRODOS_LIBART_ORIGIN='
    origins = [line[len(prefix):] for line in stderr.decode('utf-8', 'replace').splitlines() if line.startswith(prefix)]
    require(len(origins) == 1, 'Probe must report exactly one actual JNI_CreateJavaVM library origin')
    actual = Path(origins[0])
    require(actual.is_absolute() and actual.resolve(strict=True) == expected.resolve(strict=True),
            'Probe loaded libart outside the freshly built output')
    return {'file': str(expected), 'sha256': file_hash(expected)}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for flag in ('output', 'snapshot', 'extra-snapshot', 'foundation', 'java-build', 'fixtures', 'cc', 'cxx', 'rustc'):
        p.add_argument('--' + flag, required=True)
    p.add_argument('--jobs', type=int, default=2)
    p.add_argument('--verify-inputs-only', action='store_true', help='Verify hashes only; do not compile or claim VM execution')
    a = p.parse_args()
    requested_output = Path(a.output).absolute()
    require(not requested_output.exists() and not requested_output.is_symlink(),
            'Output must be fresh: ' + str(requested_output))
    output = requested_output.resolve()
    roots = {}
    for key in ('snapshot', 'extra_snapshot', 'foundation', 'java_build', 'fixtures'):
        requested = Path(getattr(a, key)).absolute()
        require(not requested.is_symlink(), 'Symlink input directory: ' + str(requested))
        root = requested.resolve()
        require(output != root and not output.is_relative_to(root) and not root.is_relative_to(output),
                'Output and input directories overlap')
        roots[key] = root
    require(not any(c in str(output) for c in '\n\r;"$:'), 'Unsafe output path')
    output.mkdir(parents=True)
    report = {'status': 'failed', 'vm_created': False, 'java_executed': False, 'apk_executed': False,
              'android_activity_started': False, 'windows_runtime': False, 'appcontainer': False,
              'scope': 'Linux x64 original ART JNI interpreter; locally built trusted Java fixture only',
              'arbitrary_apk_supported': False, 'compiler_linked': False, 'zero_init_verified': False,
              'automatic_stack_initialization': None, 'commands': [],
              'elf_hardening_verified': False,
              'builder_sha256': file_hash(Path(__file__))}
    try:
        require(platform.system() == 'Linux' and platform.machine().lower() in ('x86_64', 'amd64'), 'Linux x64 required')
        require(1 <= a.jobs <= 128, 'Invalid job count')
        for root in roots.values():
            require(output != root and not output.is_relative_to(root) and not root.is_relative_to(output),
                    'Output and input directories overlap')
            require(root.is_dir() and not root.is_symlink(), 'Invalid input directory: ' + str(root))
        contract = read_json(REPO / 'art/vm/build-contract.json')
        lock = read_json(REPO / 'art/vm/manifest-lock.json')
        base_rows, base_hash = snapshot(roots['snapshot'], lock['base'])
        extra_rows, extra_hash = snapshot(roots['extra_snapshot'], lock['extra'])
        fr, foundation_rows = foundation(roots['foundation'])
        jr, java_rows, generated = java_inputs(roots['java_build'])
        expected_art = read_json(REPO / 'art/link/source-profile.json')['art_commit']
        require(fr.get('art_commit') == jr.get('art_commit') ==
                read_json(REPO / 'art/vm/source-profile.json')['art_commit'] == expected_art,
                'Foundation/Java/runtime ART source revision mismatch')
        fixture_report, fixture_rows = fixtures(roots['fixtures'])
        flag_report = read_json(regular(roots['snapshot'], 'generated-flags/report.json'))
        require(flag_report.get('mode') == 'production' and flag_report.get('default_permission') == 'read_only',
                'Native flags must be production/read_only')
        flag_rows = rows_check(flag_report['files'])
        require({x['file'] for x in flag_rows} == {
            'generated-flags/com_android_art_flags.cc', 'generated-flags/include/com_android_art_flags.h',
            'generated-flags/flags.cache', 'generated-flags/generator-0.log', 'generated-flags/generator-1.log'},
            'Unexpected generated native flags member set')
        java_flags = {x['file']: x for x in generated}
        for suffix in ('com_android_art_flags.cc', 'include/com_android_art_flags.h'):
            native = next((x for x in flag_rows if x['file'].endswith('/' + suffix) or x['file'] == suffix), None)
            require(native is not None, 'Missing generated native flag source: ' + suffix)
            require(native['sha256'] == java_flags['generated/art/cpp/' + suffix]['sha256'],
                    'Native/Java ART flags disagree')
        provenance = {}
        for rel in ('art/vm/manifest-lock.json', 'art/vm/build-contract.json', 'art/vm/host-patches.json',
                    'art/vm/security-backports.json', 'scripts/art-vm-elf.py', 'art/vm/source-profile.json',
                    'art/vm/compiler-source-profile.json', 'art/vm/java-source-profile.json', 'art/vm/java-inputs.lock.json'):
            provenance[rel] = file_hash(REPO / rel)
        report['foundation_libraries'] = [{k: x[k] for k in ('file', 'bytes', 'sha256', 'elf_machine')} for x in foundation_rows]
        report['java_libraries'] = [{k: x[k] for k in ('name', 'file', 'bytes', 'sha256', 'class_files', 'all_javac_classes_retained')} for x in java_rows]
        report['inputs'] = {'base_manifest_sha256': base_hash, 'extra_manifest_sha256': extra_hash,
                            'foundation_report_sha256': file_hash(roots['foundation'] / 'report.json'),
                            'java_report_sha256': file_hash(roots['java_build'] / 'java-build-report.json'),
                            'fixture_manifest_sha256': file_hash(roots['fixtures'] / 'manifest.json'),
                            'repository_profiles': provenance, 'art_commit': fr['art_commit'],
                            'fixture_certificate_sha256': fixture_report['certificate_sha256'],
                            'fixture_sources': fixture_report['sources']}
        # Verify the full source trees even in the read-only mode.
        if a.verify_inputs_only:
            for root, rows in ((roots['snapshot'], base_rows), (roots['extra_snapshot'], extra_rows)):
                for row in rows:
                    verified_bytes(root, row)
            for row in flag_rows:
                verified_bytes(roots['snapshot'], row)
            report['host_patches'] = patch_sources(roots['snapshot'] / 'source',
                                                   roots['extra_snapshot'] / 'source', write=False)
            report['security_backports'] = patch_sources(roots['snapshot'] / 'source',
                roots['extra_snapshot'] / 'source', security=True, write=False)
            report['status'] = 'inputs-verified-only'
            return 0
        materialize(roots['snapshot'], base_rows, output / 'compiled-inputs')
        base = output / 'compiled-source'
        (output / 'compiled-inputs/source').rename(base)
        materialize(roots['extra_snapshot'], extra_rows, output / 'extra-inputs')
        extra = output / 'extra-inputs/source'
        materialize(roots['snapshot'], flag_rows, output / 'native-flags')
        # The flag producer records paths relative to the snapshot root.
        flags = output / 'native-flags/generated-flags'
        require((flags / 'include/com_android_art_flags.h').is_file(), 'Unexpected generated flag layout')
        report['host_patches'] = patch_sources(base, extra)
        report['security_backports'] = patch_sources(base, extra, security=True)
        report['runtime_app_image_path_exercised'] = False
        materialize(roots['foundation'], foundation_rows, output / 'foundation')
        materialize(roots['java_build'], java_rows, output / 'java')
        materialize(roots['fixtures'], fixture_rows, output / 'fixtures')
        cc, cxx, rustc = (executable(getattr(a, x)) for x in ('cc', 'cxx', 'rustc'))
        cmake, ninja, readelf = (executable(x) for x in ('cmake', 'ninja', 'readelf'))
        commands = Commands(output, report)
        report['tools'] = {}
        for label, tool, arg in (('cc', cc, '--version'), ('cxx', cxx, '--version'),
                                  ('rustc', rustc, '-vV'), ('cmake', cmake, '--version'), ('ninja', ninja, '--version'),
                                  ('readelf', readelf, '--version')):
            stdout, _ = commands.run('version-' + label, [tool, arg], timeout=30)
            report['tools'][label] = {'file': str(tool), 'sha256': file_hash(tool),
                                      'version': stdout.decode('utf-8', 'replace').strip()}
            if label in ('cc', 'cxx'):
                require('clang version 19.' in stdout.decode('utf-8', 'replace'), 'Clang 19 required')
        worker_jar = build_worker(roots['java_build'], jr, output, commands, report)
        rust = output / 'rust'
        rust.mkdir()
        common = ['--edition=2015', '-C', 'opt-level=2', '-C', 'panic=abort', '-C', 'relocation-model=pic']
        commands.run('rust-demangle', [rustc, '--crate-name', 'rustc_demangle', '--crate-type', 'rlib',
                     *common, '-C', 'metadata=androdos_art_vm_demangle', '--cfg', 'feature="std"',
                     extra / 'external/rustc-demangle/src/lib.rs', '-o', rust / 'librustc_demangle.rlib'])
        demangle = rust / 'librustc_demangle_static.a'
        commands.run('rust-demangle-capi', [rustc, '--crate-name', 'rustc_demangle_static', '--crate-type', 'staticlib',
                     *common, '-C', 'metadata=androdos_art_vm_demangle_capi', '--extern',
                     'rustc_demangle=' + str(rust / 'librustc_demangle.rlib'),
                     extra / 'external/rustc-demangle-capi/src/lib.rs', '-o', demangle])
        build = output / 'build'
        build.mkdir()
        report['runtime_source_count'] = source_lists(base, extra, flags, build / 'source-lists.cmake')
        # Freeze the reviewed CMake/probe bundle so edits to the checkout cannot change an in-flight build.
        config = output / 'configuration'
        config.mkdir()
        bundle = []
        for path in sorted((REPO / 'art/vm').iterdir()):
            if path.is_file() and (path.suffix in ('.cmake', '.cc', '.py', '.json') or path.name == 'CMakeLists.txt'):
                data = path.read_bytes()
                (config / path.name).write_bytes(data)
                bundle.append({'file': path.name, 'sha256': digest(data), 'bytes': len(data)})
        report['configuration_bundle'] = bundle
        elf_source = regular(REPO / 'scripts', 'art-vm-elf.py')
        frozen_elf = config / 'elf-verifier.py'
        frozen_elf.write_bytes(elf_source.read_bytes())
        report['elf_verifier_sha256'] = file_hash(frozen_elf)
        report['configuration_bundle'].append({'file': frozen_elf.name,
            'sha256': file_hash(frozen_elf), 'bytes': frozen_elf.stat().st_size})
        commands.run('cmake-configure', [cmake, '-G', 'Ninja', '-S', config, '-B', build,
                     '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_C_COMPILER=' + str(cc),
                     '-DCMAKE_ASM_COMPILER=' + str(cc), '-DCMAKE_CXX_COMPILER=' + str(cxx),
                     '-DCMAKE_CXX_FLAGS=-stdlib=libc++',
                     '-DAOSP_SOURCE=' + str(base), '-DEXTRA_SOURCE=' + str(extra),
                     '-DFOUNDATION_BUILD=' + str(output / 'foundation/build'),
                     '-DRUST_DEMANGLE_LIBRARY=' + str(demangle)])
        report['native_compilation_contract'] = verify_compile_contract(build, contract)
        commands.run('cmake-build', [cmake, '--build', build, '--target', 'art_vm', 'vm-probe',
                                     'java_native_closure', 'palette_vm_smoke', '--parallel', str(a.jobs)], timeout=7200)
        require(verify_compile_contract(build, contract) == report['native_compilation_contract'],
                'Native compilation database changed during build')
        dynamic, _ = commands.run('probe-dynamic', [readelf, '-d', build / 'vm-probe'], timeout=30)
        needed = re.findall(r'\(NEEDED\).*?\[([^]]+)\]', dynamic.decode())
        require('libart.so' in needed, 'Probe does not dynamically require the built original libart.so')
        require(not any(x.startswith('libstdc++') for x in needed), 'Probe must use libc++, not libstdc++')
        report['probe_needed_libraries'] = needed
        report['probe_sha256'] = file_hash(build / 'vm-probe')
        backend = regular(build, 'libartpalette-system.so')
        backend_source = regular(config, 'palette-host-vm.cc')
        report['palette_backend'] = {
            'kind': 'AndroDos Linux VM-host tracing and real getpriority/setpriority adapter',
            'android_system_palette': False, 'windows_backend': False,
            'file': str(backend.relative_to(output)), 'sha256': file_hash(backend),
            'source': str(backend_source.relative_to(output)), 'source_sha256': file_hash(backend_source),
            'priority_smoke_passed': False}
        report['automatic_stack_initialization'] = 'zero'
        report['zero_init_verified'] = True
        report['compiler_linked'] = True
        report['libraries'] = [{'file': str(x.relative_to(output)), 'bytes': x.stat().st_size,
                                'sha256': file_hash(x)} for x in sorted(build.glob('*.so'))]
        elf_spec = importlib.util.spec_from_file_location('androdos_elf_verifier', frozen_elf)
        elf_verifier = importlib.util.module_from_spec(elf_spec)
        elf_spec.loader.exec_module(elf_verifier)
        report['elf_hardening'] = []
        elf_env = dict(os.environ, LC_ALL='C')
        for group, directory in (('runtime', build), ('foundation', output / 'foundation/build')):
            for library in sorted(directory.glob('*.so')):
                raw_elf, _ = commands.run('elf-' + group + '-' + library.name,
                    [readelf, '--wide', '--program-headers', '--dynamic', library],
                    env=elf_env, timeout=30)
                row = elf_verifier.verify(raw_elf.decode('utf-8', 'strict'),
                                          str(library.relative_to(output)))
                row['sha256'] = file_hash(library)
                report['elf_hardening'].append(row)
        require(len(report['elf_hardening']) == len(report['libraries']) + len(foundation_rows),
                'Incomplete ELF hardening evidence')
        report['elf_hardening_verified'] = True
        require((build / 'libart.so').is_file() and (build / 'vm-probe').is_file(), 'Missing native build outputs')
        report['rust_demangle_sha256'] = file_hash(demangle)
        # Real AOSP ICU data is mandatory, not the zero-data stub or generated substitute.
        data_path = 'source/external/icu/icu4c/source/stubdata/icudt76l.dat'
        data_row = next((x for x in extra_rows if x['file'] == data_path), None)
        require(data_row is not None and data_row['bytes'] > 1024 * 1024, 'Missing original ICU data')
        icu_data = verified_bytes(roots['extra_snapshot'], data_row)
        layout = output / 'runtime'
        env = os.environ.copy()
        for key, relative in (('ANDROID_DATA', 'data'), ('ANDROID_TZDATA_ROOT', 'tzdata'),
                              ('ANDROID_I18N_ROOT', 'i18n'), ('ANDROID_ROOT', 'system'), ('ART_ROOT', 'art')):
            dest = layout / relative
            dest.mkdir(parents=True)
            env[key] = str(dest)
        env['ANDROID_ART_ROOT'] = env['ART_ROOT']
        for relative in ('data/dalvik-cache/x86_64', 'system/framework', 'system/lib64', 'art/javalib', 'art/lib64', 'i18n/etc/icu'):
            (layout / relative).mkdir(parents=True, exist_ok=True)
        (layout / 'i18n/etc/icu/icudt76l.dat').write_bytes(icu_data)
        env['LD_LIBRARY_PATH'] = str(build) + ':' + str(output / 'foundation/build') + (':' + env['LD_LIBRARY_PATH'] if env.get('LD_LIBRARY_PATH') else '')
        for key in ('JAVA_TOOL_OPTIONS', '_JAVA_OPTIONS', 'JDK_JAVA_OPTIONS', 'LD_PRELOAD', 'LD_AUDIT', 'CLASSPATH', 'BOOTCLASSPATH'):
            env.pop(key, None)
        bcp = ':'.join(str(output / 'java' / x['file']) for x in java_rows)
        app = output / 'fixtures/java-fixture.apk'
        app_classpath = str(app) + ':' + str(worker_jar)
        report['runtime_environment'] = {k: env[k] for k in ('ANDROID_DATA', 'ANDROID_TZDATA_ROOT', 'ANDROID_I18N_ROOT', 'ANDROID_ROOT', 'ART_ROOT', 'ANDROID_ART_ROOT', 'LD_LIBRARY_PATH')}
        report['bootclasspath'] = bcp
        report['app_classpath'] = {'file': str(app.relative_to(output)), 'sha256': file_hash(app)}
        report['icu_data'] = {'file': 'runtime/i18n/etc/icu/icudt76l.dat', 'sha256': digest(icu_data), 'bytes': len(icu_data)}
        smoke_stdout, _ = commands.run('palette-priority-smoke', [regular(build, 'palette_vm_smoke')], env=env, timeout=30)
        smoke = json.loads(smoke_stdout.decode('utf-8'))
        validate_palette_smoke(smoke)
        report['palette_backend']['priority_smoke_passed'] = True
        report['palette_backend']['priority_smoke'] = smoke
        report['palette_backend']['priority_smoke_sha256'] = file_hash(build / 'palette_vm_smoke')
        stdout, stderr = commands.run('vm-positive', [build / 'vm-probe', bcp, app_classpath], env=env, timeout=120)
        report['loaded_libart'] = validate_origin(stderr, build / 'libart.so')
        result = json.loads(stdout.decode('utf-8'))
        validate_probe(result)
        report['probe'] = result
        missing = output / 'fixtures/nonexistent-app.apk'
        require(not missing.exists(), 'Missing-app negative baseline already exists')
        _, stderr = commands.run('vm-negative-missing', [build / 'vm-probe', bcp, str(missing) + ':' + str(worker_jar)], env=env, timeout=120, expected=2)
        validate_origin(stderr, build / 'libart.so')
        bad = output / 'fixtures/corrupted-app.jar'
        original = (output / 'fixtures/classes.dex').read_bytes()
        with zipfile.ZipFile(app) as z:
            with z.open('classes.dex') as f:
                apk_dex = f.read(len(original) + 1)
        require(apk_dex == original, 'Signed APK and verified DEX fixture disagree')
        require(original.startswith(b'dex\n'), 'Trusted APK missing real DEX')
        corrupted = b'BAD!' + original[4:]
        with zipfile.ZipFile(bad, 'x', compression=zipfile.ZIP_STORED) as z:
            z.writestr('classes.dex', corrupted)
        _, stderr = commands.run('vm-negative-corrupted', [build / 'vm-probe', bcp, str(bad) + ':' + str(worker_jar)], env=env, timeout=120, expected=2)
        validate_origin(stderr, build / 'libart.so')
        report['negative_tests'] = [{'case': 'missing-app-classpath', 'expected_exit': 2, 'passed': True},
                                    {'case': 'corrupted-dex-app-classpath', 'expected_exit': 2, 'passed': True,
                                     'sha256': file_hash(bad)}]
        require(report['palette_backend']['priority_smoke_passed'] is True, 'Linux host palette priority smoke missing')
        # Set success only after both the real JNI execution and exact negative outcomes.
        report.update(status='real-art-java-executed-and-negative-tested', vm_created=True, java_executed=True)
        return 0
    except Exception as exc:
        report['error'] = str(exc)
        print(str(exc), file=sys.stderr)
        return 1
    finally:
        (output / 'report.json').write_text(json.dumps(report, indent=2) + '\n')


if __name__ == '__main__':
    sys.exit(main())
