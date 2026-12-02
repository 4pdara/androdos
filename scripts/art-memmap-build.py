#!/usr/bin/env python3
"""Build the original ART MemMap class with explicit native Windows platform adaptations."""
import argparse
import hashlib
import json
import re
import struct
from pathlib import Path, PurePosixPath
import shutil
import subprocess

p = argparse.ArgumentParser()
p.add_argument('--snapshot', required=True)
p.add_argument('--output', required=True)
a = p.parse_args()
repo = Path(__file__).resolve().parents[1]
snapshot = Path(a.snapshot).resolve()
source = snapshot / 'source'
out = Path(a.output).resolve()
out.mkdir(parents=True, exist_ok=True)
report = {'passed': False, 'art_vm': False, 'java_executed': False, 'commands': [], 'patches': []}
def save():
    (out / 'report.json').write_text(json.dumps(report, indent=2))
def sha(data):
    return hashlib.sha256(data).hexdigest()
def run(label, command):
    print(json.dumps(command), flush=True)
    result = subprocess.run(command, capture_output=True, text=True, timeout=120)
    (out / (label + '.log')).write_text(result.stdout + result.stderr)
    report['commands'].append({'case': label, 'command': command, 'exit': result.returncode})
    save()
    print(label + ': ' + str(result.returncode), flush=True)
    if result.returncode:
        print(result.stdout + result.stderr, flush=True)
        raise RuntimeError(label + ' failed')
save()
lock = json.loads((snapshot / 'source-inputs.lock.json').read_text())
if lock != json.loads((repo / 'art/source-inputs.lock.json').read_text()):
    raise ValueError('Wrong original-source lock')
rows = json.loads((snapshot / 'source-manifest.json').read_text())
seen = set()
for row in rows:
    name = row['file']
    path = PurePosixPath(name)
    if path.is_absolute() or path.as_posix() != name or '\\' in name or '..' in path.parts or name in seen:
        raise ValueError('Unsafe/duplicate source member')
    seen.add(name)
    member = snapshot.joinpath(*path.parts)
    if member.is_symlink() or not member.is_file():
        raise ValueError('Missing regular source: ' + name)
    data = member.read_bytes()
    if len(data) != row['bytes'] or sha(data) != row['sha256']:
        raise ValueError('Modified source: ' + name)
report['verified_source_files'] = len(rows)
original = source / 'art/libartbase/base/mem_map.cc'
data = original.read_bytes()
expected_blob = 'bdc3c3dc272484e18a4c5b54f9088770e599643a'
if hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest() != expected_blob:
    raise ValueError('Wrong pinned original MemMap bytes')
report['original_memmap_sha256'] = sha(data)
compiled = data.decode()
before = '#ifndef _WIN32\n  if (mprotect(base_begin_, base_size_, prot) == 0) {\n    prot_ = prot;\n    return true;\n  }\n#endif'
after = '  if (androdos_art_mprotect(base_begin_, base_size_, prot) == 0) {\n    prot_ = prot;\n    return true;\n  }'
if compiled.count(before) != 1:
    raise ValueError('Protect host patch drift')
compiled = compiled.replace(before, after)
before = '                          bool low_4gb) {\n#ifdef __LP64__'
after = '                          bool low_4gb) {\n#ifdef _WIN32\n  if (low_4gb) flags |= ANDRODOS_MAP_LOW4G;\n#endif\n#ifdef __LP64__'
if compiled.count(before) != 1:
    raise ValueError('Low-address host patch drift')
compiled = compiled.replace(before, after)
compiled = compiled.replace('#include "mem_map.h"', '#include "mem_map.h"\n#include "port.h"', 1)
report['patches'].append({'file': 'art/libartbase/base/mem_map.cc', 'original_sha256': sha(data),
                         'compiled_sha256': sha(compiled.encode()), 'changes': ['include native provider declaration',
                         'route original Protect to native Windows provider', 'preserve low_4gb on Windows LLP64']})
compiled_source = out / 'mem_map_windows_port.cc'
compiled_source.write_text(compiled)
includes = ['art', 'art/libartbase', 'art/libartbase/base', 'art/runtime', 'art/libdexfile',
            'system/libbase/include', 'system/logging/liblog/include',
            'external/fmtlib/include', 'libnativehelper/include_jni',
            'system/core/libcutils/include', 'system/core/libutils/include',
            'system/core/libsystem/include', 'system/libziparchive/include',
            'system/libziparchive/incfs_support/include',
            'system/unwinding/libunwindstack/include']
compiler = 'clang++-18'
report['compiler_version'] = subprocess.check_output([compiler, '--version'], text=True)
report['linker_driver_version'] = subprocess.check_output(['x86_64-w64-mingw32-g++', '--version'], text=True)
gcc_dir = Path(subprocess.check_output(['x86_64-w64-mingw32-g++', '-print-file-name=libstdc++.a'], text=True).strip()).parent
common = [compiler, '--target=x86_64-w64-windows-gnu', '--sysroot=/usr/x86_64-w64-mingw32',
          '-std=c++20', '-O2', '-DNDEBUG', '-D_FILE_OFFSET_BITS=64', '-DART_PAGE_SIZE_AGNOSTIC=1',
          '-DART_BASE_ADDRESS=0x70000000', '-DART_DEFAULT_GC_TYPE_IS_CMC',
          '-DART_USE_TLAB=1', '-DART_USE_GENERATIONAL_GC=1', '-DART_FRAME_SIZE_LIMIT=1744',
          '-DNOMINMAX', '-DWIN32_LEAN_AND_MEAN', '-D_WIN32_WINNT=0x0a00',
          '-ffunction-sections', '-fdata-sections', '-ftrivial-auto-var-init=zero',
          '-Werror=return-type']
for path in [gcc_dir / 'include/c++', gcc_dir / 'include/c++/x86_64-w64-mingw32', gcc_dir / 'include/c++/backward']:
    common += ['-isystem', str(path)]
for isa in ['arm', 'arm64', 'riscv64', 'x86', 'x86_64']:
    common += ['-DART_STACK_OVERFLOW_GAP_' + isa + '=8192']
for relative in includes:
    common += ['-I', str(source / relative)]
common += ['-I', str(repo / 'art/windows/memmap'), '-I', str(repo / 'engine/include')]
sources = [('original_memmap', compiled_source),
           ('original_stringprintf', source / 'system/libbase/stringprintf.cpp'),
           ('windows_backend', repo / 'art/windows/memmap/backend.cpp'),
           ('windows_logging', repo / 'art/windows/memmap/logging.cpp')]
objects = []
for label, path in sources:
    target = out / (label + '.o')
    run(label, common + ['-c', str(path), '-o', str(target)])
    objects.append(str(target))
linker = ['x86_64-w64-mingw32-g++', '-static', '-static-libgcc', '-static-libstdc++', '-pthread',
          '-Wl,--gc-sections',
          '-Wl,--dynamicbase', '-Wl,--nxcompat', '-Wl,--high-entropy-va']
for label, define, output, extra in [
        ('provider', [], 'AndroDos.ArtMemMap.dll', ['-shared', '-Wl,--exclude-all-symbols']),
        ('probe', ['-DANDRODOS_MEMMAP_EXE'], 'androdos-art-memmap-probe.exe', ['-municode'])]:
    obj = out / (label + '.o')
    run(label + '-compile', common + define + ['-c', str(repo / 'art/windows/memmap/probe.cpp'), '-o', str(obj)])
    run(label + '-link', linker + objects + [str(obj), '-o', str(out / output)] + extra + ['-Wl,--whole-archive', subprocess.check_output(['x86_64-w64-mingw32-g++', '-print-file-name=libwinpthread.a'], text=True).strip(), '-Wl,--no-whole-archive'])
    report.setdefault('outputs', []).append({'file': output, 'sha256': sha((out / output).read_bytes())})
shutil.copyfile(original, out / 'original-mem_map.cc')
shutil.copyfile(source / 'art/libartbase/base/mem_map_windows.cc', out / 'original-incomplete-windows-backend.cc')
shutil.copyfile(source / 'art/libartbase/base/mem_map.h', out / 'original-mem_map.h')
run('native-imports', ['x86_64-w64-mingw32-objdump', '-p', str(out / 'AndroDos.ArtMemMap.dll')])
native = (out / 'native-imports.log').read_text()
imports = sorted(set(re.findall(r'DLL Name:\s*(\S+)', native)))
allowed = {'kernel32.dll', 'msvcrt.dll', 'advapi32.dll', 'ntdll.dll', 'user32.dll'}
if not imports or any(name.lower() not in allowed and not name.lower().startswith('api-ms-win-') for name in imports):
    raise ValueError('Unexpected non-system DLL dependency: ' + repr(imports))
report['system_imports'] = imports
exports = native.split('[Ordinal/Name Pointer] Table', 1)[1]
names = re.findall(r'^\s*\[\s*\d+\]\s+([A-Za-z_][A-Za-z_0-9]*)\s*report['scope'] = 'Original MemMap with native Windows platform storage, not an ART VM'
save()
print(json.dumps(report, indent=2))
, exports, re.M)
if sorted(names) != ['AndroDosMemMapReadStats', 'AndroDosMemMapRunChecks']:
    raise ValueError('Unexpected DLL export set: ' + repr(names))
report['c_exports'] = names
for item in report['outputs']:
    data = (out / item['file']).read_bytes()
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    if data[pe:pe+4] != b'PE\0\0' or struct.unpack_from('<H', data, pe+4)[0] != 0x8664:
        raise ValueError('Not a native Windows x64 image')
    optional = pe + 24
    if struct.unpack_from('<H', data, optional)[0] != 0x20b:
        raise ValueError('Not PE32+')
    flags = struct.unpack_from('<H', data, optional+70)[0]
    if flags & 0x160 != 0x160:
        raise ValueError('Missing high-entropy ASLR or NX')
    item['high_entropy_aslr_nx'] = True
shutil.copyfile(repo / 'art/windows/memmap/NOTICE.txt', out / 'NOTICE.txt')
shutil.copyfile(repo / 'engine/aosp/Apache-2.0.txt', out / 'Apache-2.0.txt')
report['passed'] = True
report['scope'] = 'Original MemMap with native Windows platform storage, not an ART VM'
save()
print(json.dumps(report, indent=2))
