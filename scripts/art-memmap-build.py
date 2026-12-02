#!/usr/bin/env python3
"""Compile the pinned ART memory-map implementation for native Windows x64."""
import argparse
import hashlib
import json
from pathlib import Path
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
# The snapshot builder verifies the canonical source trees before materializing.
# Record the source identities and compiler output, including failed diagnostics.
report = {'passed': False, 'art_vm': False, 'java_executed': False, 'commands': []}
def save():
    (out / 'report.json').write_text(json.dumps(report, indent=2))
save()
for relative in ['system/libbase/include/android-base/logging.h', 'system/libbase/logging.cpp',
                 'system/libbase/stringprintf.cpp', 'system/libbase/threads.cpp']:
    path = source / relative
    if path.is_file():
        target = out / 'diagnostic-source' / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(path.read_bytes())
includes = ['art', 'art/libartbase', 'art/runtime', 'art/libdexfile',
            'system/libbase/include', 'system/logging/liblog/include',
            'external/fmtlib/include', 'libnativehelper/include_jni',
            'system/core/libcutils/include', 'system/core/libutils/include',
            'system/core/libsystem/include', 'system/libziparchive/include',
            'system/libziparchive/incfs_support/include',
            'system/unwinding/libunwindstack/include']
compiler = 'clang++-18'
gcc_dir = Path(subprocess.check_output(['x86_64-w64-mingw32-g++', '-print-file-name=libstdc++.a'], text=True).strip()).parent
mingw_includes = [gcc_dir / 'include/c++', gcc_dir / 'include/c++/x86_64-w64-mingw32', gcc_dir / 'include/c++/backward']
command = [compiler, '--target=x86_64-w64-windows-gnu', '--sysroot=/usr/x86_64-w64-mingw32', '-std=c++20', '-O2', '-DNDEBUG', '-DART_PAGE_SIZE_AGNOSTIC=1',
           '-DART_BASE_ADDRESS=0x70000000', '-DART_DEFAULT_GC_TYPE_IS_CMC',
           '-DART_USE_TLAB=1', '-DART_USE_GENERATIONAL_GC=1', '-DART_FRAME_SIZE_LIMIT=1744',
           '-ffunction-sections', '-fdata-sections', '-fno-exceptions', '-fno-rtti']
for path in mingw_includes:
    command += ['-isystem', str(path)]
for isa in ['arm', 'arm64', 'riscv64', 'x86', 'x86_64']:
    command += ['-DART_STACK_OVERFLOW_GAP_' + isa + '=8192']
for relative in includes:
    command += ['-I', str(source / relative)]
command += ['-c', str(source / 'art/libartbase/base/mem_map.cc'), '-o', str(out / 'mem_map.o')]
result = subprocess.run(command, capture_output=True, text=True, timeout=90)
report['commands'].append({'command': command, 'exit': result.returncode})
(out / 'compile.log').write_text(result.stdout + result.stderr)
print(result.stdout + result.stderr)
if result.returncode:
    for relative in ['system/libbase/include/android-base/logging.h', 'system/libbase/logging.cpp', 'system/libbase/stringprintf.cpp', 'system/libbase/threads.cpp']:
        print('SOURCE_DIAGNOSTIC ' + relative, flush=True)
        print((source / relative).read_text(), flush=True)
        print('END_SOURCE_DIAGNOSTIC', flush=True)
report['original_memmap_sha256'] = hashlib.sha256((source / 'art/libartbase/base/mem_map.cc').read_bytes()).hexdigest()
report['object_compiled'] = result.returncode == 0
save()
raise SystemExit(result.returncode)
