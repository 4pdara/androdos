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
            'libc/include/bits/pthread_types.h', 'libc/include/pthread.h', 'libc/private/bionic_futex.h']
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
for name in ['Apache-2.0.txt', 'UPSTREAM-NOTICES.txt']:
    shutil.copyfile(root / 'engine/aosp' / name, package / name)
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
    includes = ['-I' + str(root / 'engine/aosp/compat'), '-I' + str(root / 'engine/include')]
    cxx = ['clang++-18', *common, '-std=c++17', '-fno-exceptions', '-fno-rtti']
    cc = ['clang-18', *common, '-std=c11']
    link = ['clang++-18', f'--target={target}', '-nostdlib', '-shared', '-fuse-ld=lld', '-Wl,--hash-style=sysv',
            '-Wl,--pack-dyn-relocs=none', '-Wl,-z,max-page-size=4096', '-Wl,-z,now', '-Wl,-z,relro']
    baseline = []
    for path in [sources[selected[0]], sources[selected[1]]]:
        command = [*cxx, '-fsyntax-only', str(path)]
        result = subprocess.run(command, capture_output=True, text=True)
        baseline.append({'source': str(path.relative_to(cache)), 'command': command, 'exit': result.returncode,
                         'stdout': result.stdout, 'stderr': result.stderr})
    commands = []
    def compile_file(source, name, cpp=True, extra=()):
        destination = objects / name
        command = [*(cxx if cpp else cc), *includes, *extra, '-c', str(source), '-o', str(destination)]
        subprocess.run(command, check=True)
        commands.append(command)
        return destination
    components = [compile_file(sources[selected[0]], 'cxa-guard.o'), compile_file(sources[selected[1]], 'pthread-once.o'),
                  compile_file(root / 'engine/aosp/futex_port.cpp', 'futex-port.o')]
    library = directory / 'libandrodos_aosp_once.so'
    command = [*link, *map(str, components), '-Wl,-soname,libandrodos_aosp_once.so', '-o', str(library)]
    subprocess.run(command, check=True); commands.append(command)
    imports = subprocess.check_output(['readelf', '-W', '--dyn-syms', str(library)], text=True)
    undefined = sorted({parts[7] for line in imports.splitlines() if len(parts := line.split()) >= 8 and parts[6] == 'UND'})
    assert undefined == ['androdos_sync_wait', 'androdos_sync_wake'], undefined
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
    record(library, 'Two unmodified pinned AOSP source files, plus our documented private-futex port')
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
        command = [*link, str(shared_guest), str(bridge), str(probe), '-L' + str(directory), '-landrodos_aosp_once', '-o', str(destination)]
        subprocess.run(command, check=True); commands.append(command)
        headers = record(destination, 'AOSP once/guard execution, contention, abort and compiler-generated static initialization')
        assert '__cxa_guard_acquire' in headers and 'pthread_once' in headers and '__emutls' not in headers
    reports.append({'compiler_version': compiler_version, 'architecture': arch, 'target': target, 'upstream_commit': bionic['commit'],
                    'unmodified_sources': [{**specs[name], 'package_path': 'aosp/sources/' + name} for name in selected[:2]],
                    'baseline_without_port_headers': baseline, 'adapted_commands': commands,
                    'compiler_generated_guard_imports': compiler_guard_symbols,
                    'object_hashes': [{'file': 'aosp/objects/' + arch + '/' + p.name, 'sha256': hashlib.sha256(p.read_bytes()).hexdigest()} for p in components],
                    'library': str(library.relative_to(output)), 'library_sha256': hashlib.sha256(library.read_bytes()).hexdigest(),
                    'undefined_library_symbols': undefined, 'full_bionic_runtime_built': False, 'art_built': False,
                    'port_seams': ['compat/pthread.h: once-only ABI declarations', 'compat/endian.h: build-only LE constants',
                                   'compat/private/bionic_futex.h and futex_port.cpp: private untimed wait and wake-one/all'],
                    'status': 'compiled; execution results recorded separately by Windows smoke tests'})
(output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
(package / 'build-report.json').write_text(json.dumps(reports, indent=2) + '\n')
print('Pinned AOSP once/guard components compiled for x64 and ARM64; full libc/ART not built')
