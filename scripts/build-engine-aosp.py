"""Compile selected, hash-verified AOSP algorithms against explicit port seams."""
from pathlib import Path
import hashlib
import json
import re
import shutil
import subprocess

root = Path(__file__).resolve().parents[1]
output = root / 'artifacts/engine-fixtures'
cache = root / 'artifacts/aosp-source-cache/bionic'
package = output / 'aosp'
package.mkdir(exist_ok=True)
lock = json.loads((root / 'engine/aosp-sources.lock.json').read_text())
bionic = next(p for p in lock['projects'] if p['name'] == 'bionic')
specs = {f['path']: f for f in bionic['files']}
selected = ['libc/bionic/__cxa_guard.cpp', 'libc/bionic/pthread_once.cpp',
            'libc/include/bits/pthread_types.h', 'libc/include/pthread.h', 'libc/private/bionic_futex.h',
            'libc/bionic/pthread_mutex.cpp', 'libc/bionic/pthread_cond.cpp',
            'libc/private/bionic_constants.h', 'libc/private/bionic_time_conversions.h',
            'libc/kernel/uapi/linux/time.h', 'libc/include/bits/timespec.h',
            'libc/bionic/pthread_key.cpp', 'libc/private/bionic_defs.h', 'libc/private/bionic_tls.h',
            'libc/include/limits.h', 'libc/include/bits/posix_limits.h',
            'libc/bionic/pthread_internal.h', 'libc/bionic/pthread_exit.cpp']
sources = {}
for name in selected:
    path = cache / name
    data = path.read_bytes()
    assert len(data) == specs[name]['bytes'] and hashlib.sha256(data).hexdigest() == specs[name]['sha256']
    destination = package / 'sources' / name
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_bytes(data)  # Exact source bytes, including upstream notices.
    sources[name] = path
assert re.search(r'typedef\s+int\s+pthread_once_t\s*;', sources[selected[2]].read_text())
assert re.search(r'#define\s+PTHREAD_ONCE_INIT\s+0\s', sources[selected[3]].read_text())
assert '#define PTHREAD_KEYS_MAX 128' in sources['libc/include/limits.h'].read_text()
assert re.search(r'#define\s+_POSIX_THREAD_DESTRUCTOR_ITERATIONS\s+4', sources['libc/include/bits/posix_limits.h'].read_text())
assert 'uintptr_t seq;' in sources['libc/private/bionic_tls.h'].read_text()
assert 'BIONIC_PTHREAD_KEY_RESERVED_COUNT' in sources['libc/private/bionic_tls.h'].read_text()
for name in ['Apache-2.0.txt' , 'UPSTREAM-NOTICES.txt']:
    shutil.copyfile(root / 'engine/aosp' / name, package / name)
upstream_include = root / 'artifacts/aosp-upstream-include'
for source, destination in [('libc/include/bits/pthread_types.h', 'bits/pthread_types.h'),
                            ('libc/include/bits/timespec.h', 'bits/timespec.h'),
                            ('libc/private/bionic_constants.h', 'private/bionic_constants.h'),
                            ('libc/private/bionic_time_conversions.h', 'private/bionic_time_conversions.h'),
                            ('libc/private/bionic_defs.h', 'private/bionic_defs.h')]:
    path = upstream_include / destination; path.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(sources[source], path)
component_paths = [selected[i] for i in [0, 1, 5, 6, 11]]
mutex_names = ['mutex_init', 'mutex_destroy', 'mutex_lock', 'mutex_trylock', 'mutex_unlock', 'mutex_timedlock',
               'mutex_timedlock_monotonic_np', 'mutex_clocklock', 'mutexattr_setpshared', 'mutexattr_setprotocol']
cond_names = ['cond_init', 'cond_destroy', 'cond_wait', 'cond_timedwait', 'cond_timedwait_monotonic_np',
              'cond_clockwait', 'cond_signal', 'cond_broadcast', 'condattr_setpshared']
manifest = json.loads((output / 'manifest.json').read_text())
reports = []
compiler_version = subprocess.check_output(['clang++-18', '--version'], text=True)
for arch, target in [('x64', 'x86_64-linux-android35'), ('arm64', 'aarch64-linux-android35')]:
    directory = output / arch
    objects = root / 'artifacts/aosp-objects' / arch
    objects.mkdir(parents=True, exist_ok=True)
    arch_flags = ['-mno-red-zone'] if arch == 'x64' else ['-ffixed-x18', '-mno-outline-atomics']
    common = [f'--target={target}', '-O2', '-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-fPIC',
              '-fno-emulated-tls', '-ftls-model=global-dynamic', *arch_flags]
    includes = ['-I' + str(root / 'engine/aosp/compat'), '-I' + str(upstream_include), '-I' + str(root / 'engine/include')]
    cxx = ['clang++-18', *common, '-std=c++17', '-fno-exceptions', '-fno-rtti']
    cc = ['clang-18', *common, '-std=c11']
    link = ['clang++-18', f'--target={target}', '-nostdlib', '-shared', '-fuse-ld=lld', '-Wl,--hash-style=sysv',
            '-Wl,--pack-dyn-relocs=none', '-Wl,-z,max-page-size=4096', '-Wl,-z,now', '-Wl,-z,relro']
    baseline = []
    for path in [sources[name] for name in component_paths]:
        command = [*cxx, '-fsyntax-only', str(path)]
        result = subprocess.run(command, capture_output=True, text=True)
        baseline.append({'source': str(path.relative_to(cache)), 'command': command, 'exit': result.returncode,
                         'stdout': result.stdout, 'stderr': result.stderr})
    commands = []
    def compile_file(source, name, cpp=True, extra=()):
        destination = objects / name
        if source in [sources[path] for path in component_paths]:
            # Quoted includes search the source's own directory before -I.
            # Keep reviewed full private headers out of the selected port build.
            staged = objects / 'upstream-compile' / source.name
            staged.parent.mkdir(exist_ok=True)
            shutil.copyfile(source, staged)
            assert staged.read_bytes() == source.read_bytes()
            source = staged
        command = [*(cxx if cpp else cc), *includes, *extra, '-c', str(source), '-o', str(destination)]
        subprocess.run(command, check=True)
        commands.append(command)
        return destination
    components = [compile_file(sources[selected[0]], 'cxa-guard.o'), compile_file(sources[selected[1]], 'pthread-once.o'),
                  compile_file(root / 'engine/aosp/futex_port.cpp', 'futex-port.o'),
                  compile_file(sources[selected[5]], 'pthread-mutex.o', True,
                               ['-Dpthread_' + name + '=androdos_upstream_' + name for name in mutex_names] + ['-Dsnprintf=androdos_trace_format']),
                  compile_file(sources[selected[6]], 'pthread-cond.o', True,
                               ['-Dpthread_' + name + '=androdos_upstream_' + name for name in cond_names]),
                  compile_file(root / 'engine/aosp/libc_port.cpp', 'libc-port.o'),
                  compile_file(root / 'engine/aosp/pthread_port.cpp', 'pthread-port.o'),
                  compile_file(sources['libc/bionic/pthread_key.cpp'], 'pthread-key.o'),
                  compile_file(root / 'engine/aosp/thread_port.cpp', 'thread-port.o')]
    library = directory / 'libandrodos_aosp_sync.so'
    command = [*link, *map(str, components), '-Wl,-soname,libandrodos_aosp_sync.so', '-Wl,--version-script=' + str(root / 'engine/aosp/exports.map'), '-o', str(library)]
    subprocess.run(command, check=True); commands.append(command)
    imports = subprocess.check_output(['readelf', '-W', '--dyn-syms', str(library)], text=True)
    undefined = sorted({parts[7] for line in imports.splitlines() if len(parts := line.split()) >= 8 and parts[6] == 'UND'})
    expected_imports = ['androdos_clock_ns', 'androdos_sync_storage', 'androdos_sync_wait', 'androdos_sync_wake', 'androdos_thread_self', 'androdos_thread_create', 'androdos_thread_join']
    if arch == 'x64': expected_imports += ['__tls_get_addr']
    assert undefined == sorted(expected_imports), undefined
    assert 'androdos_upstream_' not in imports, 'Private implementation symbols must not be exported'
    def record(path, purpose):
        manifest.append({'architecture': arch, 'file': str(path.relative_to(output)),
                         'sha256': hashlib.sha256(path.read_bytes()).hexdigest(), 'purpose': purpose})
        headers = subprocess.check_output(['readelf', '-W', '-h', '-l', '-d', '-r', '-s', str(path)], text=True)
        path.with_suffix('.readelf.txt').write_text(headers)
        return headers
    for obj in components:
        destination = package / 'objects' / arch / obj.name
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(obj, destination)
    compiler_guard_symbols = []
    record(library, 'Five unmodified pinned AOSP implementation sources, selected LP64 private non-PI port')
    shared_guest = compile_file(root / 'engine/fixtures/guest.c', 'guest.o', False, ['-DANDRODOS_AOSP_PROBE'])
    bridge = compile_file(root / 'engine/fixtures/aosp_guard_bridge.c', 'guard-test-bridge.o', False)
    for name, define in [('probe-aosp.so', None), ('probe-aosp-fault.so', 'ANDRODOS_AOSP_FAULT'),
                         ('probe-aosp-hang.so', 'ANDRODOS_AOSP_HANG')]:
        probe = compile_file(root / 'engine/fixtures/aosp_probe.cpp', name + '.o', True, ['-D' + define] if define else [])
        if define is None:
            symbols = subprocess.check_output(['readelf', '-W', '-s', str(probe)], text=True)
            compiler_guard_symbols = sorted({p[7] for line in symbols.splitlines() if len(p := line.split()) >= 8 and p[6] == 'UND' and p[7].startswith('__cxa_guard_')})
            assert compiler_guard_symbols == ['__cxa_guard_acquire', '__cxa_guard_release'], compiler_guard_symbols
        destination = directory / name
        command = [*link, str(shared_guest), str(bridge), str(probe), '-L' + str(directory), '-landrodos_aosp_sync', '-o', str(destination)]
        subprocess.run(command, check=True); commands.append(command)
        headers = record(destination, 'AOSP once/guard execution, contention, abort and compiler-generated static initialization')
        assert '__cxa_guard_acquire' in headers and 'pthread_once' in headers and '__emutls' not in headers
    sync_guest = compile_file(root / 'engine/fixtures/guest.c', 'sync-guest.o', False, ['-DANDRODOS_SYNC_PROBE'])
    for name, define in [('probe-sync.so', None), ('probe-sync-destroyed.so', 'ANDRODOS_SYNC_DESTROYED'),
                         ('probe-sync-hang.so', 'ANDRODOS_SYNC_HANG')]:
        probe = compile_file(root / 'engine/fixtures/sync_probe.cpp', name + '.o', True, ['-D' + define] if define else [])
        destination = directory / name
        command = [*link, str(sync_guest), str(probe), '-L' + str(directory), '-landrodos_aosp_sync', '-o', str(destination)]
        subprocess.run(command, check=True); commands.append(command)
        record(destination, 'AOSP mutex/condition contention, owner errors, clock deadlines and unsupported-mode rejection')
    thread_guest = compile_file(root / 'engine/fixtures/guest.c', 'thread-guest.o', False, ['-DANDRODOS_THREAD_PROBE'])
    for name, define in [('probe-thread.so', None), ('probe-thread-dtor-fault.so', 'ANDRODOS_THREAD_FAULT'),
                         ('probe-thread-dtor-hang.so', 'ANDRODOS_THREAD_HANG')]:
        probe = compile_file(root / 'engine/fixtures/thread_probe.cpp', name + '.o', True, ['-D' + define] if define else [])
        destination = directory / name
        command = [*link, str(thread_guest), str(probe), '-L' + str(directory), '-landrodos_aosp_sync', '-o', str(destination)]
        subprocess.run(command, check=True); commands.append(command)
        record(destination, 'AOSP pthread keys, limited default-joinable pthread port, key reuse and exit-destructor lifecycle')
    reports.append({'compiler_version': compiler_version, 'architecture': arch, 'target': target, 'upstream_commit': bionic['commit'],
                    'unmodified_sources': [{**specs[name], 'package_path': 'aosp/sources/' + name} for name in component_paths],
                    'baseline_without_port_headers': baseline, 'adapted_commands': commands,
                    'compiler_generated_guard_imports': compiler_guard_symbols,
                    'object_hashes': [{'file': 'aosp/objects/' + arch + '/' + p.name, 'sha256': hashlib.sha256(p.read_bytes()).hexdigest()} for p in components],
                    'library': str(library.relative_to(output)), 'library_sha256': hashlib.sha256(library.read_bytes()).hexdigest(),
                    'undefined_library_symbols': undefined, 'full_bionic_runtime_built': False, 'art_built': False,
                    'port_seams': ['compat/pthread.h with original LP64 types and explicit public wrappers for supported modes', 'compat/endian.h: build-only LE constants',
                                   'private futex port: private waits, absolute realtime/monotonic deadlines and wake-one/all',
                                   'pthread_port.cpp: validated storage, private non-PI modes, hidden renamed implementation entries',
                                   'thread_port.cpp: default joinable create/join/self/equal only; Windows stacks and resource IDs',
                                   'libc_port.cpp: key-only TLS view and cleanup callback, owner identity and errno TLS, clock translation, memset, target-SDK 35 fatal policy; tracing disabled'],
                    'status': 'compiled; execution results recorded separately by Windows smoke tests'})
(output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
(package / 'build-report.json').write_text(json.dumps(reports, indent=2) + '\n')
print('Pinned AOSP once/guard/mutex/condition/key components compiled for x64 and ARM64; full libc/ART not built')
