#!/usr/bin/env python3
"""Compile original ART runtime sources for Windows x64 and retain every failure."""
import argparse
import concurrent.futures
import hashlib
import importlib.util
import json
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import sys


REPO = Path(__file__).resolve().parents[1]


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--snapshot', required=True)
    parser.add_argument('--fixtures', required=True)
    parser.add_argument('--output', required=True)
    parser.add_argument('--cxx', default='clang++-18')
    parser.add_argument('--sysroot', default='/usr/x86_64-w64-mingw32')
    parser.add_argument('--gtest-header', default='/usr/include/gtest/gtest_prod.h')
    parser.add_argument('--elf-header', default='/usr/include/elf.h',
                        help='Installed platform-neutral ELF format definitions; no Unix runtime headers')
    parser.add_argument('--probe-native-abi', action='store_true',
                        help='Run the native TLS/ABI hardware experiment in the Windows workflow')
    parser.add_argument('--collector', choices=('SS', 'CMC'), default='SS',
                        help='SS is the first Windows VM profile; CMC is diagnostic compilation only')
    parser.add_argument('--llvm-mc', default='llvm-mc-18')
    parser.add_argument('--profile', choices=('windows-interpreter', 'reference'), default='windows-interpreter')
    parser.add_argument('--extra-snapshot', help='Verified additional original sources for the complete Windows profile')
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--sources', nargs='+', help='Selected runtime sources from the pinned profile')
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    profile = json.loads((REPO / 'art/vm/source-profile.json').read_text())
    windows_profile_path = REPO / 'art/windows/vm/source-profile.json'
    windows_profile = json.loads(windows_profile_path.read_text())
    if windows_profile['art_commit'] != profile['art_commit']:
        parser.error('Windows and reference profiles must pin the same ART commit')
    if set(windows_profile['runtime_sources']) != set(profile['runtime_sources']) - set(windows_profile['excluded_reference_sources']):
        parser.error('Windows source exclusions do not match the pinned reference profile')
    allowed_sources = windows_profile['runtime_sources'] if args.profile == 'windows-interpreter' else profile['runtime_sources']
    if args.profile == 'windows-interpreter' and args.collector != 'SS':
        parser.error('The Windows interpreter profile requires SS; use --profile reference for CMC diagnostics')
    sources = args.sources or allowed_sources
    if len(set(sources)) != len(sources) or any(s not in allowed_sources for s in sources):
        parser.error('--sources must contain unique members of the runtime source profile')
    out = Path(args.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    report = {
        'passed': False, 'art_commit': profile['art_commit'], 'sources': [],
        'patches': [], 'art_vm_created': False, 'java_executed': False,
        'collector': args.collector,
        'build_profile': args.profile, 'windows_profile_sha256': sha256(windows_profile_path),
    }

    def save():
        (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')

    save()
    try:
        # This verifies the complete pinned snapshot and generated flags before making
        # a private copy. The compiler options below come from this fresh invocation.
        dex = out / 'dex'
        with (out / 'dex-build.log').open('w') as log:
            subprocess.run([
                sys.executable, str(REPO / 'scripts/art-dex-windows-build.py'),
                '--snapshot', args.snapshot, '--fixtures', args.fixtures, '--output', str(dex),
                '--cxx', args.cxx, '--sysroot', args.sysroot, '--gtest-header', args.gtest_header,
                '--collector', args.collector,
            ], stdout=log, stderr=subprocess.STDOUT, check=True)
        foundation = json.loads((dex / 'report.json').read_text())
        if not foundation['passed']:
            raise ValueError('DEX foundation did not pass')
        report['foundation_report_sha256'] = sha256(dex / 'report.json')
        source = dex / 'source'
        patches = [REPO / 'art/windows/vm' / name
                   for name in ('runtime-layout.patch', 'runtime-platform.patch', 'runtime-thread.patch')]
        members = []
        for patch in patches:
            entries = re.findall(r'^diff --git a/(\S+) b/\1$', patch.read_text(), re.MULTILINE)
            if not entries or len(entries) != len(set(entries)):
                raise ValueError('Invalid runtime patch members')
            for member in entries:
                if member not in members:
                    members.append(member)
        for member in members:
            path = PurePosixPath(member)
            if path.is_absolute() or '..' in path.parts or not member.startswith(('art/runtime/', 'art/libartbase/')):
                raise ValueError('Unsafe runtime patch path')
            report['patches'].append({'file': member, 'original_sha256': sha256(source / member)})
        # patch operates only on the verified private source copy, independent of
        # the enclosing checkout's Git directory and index.
        for patch in patches:
            for options in (['--dry-run'], []):
                subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', *options, '-i', str(patch)],
                               cwd=source, capture_output=True, text=True, check=True)
        report['patch_sha256'] = sha256(patches[0])
        report['platform_patch_sha256'] = sha256(patches[1])
        report['thread_patch_sha256'] = sha256(patches[2])
        for row in report['patches']:
            row['compiled_sha256'] = sha256(source / row['file'])
        command = next(row['command'] for row in foundation['commands'] if row['case'] == 'provider-compile')
        flags = command[:command.index('-c')]
        # Only the ELF file-format header is copied. Its integer types resolve
        # through the Windows sysroot; never add the host /usr/include directory.
        elf_header = Path(args.elf_header).resolve()
        elf_text = elf_header.read_text()
        elf_includes = re.findall(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]', elf_text, re.MULTILINE)
        if elf_includes != ['stdint.h']:
            raise ValueError('ELF metadata header must include only stdint.h')
        metadata = out / 'metadata'
        metadata.mkdir()
        shutil.copyfile(elf_header, metadata / 'elf.h')
        report['elf_metadata_header'] = {'source': str(elf_header), 'sha256': sha256(metadata / 'elf.h'),
                                         'runtime_dependency': False}
        flags += ['-I', str(metadata)]
        flags += ['-Wno-invalid-offsetof', '-DBUILDING_LIBART', '-DUSE_D8_DESUGAR', '-DNOGDI', '-DNOUSER',
                  '-I', str(source / 'art/compiler/export'),
                  '-I', str(REPO / 'art/windows/vm')]
        host_spec = importlib.util.spec_from_file_location('art_host_vm_build', REPO / 'scripts/art-vm-build.py')
        host_build = importlib.util.module_from_spec(host_spec)
        host_spec.loader.exec_module(host_build)
        if args.extra_snapshot:
            extra_root = Path(args.extra_snapshot).resolve()
            manifest_lock = json.loads((REPO / 'art/vm/manifest-lock.json').read_text())
            extra_rows, extra_hash = host_build.snapshot(extra_root, manifest_lock['extra'])
            extra = out / 'extra'
            host_build.materialize(extra_root, extra_rows, extra)
            report['extra_manifest_sha256'] = extra_hash
            report['extra_source_files'] = len(extra_rows)
            for directory in ('external/cpu_features/include', 'external/lz4/lib'):
                flags += ['-I', str(extra / 'source' / directory)]
        elif args.sources is None and args.profile == 'windows-interpreter':
            raise ValueError('The complete Windows profile requires --extra-snapshot')
        report['security_backports'] = host_build.patch_sources(source, source, security=True)
        # This layer touches check_jni.cc. Apply it only after the frozen security
        # patches have verified their exact original/final hashes, and retain both
        # the security-patched input and final platform-patched source hashes.
        link_patch = REPO / 'art/windows/vm/runtime-link.patch'
        link_members = re.findall(r'^diff --git a/(\S+) b/\1$', link_patch.read_text(), re.MULTILINE)
        if not link_members or len(link_members) != len(set(link_members)):
            raise ValueError('Invalid VM link patch members')
        report['link_patches'] = []
        for member in link_members:
            path = PurePosixPath(member)
            if path.is_absolute() or '..' in path.parts or not member.startswith(('art/runtime/', 'art/libartbase/')):
                raise ValueError('Unsafe VM link patch path')
            report['link_patches'].append({'file': member, 'original_sha256': sha256(source / member)})
        for options in (['--dry-run'], []):
            subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', *options, '-i', str(link_patch)],
                           cwd=source, capture_output=True, text=True, check=True)
        report['link_patch_sha256'] = sha256(link_patch)
        for row in report['link_patches']:
            row['compiled_sha256'] = sha256(source / row['file'])
        interpreter_patch = REPO / 'art/windows/vm/runtime-interpreter.patch'
        interpreter_members = re.findall(r'^diff --git a/(\S+) b/\1$', interpreter_patch.read_text(), re.MULTILINE)
        if not interpreter_members or len(interpreter_members) != len(set(interpreter_members)):
            raise ValueError('Invalid interpreter patch members')
        report['interpreter_patches'] = []
        for member in interpreter_members:
            path = PurePosixPath(member)
            if path.is_absolute() or '..' in path.parts or not (member.startswith(('art/runtime/', 'art/libartbase/', 'libnativehelper/')) or member == 'external/dlmalloc/dlmalloc.c'):
                raise ValueError('Unsafe interpreter patch path')
            report['interpreter_patches'].append({'file': member, 'original_sha256': sha256(source / member)})
        for options in (['--dry-run'], []):
            subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', *options, '-i', str(interpreter_patch)],
                           cwd=source, capture_output=True, text=True, check=True)
        report['interpreter_patch_sha256'] = sha256(interpreter_patch)
        for row in report['interpreter_patches']:
            row['compiled_sha256'] = sha256(source / row['file'])
        # A6: the runtime hosts dex2oat (AOT compiler mode) and admits only OAT files
        # compiled for the Windows TEB thread slot (runtime-aot.patch, M2); it loads
        # their segments by copy and recovers implicit null and stack overflow checks
        # of compiled code (runtime-compiled.patch, M1/M-a); it loads a boot image by
        # copy (runtime-image.patch, M-b); it runs the JIT over a dual-view code cache
        # when the app runtime links the compiler (runtime-jit.patch, M-c); the Java heap takes
        # memory as it is needed (runtime-memory.patch). Applied
        # last, in order, on top of the interpreter layer they amend.
        for key, name in (('aot', 'runtime-aot.patch'), ('compiled', 'runtime-compiled.patch'),
                          ('image', 'runtime-image.patch'), ('jit', 'runtime-jit.patch'), ('memory', 'runtime-memory.patch')):
            a6_patch = REPO / 'art/windows/vm' / name
            a6_members = re.findall(r'^diff --git a/(\S+) b/\1$', a6_patch.read_text(), re.MULTILINE)
            if not a6_members or len(a6_members) != len(set(a6_members)):
                raise ValueError('Invalid A6 runtime patch members: ' + name)
            report[key + '_patches'] = []
            for member in a6_members:
                path = PurePosixPath(member)
                if path.is_absolute() or '..' in path.parts or not member.startswith('art/runtime/'):
                    raise ValueError('Unsafe A6 runtime patch path: ' + member)
                report[key + '_patches'].append({'file': member, 'original_sha256': sha256(source / member)})
            for options in (['--dry-run'], []):
                subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', *options, '-i', str(a6_patch)],
                               cwd=source, capture_output=True, text=True, check=True)
            report[key + '_patch_sha256'] = sha256(a6_patch)
            for row in report[key + '_patches']:
                row['compiled_sha256'] = sha256(source / row['file'])
        flags += ['-I', str(REPO / 'art/windows/vm/compat')]
        flags += ['-include', str(REPO / 'art/windows/vm/runtime_abi.h'), '-fsized-deallocation',
                  '-mno-red-zone', '-femulated-tls', '-DART_BASE_ADDRESS_MIN_DELTA=-0x1000000', '-DART_BASE_ADDRESS_MAX_DELTA=0x1000000']
        # Preserve the include closure already used by the original Linux VM.
        for directory in host_build.INCLUDES:
            flags += ['-I', str(source / directory)]
        generated = out / 'generated'
        generated.mkdir()
        assembly = generated / 'asm_defines.s'
        generator = source / 'art/tools/cpp-define-generator'
        result = subprocess.run(flags + ['-S', str(generator / 'asm_defines.cc'), '-o', str(assembly)],
                                capture_output=True, text=True, timeout=180)
        (out / 'asm-defines-build.log').write_text(result.stdout + result.stderr)
        if result.returncode:
            raise RuntimeError('ART assembly layout generation failed: ' + result.stderr)
        result = subprocess.run([sys.executable, str(generator / 'make_header.py'), str(assembly)],
                                capture_output=True, text=True, check=True)
        if not result.stdout.strip():
            raise ValueError('Original ART assembly layout generator returned no constants')
        header = generated / 'asm_defines.h'
        header.write_text(result.stdout)
        report['assembly_layout'] = {'header_sha256': sha256(header),
                                     'constants': len(result.stdout.splitlines()),
                                     'generator_sha256': sha256(generator / 'make_header.py')}
        flags += ['-I', str(generated)]
        report['compiler_flags'] = flags
        objects = out / 'objects'
        objects.mkdir()
        llvm_mc = shutil.which(args.llvm_mc)
        porter = REPO / 'art/windows/vm/port_assembly.py'
        report['assembly_porter_sha256'] = sha256(porter)

        def compile_source(item):
            name, path = item
            target = objects / (name.replace('/', '_') + '.o')
            compile_flags = flags
            if path.suffix == '.S':
                if llvm_mc is None:
                    raise RuntimeError('LLVM MC is required for native Windows ART assembly')
                stem = generated / name.replace('/', '_')
                compile_flags = [flag for flag in flags if not flag.startswith('-std=')]
                commands = [
                    compile_flags + ['-x', 'assembler-with-cpp', '-E', '-P', str(path), '-o', str(stem) + '.preprocessed.s'],
                    [llvm_mc, '-triple=x86_64-windows-gnu', '-filetype=asm', str(stem) + '.preprocessed.s', '-o', str(stem) + '.expanded.s'],
                    [sys.executable, str(porter), '--input', str(stem) + '.expanded.s', '--output', str(stem) + '.native.s',
                     '--report', str(stem) + '.port.json'],
                    [args.cxx, '--target=x86_64-w64-windows-gnu', '-c', str(stem) + '.native.s', '-o', str(target)],
                ]
                row = {'file': name, 'source_sha256': sha256(path), 'commands': [],
                       'log': str(target.with_suffix('.log').relative_to(out))}
                with target.with_suffix('.log').open('w') as log:
                    for command in commands:
                        result = subprocess.run(command, capture_output=True, text=True, timeout=180)
                        log.write(result.stdout + result.stderr)
                        row['commands'].append({'command': command, 'exit': result.returncode})
                        if result.returncode:
                            row['exit'] = result.returncode
                            row['errors'] = re.findall(r'(?:fatal )?error: (.*)', result.stderr)[:8]
                            return row
                row['exit'] = 0
                row['assembly_port'] = json.loads(Path(str(stem) + '.port.json').read_text())
                disassembly = subprocess.run(['x86_64-w64-mingw32-objdump', '-d', str(target)],
                                             capture_output=True, text=True, check=True).stdout
                gs_offsets = re.findall(r'%gs:(0x[0-9a-f]+)', disassembly)
                # A6 M0: the only GS access is the Thread* TEB slot (%gs:0x1678).
                if any(int(offset, 16) != 0x1678 for offset in gs_offsets) or re.search(r'%fs:|\b(?:syscall|sysenter|wrfsbase|wrgsbase)\b', disassembly):
                    raise ValueError('ART assembly retained an unsupported OS/TLS instruction: ' + name)
                row['object_sha256'] = sha256(target)
                return row
            if path.is_relative_to(source / 'art/runtime'):
                compile_flags = flags + ['-fno-exceptions', '-fno-rtti']
            if name in ('windows/fault_platform.cpp', 'windows/thread_tls.cpp', 'windows/loader_platform.cpp'):
                compile_flags = flags + ['-fno-emulated-tls']
            compile_command = compile_flags + ['-ferror-limit=8', '-c', str(path), '-o', str(target)]
            result = subprocess.run(compile_command, capture_output=True, text=True, timeout=180)
            log = target.with_suffix('.log')
            log.write_text(result.stdout + result.stderr)
            row = {'file': name, 'source_sha256': sha256(path), 'command': compile_command,
                   'exit': result.returncode, 'log': str(log.relative_to(out))}
            if result.returncode == 0:
                row['object_sha256'] = sha256(target)
            else:
                errors = re.findall(r'(?:fatal )?error: (.*)', result.stderr)
                row['error_count'] = len(errors)
                row['errors'] = errors[:8]
            return row

        selected = [(name, source / 'art/runtime' / name) for name in sources]
        selected += [('windows/' + name, REPO / 'art/windows/vm' / name)
                     for name in windows_profile['windows_sources']]
        selected.append(('foundation/base/membarrier.cc', source / 'art/libartbase/base/membarrier.cc'))
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            for row in pool.map(compile_source, selected):
                report['sources'].append(row)
                save()
        probe_command = ['x86_64-w64-mingw32-g++', '-std=c++20', '-O2', '-static', '-pthread',
                         '-D_WIN32_WINNT=0x0A00', '-DNOMINMAX', '-Werror', '-Wall', '-Wextra',
                         '-Xlinker', '--stack', '-Xlinker', '8388608,4096',  # the engine's size (engine/CMakeLists.txt)
                         str(REPO / 'art/windows/vm/thread_platform.cpp'),
                         str(REPO / 'art/windows/vm/wait_platform.cpp'),
                         str(REPO / 'art/windows/vm/thread_probe.cpp'),
                         '-lsynchronization',
                         '-o', str(out / 'thread-probe.exe')]
        result = subprocess.run(probe_command, capture_output=True, text=True)
        (out / 'thread-probe-build.log').write_text(result.stdout + result.stderr)
        if result.returncode:
            raise RuntimeError('Native thread probe build failed: ' + result.stderr)
        report['thread_probe_sha256'] = sha256(out / 'thread-probe.exe')
        fault_object = objects / 'windows_fault_platform.cpp.o'
        symbols = subprocess.run(['x86_64-w64-mingw32-objdump', '-t', str(fault_object)],
                                 capture_output=True, text=True, check=True).stdout
        if '__emutls' in symbols or '_tls_index' not in symbols:
            raise ValueError('Windows fault delivery must use native PE TLS')
        report['native_fault_tls'] = True
        thread_symbols = subprocess.run(
            ['x86_64-w64-mingw32-objdump', '-t', str(objects / 'windows_thread_tls.cpp.o')],
            capture_output=True, text=True, check=True).stdout
        thread_code = subprocess.run(
            ['x86_64-w64-mingw32-objdump', '-d', str(objects / 'windows_thread_tls.cpp.o')],
            capture_output=True, text=True, check=True).stdout
        # A6 M0: Thread* in TEB.TlsSlots[63], read and written through GS only.
        if '__emutls' in thread_symbols or set(re.findall(r'%gs:(0x[0-9a-f]+)', thread_code)) != {'0x1678'} or '%fs:' in thread_code:
            raise ValueError('ART thread access must use the TEB thread slot (%gs:0x1678) only')
        report['teb_thread_slot'] = 63
        # GNU ld 2.41 incorrectly rebases Clang's section-relative TLS instruction
        # offsets under ASLR. LLD links these offsets without base relocations.
        lld = shutil.which('ld.lld-18') or shutil.which('ld.lld')
        if lld is None:
            raise RuntimeError('LLD is required for the native PE TLS image')
        gcc_runtime = Path(subprocess.check_output(
            ['x86_64-w64-mingw32-g++', '-print-file-name=libstdc++.a'], text=True).strip()).parent
        report['native_tls_linker_version'] = subprocess.run(
            [lld, '--version'], capture_output=True, text=True, check=True).stdout.strip()
        fault_probe_commands = [
            flags + ['-fno-emulated-tls', '-c', str(REPO / 'art/windows/vm/fault_probe.cpp'),
                     '-o', str(objects / 'fault-probe.o')],
            [args.cxx, '--target=x86_64-w64-windows-gnu', '--sysroot=' + args.sysroot,
             '-fuse-ld=' + lld, '-L' + str(gcc_runtime), '-static', '-pthread',
             str(objects / 'fault-probe.o'),
             str(fault_object), str(objects / 'windows_fault_windows.cpp.o'),
             str(objects / 'windows_thread_tls.cpp.o'),
             str(objects / 'foundation_base_membarrier.cc.o'), '-lsynchronization',
             '-o', str(out / 'fault-probe.exe')],
        ]
        report['fault_probe_commands'] = []
        with (out / 'fault-probe-build.log').open('w') as log:
            for command in fault_probe_commands:
                result = subprocess.run(command, capture_output=True, text=True, timeout=180)
                log.write(result.stdout + result.stderr)
                report['fault_probe_commands'].append({'command': command, 'exit': result.returncode})
                if result.returncode:
                    raise RuntimeError('Windows fault probe build failed: ' + result.stderr)
        image_headers = subprocess.run(
            ['x86_64-w64-mingw32-objdump', '-p', str(out / 'fault-probe.exe')],
            capture_output=True, text=True, check=True).stdout
        # This x64 image requires full-width ASLR. A HIGHLOW relocation would
        # apply the image-base delta to a 32-bit field, including the faulty
        # native TLS offsets emitted by GNU ld. Do not disable ASLR to hide it.
        if 'HIGHLOW' in image_headers or any(
                flag not in image_headers for flag in ('HIGH_ENTROPY_VA', 'DYNAMIC_BASE', 'NX_COMPAT')):
            raise ValueError('Native TLS image must preserve x64 ASLR without HIGHLOW relocations')
        report['native_tls_aslr_safe'] = True
        report['fault_probe_sha256'] = sha256(out / 'fault-probe.exe')
        native_link = [args.cxx, '--target=x86_64-w64-windows-gnu', '--sysroot=' + args.sysroot,
                       '-fuse-ld=' + lld, '-L' + str(gcc_runtime), '-static', '-pthread']
        support_commands = []
        for name in ('loader_fixture', 'loader_probe', 'memory_probe', 'unwind_probe'):
            support_commands.append(flags + ['-fno-emulated-tls', '-c',
                str(REPO / 'art/windows/vm' / (name + '.cpp')), '-o', str(objects / (name + '.o'))])
        support_commands += [
            native_link + [str(objects / 'loader_fixture.o'), '-shared', '-o', str(out / 'loader-fixture.dll')],
            native_link + [str(objects / 'loader_probe.o'), str(objects / 'windows_loader_platform.cpp.o'),
                           '-o', str(out / 'loader-probe.exe')],
            native_link + [str(objects / 'memory_probe.o'), str(dex / 'native-storage.o'),
                           '-o', str(out / 'memory-probe.exe')],
            native_link + [str(objects / 'unwind_probe.o'), str(objects / 'windows_unwind_platform.cpp.o'),
                           '-o', str(out / 'unwind-probe.exe')],
        ]
        report['support_probe_commands'] = []
        with (out / 'support-probe-build.log').open('w') as log:
            for command in support_commands:
                result = subprocess.run(command, capture_output=True, text=True, timeout=180)
                log.write(result.stdout + result.stderr)
                report['support_probe_commands'].append({'command': command, 'exit': result.returncode})
                if result.returncode:
                    raise RuntimeError('VM platform integration probe build failed: ' + result.stderr)
        report['support_probes'] = {name: sha256(out / name)
                                   for name in ('loader-probe.exe', 'loader-fixture.dll', 'memory-probe.exe', 'unwind-probe.exe')}
        if args.probe_native_abi:
            # Reproduce the Windows allocator escape without constructing a VM.
            # The negative control compiles only the original locked allocator
            # with its original defaults; it never enters the runtime DLL.
            allocator_name = 'gc/allocator/art-dlmalloc.cc'
            allocator_object = objects / 'gc_allocator_art-dlmalloc.cc.o'
            allocator_commands = []
            if not allocator_object.exists():
                allocator_object = objects / 'allocator-runtime.o'
                allocator_commands.append(flags + ['-fno-exceptions', '-fno-rtti', '-c',
                    str(source / 'art/runtime' / allocator_name), '-o', str(allocator_object)])
            original = Path(args.snapshot).resolve() / 'source'
            control_flags = flags[:3] + ['-I', str(original / 'external/dlmalloc')] + flags[3:]
            allocator_commands += [
                flags + ['-c', str(REPO / 'art/windows/vm/allocator_probe.cpp'), '-o', str(objects / 'allocator-probe.o')],
                control_flags + ['-fno-exceptions', '-fno-rtti', '-c', str(original / 'art/runtime' / allocator_name),
                                 '-o', str(objects / 'allocator-control.o')],
            ]
            foundation_objects = []
            for row in foundation['commands']:
                command = row['command']
                if '-c' in command and '-o' in command:
                    path = Path(command[command.index('-o') + 1])
                    if path.suffix == '.o' and path.name not in ('provider.o', 'probe.o', 'artbase-base_membarrier.cc.o'):
                        foundation_objects.append(str(path))
            for name, allocator in [('allocator-probe.exe', allocator_object),
                                    ('allocator-control.exe', objects / 'allocator-control.o')]:
                allocator_commands.append(native_link + [str(objects / 'allocator-probe.o'), str(allocator),
                    *foundation_objects, str(Path(args.sysroot) / 'lib/libz.a'),
                    '-lsynchronization', '-ladvapi32', '-lws2_32', '-lbcrypt', '-o', str(out / name)])
            report['allocator_probe_commands'] = []
            with (out / 'allocator-probe-build.log').open('w') as log:
                for command in allocator_commands:
                    completed = subprocess.run(command, capture_output=True, text=True, timeout=180)
                    log.write(completed.stdout + completed.stderr)
                    report['allocator_probe_commands'].append({'command': command, 'exit': completed.returncode})
                    if completed.returncode:
                        raise RuntimeError('Original allocator ownership probe failed to build: ' + completed.stderr)
            report['allocator_probes'] = {name: sha256(out / name) for name in ('allocator-probe.exe', 'allocator-control.exe')}
            fixed_symbols = subprocess.check_output(['x86_64-w64-mingw32-nm', '-u', str(allocator_object)], text=True)
            control_symbols = subprocess.check_output(['x86_64-w64-mingw32-nm', '-u', str(objects / 'allocator-control.o')], text=True)
            if 'ArtDlMallocMoreCore' not in fixed_symbols or 'VirtualAlloc' in fixed_symbols or 'VirtualFree' in fixed_symbols:
                raise ValueError('Managed dlmalloc must grow through ART, without direct native mappings')
            if 'VirtualAlloc' not in control_symbols:
                raise ValueError('Allocator negative control does not contain the original Windows mapping path')
            report['allocator_config'] = {'art_morecore_import': True, 'native_mmap_imports': False,
                                          'original_control_native_mmap_imports': True}
            report['allocator_control_sources'] = [{'file': name, 'sha256': sha256(original / name)} for name in
                ('art/runtime/gc/allocator/art-dlmalloc.cc', 'art/runtime/gc/allocator/art-dlmalloc.h',
                 'external/dlmalloc/dlmalloc.c', 'external/dlmalloc/dlmalloc.h')]
        if args.probe_native_abi:
            llvm_mc = shutil.which(args.llvm_mc)
            if llvm_mc is None:
                raise RuntimeError('LLVM MC is required to expand the original TLS assembly')
            report['llvm_mc_version'] = subprocess.run([llvm_mc, '--version'], capture_output=True,
                                                      text=True, check=True).stdout
            asm_flags = [flag for flag in flags if not flag.startswith('-std=')]
            porter = REPO / 'art/windows/vm/port_assembly.py'
            report['assembly_porter_sha256'] = sha256(porter)
            abi_commands = [
                asm_flags + ['-x', 'assembler-with-cpp', '-E', '-P',
                    str(REPO / 'art/windows/vm/tls_fields_probe.S'), '-o', str(generated / 'tls-fields-preprocessed.s')],
                [llvm_mc, '-triple=x86_64-windows-gnu', '-filetype=asm',
                    str(generated / 'tls-fields-preprocessed.s'), '-o', str(generated / 'tls-fields-expanded.s')],
                [sys.executable, str(porter), '--input', str(generated / 'tls-fields-expanded.s'),
                    '--output', str(generated / 'tls-fields-native.s'), '--report', str(generated / 'tls-fields-native.json')],
                [args.cxx, '--target=x86_64-w64-windows-gnu', '-c', str(generated / 'tls-fields-native.s'),
                    '-o', str(objects / 'tls-fields-native.o')],
                flags + ['-c', str(REPO / 'art/windows/vm/abi_probe.cpp'), '-o', str(objects / 'abi-probe.o')],
                [args.cxx, '--target=x86_64-w64-windows-gnu', '-c',
                 str(REPO / 'art/windows/vm/tls_asm.S'), '-o', str(objects / 'tls-asm.o')],
                [args.cxx, '--target=x86_64-w64-windows-gnu', '--sysroot=' + args.sysroot,
                 '-fuse-ld=' + lld, '-L' + str(gcc_runtime), '-static', '-pthread',
                 str(objects / 'abi-probe.o'), str(objects / 'tls-asm.o'),
                 str(objects / 'tls-fields-native.o'),
                 str(objects / 'windows_thread_tls.cpp.o'), '-o', str(out / 'abi-probe.exe')],
            ]
            report['abi_probe_commands'] = []
            with (out / 'abi-probe-build.log').open('w') as log:
                for command in abi_commands:
                    result = subprocess.run(command, capture_output=True, text=True, timeout=180)
                    log.write(result.stdout + result.stderr)
                    report['abi_probe_commands'].append({'command': command, 'exit': result.returncode})
                    if result.returncode:
                        raise RuntimeError('Native ABI experiment build failed: ' + result.stderr)
            report['abi_probe_sha256'] = sha256(out / 'abi-probe.exe')
        for name in ('loader-probe.exe', 'loader-fixture.dll', 'memory-probe.exe', 'unwind-probe.exe', 'abi-probe.exe'):
            if not (out / name).exists():
                continue
            headers = subprocess.run(['x86_64-w64-mingw32-objdump', '-p', str(out / name)],
                                     capture_output=True, text=True, check=True).stdout
            if 'HIGHLOW' in headers or any(flag not in headers for flag in ('HIGH_ENTROPY_VA', 'DYNAMIC_BASE', 'NX_COMPAT')):
                raise ValueError('VM platform probe must preserve x64 ASLR and NX: ' + name)
        report['compiled'] = sum(row['exit'] == 0 for row in report['sources'])
        report['failed'] = len(report['sources']) - report['compiled']
        report['passed'] = report['failed'] == 0
    except Exception as error:
        report['error'] = str(error)
        raise
    finally:
        save()
    print(json.dumps({key: report[key] for key in ('passed', 'compiled', 'failed', 'art_vm_created', 'java_executed')}))
    return 0 if report['passed'] else 1


if __name__ == '__main__':
    sys.exit(main())
