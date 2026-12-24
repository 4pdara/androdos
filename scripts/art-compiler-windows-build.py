#!/usr/bin/env python3
"""Build ART's optimizing compiler, dex2oat.exe and oatdump.exe for Windows x64 (A6 M2).

The compiler bakes Thread, ArtMethod and mirror offsets into generated code, so it
is compiled from the same pinned, patched ART tree with the same flags as the
Windows runtime, and statically linked with the very same runtime objects that
make up AndroDosArtVm.dll. The generated assembly layout header must equal the
runtime's byte for byte. No compiled code is loaded or executed by this build.
"""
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
COMPILER = REPO / 'art/windows/compiler'
JIT_GROUPS = ('compiler', 'compiler_x86_64', 'compiler_x86', 'disassembler', 'jit')


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def gs_call_sites(text):
    # `X86_64Assembler::gs()` was the Linux-style Thread* prefix. It no longer exists;
    # `...Flags()` and `...Args()` are ordinary names that end in "gs()".
    return re.findall(r'(?<![A-Za-z0-9_])gs\(\)', text)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', required=True, help='Complete Windows runtime build (art-vm-windows-build.py)')
    parser.add_argument('--core-link', required=True, help='Linked runtime (art-vm-windows-link.py)')
    parser.add_argument('--output', required=True)
    parser.add_argument('--java-build', help='Source-built boot jars (art-vm-java.py) to package for dex2oat')
    parser.add_argument('--jobs', type=int, default=3)
    args = parser.parse_args()
    build, link, out = Path(args.build).resolve(), Path(args.core_link).resolve(), Path(args.output).resolve()
    report = json.loads((build / 'report.json').read_text())
    if not report['passed'] or report['build_profile'] != 'windows-interpreter' or report['collector'] != 'SS':
        raise ValueError('A complete, successful Windows SS runtime build is required')
    if digest(REPO / 'art/windows/vm/source-profile.json') != report['windows_profile_sha256']:
        raise ValueError('Windows runtime source profile changed after compilation')
    for key, name in (('aot', 'runtime-aot.patch'), ('compiled', 'runtime-compiled.patch'),
                      ('image', 'runtime-image.patch'), ('jit', 'runtime-jit.patch'), ('memory', 'runtime-memory.patch')):
        if report.get(key + '_patch_sha256') != digest(REPO / 'art/windows/vm' / name):
            raise ValueError('The runtime was not built with the current A6 runtime patch ' + name)
    link_report = json.loads((link / 'report.json').read_text())
    if not link_report['linked'] or link_report['build_report_sha256'] != digest(build / 'report.json'):
        raise ValueError('The linked runtime does not belong to this runtime build')
    profile_path = COMPILER / 'source-profile.json'
    profile = json.loads(profile_path.read_text())
    if profile['art_commit'] != report['art_commit']:
        raise ValueError('Compiler and runtime profiles must pin the same ART commit')
    out.mkdir(parents=True, exist_ok=False)
    result = {'passed': False, 'art_commit': profile['art_commit'], 'profile_sha256': digest(profile_path),
              'runtime_build_report_sha256': digest(build / 'report.json'),
              'runtime_link_report_sha256': digest(link / 'report.json'),
              'compiled_code_loaded': False, 'patches': [], 'sources': [], 'commands': []}

    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2) + '\n')

    def run(command, log):
        completed = subprocess.run(list(map(str, command)), capture_output=True, text=True, timeout=600)
        log.write(completed.stdout + completed.stderr)
        result['commands'].append({'command': list(map(str, command)), 'exit': completed.returncode})
        if completed.returncode:
            raise RuntimeError('Command failed: ' + completed.stderr[-5000:])
        return completed.stdout

    save()
    try:
        # 1. A private copy of the compiler, dex2oat, disassembler and oatdump sources
        #    from the runtime's verified, patched tree (the runtime patches do not touch
        #    these directories), then the compiler patches with exact context.
        tree = build / 'dex/source'
        source = out / 'source'
        for directory in ('art/compiler', 'art/dex2oat', 'art/disassembler', 'art/oatdump', 'art/profman'):
            shutil.copytree(tree / directory, source / directory, symlinks=False)
        for name in profile['patches']:
            patch = COMPILER / name
            members = re.findall(r'^diff --git a/(\S+) b/\1$', patch.read_text(), re.MULTILINE)
            if not members or len(members) != len(set(members)):
                raise ValueError('Invalid compiler patch members: ' + name)
            rows = []
            for member in members:
                path = PurePosixPath(member)
                if path.is_absolute() or '..' in path.parts or not member.startswith(('art/compiler/', 'art/dex2oat/',
                                                                                     'art/profman/')):
                    raise ValueError('Unsafe compiler patch path: ' + member)
                rows.append({'file': member, 'original_sha256': digest(source / member)})
            for options in (['--dry-run'], []):
                subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', *options, '-i', str(patch)],
                               cwd=source, capture_output=True, text=True, check=True)
            for row in rows:
                row['patched_sha256'] = digest(source / row['file'])
            result['patches'].append({'patch': name, 'sha256': digest(patch), 'files': rows})

        # 2. Source gate: no Linux-style GS Thread access is left in the x86-64 backend.
        #    `X86_64Assembler::gs()` is gone, so a remaining call cannot compile either;
        #    the only GS instruction is `LoadThreadRegister` (movq %gs:0x1678, reg).
        sites = {}
        for path in sorted((source / 'art/compiler').rglob('*')):
            if path.suffix not in ('.cc', '.h') or path.name.endswith('_test.cc'):
                continue
            text = path.read_text()
            relative = path.relative_to(source).as_posix()
            if 'x86_64' in relative or relative.endswith('trampoline_compiler.cc'):
                if gs_call_sites(text):
                    raise ValueError('Linux-style GS Thread access remains in ' + relative)
                count = len(re.findall(r'\bLoadThreadRegister\(', text))
                if count and not path.name.startswith('assembler_x86_64.'):
                    sites[relative] = count
        # 0x65 is the GS prefix, and also the second opcode byte of PCMPGTW (0F 65).
        lines = (source / 'art/compiler/utils/x86_64/assembler_x86_64.cc').read_text().splitlines()
        prefixes = [index for index, line in enumerate(lines) if 'EmitUint8(0x65)' in line
                    and 'EmitUint8(0x0F)' not in lines[index - 1]]
        if (len(prefixes) != 1 or 'GS segment override' not in lines[prefixes[0]] or
                not any('X86_64Assembler::LoadThreadRegister(' in line for line in lines[prefixes[0] - 4:prefixes[0]]) or
                any('X86_64Assembler::gs()' in line for line in lines)):
            raise ValueError('The x86-64 assembler must emit exactly one GS-prefixed form')
        result['thread_register'] = dict(profile['thread_register'], load_sites=sites,
                                         load_site_total=sum(sites.values()))
        save()

        # 3. Flags: the runtime's own compiler command, plus the codegen selection and
        #    the compiler include directories in front of the runtime's.
        flags = report['compiler_flags']
        first_include = flags.index('-I')
        extra = ['-D' + name for name in profile['codegen_defines']]
        for directory in ('art/compiler', 'art/dex2oat', 'art/disassembler', 'art'):
            extra += ['-I', str(source / directory)]
        flags = flags[:first_include] + extra + flags[first_include:] + ['-I', str(COMPILER / 'compat')]
        result['compiler_flags'] = flags
        result['runtime_flags_preserved'] = all(flag in flags for flag in report['compiler_flags'])

        # 4. Layout equality: ART's own generator, run with the compiler's flags, must
        #    produce exactly the runtime's assembly layout (Thread, ArtMethod, mirror,
        #    entrypoint and frame constants that the compiler bakes into code).
        generated = out / 'generated'
        generated.mkdir()
        generator = tree / 'art/tools/cpp-define-generator'
        with (out / 'layout.log').open('w') as log:
            run(flags + ['-S', generator / 'asm_defines.cc', '-o', generated / 'asm_defines.s'], log)
            header = run([sys.executable, generator / 'make_header.py', generated / 'asm_defines.s'], log)
        (generated / 'asm_defines.h').write_text(header)
        runtime_header = build / 'generated/asm_defines.h'
        if header != runtime_header.read_text() or not header.strip():
            raise ValueError('Compiler and runtime disagree on the ART assembly layout')
        constants = dict(re.findall(r'^#define (\w+) (\S+)$', header, re.MULTILINE))
        result['layout'] = {'runtime_header_sha256': digest(runtime_header),
                            'compiler_header_sha256': digest(generated / 'asm_defines.h'),
                            'constants': len(constants), 'equal': True,
                            'samples': {name: constants[name] for name in (
                                'THREAD_FLAGS_OFFSET', 'THREAD_CARD_TABLE_OFFSET', 'THREAD_EXCEPTION_OFFSET',
                                'THREAD_SELF_OFFSET', 'THREAD_ID_OFFSET', 'ART_METHOD_QUICK_CODE_OFFSET_64',
                                'MIRROR_OBJECT_CLASS_OFFSET', 'MIRROR_CLASS_STATUS_OFFSET') if name in constants}}
        save()

        # 5. Generated operator<< sources, as Soong generates them.
        with (out / 'generators.log').open('w') as log:
            for name, directory, headers in (('compiler', 'art/compiler', profile['compiler_operator_headers']),
                                             ('dex2oat', 'art/dex2oat', profile['dex2oat_operator_headers'])):
                text = run([sys.executable, tree / 'art/tools/generate_operator_out.py', source / directory,
                            *[source / directory / header for header in headers]], log)
                (generated / (name + '-operators.cc')).write_text(text)

        # 6. Compile.
        objects = out / 'objects'
        objects.mkdir()
        entries = []
        for group, names in profile['sources'].items():
            entries += [(group, 'art/' + name, source / 'art' / name) for name in names]
        entries += [('oatdump', 'art/' + name, source / 'art' / name) for name in profile['oatdump_sources']]
        entries += [('profman', 'art/' + name, source / 'art' / name) for name in profile['profman_sources']]
        entries += [('compiler', 'generated/compiler-operators.cc', generated / 'compiler-operators.cc'),
                    ('dex2oat_library', 'generated/dex2oat-operators.cc', generated / 'dex2oat-operators.cc')]
        entries += [('windows', 'windows/' + name, COMPILER / name) for name in profile['windows_sources']]
        entries += [('probe', 'windows/' + name, COMPILER / name) for name in profile['probe_sources']]
        entries += [('jit', 'windows/' + name, COMPILER / name) for name in profile['jit_sources']]

        def compile_one(entry):
            group, name, path = entry
            target = objects / (name.replace('/', '_') + '.o')
            # profman's own headers (profman/profman_result.h) are for profman only.
            own = ['-I', str(source / 'art/profman/include')] if group == 'profman' else []
            command = flags + own + ['-fno-exceptions', '-fno-rtti', '-ferror-limit=8', '-c', str(path), '-o',
                                     str(target)]
            completed = subprocess.run(command, capture_output=True, text=True, timeout=900)
            target.with_suffix('.log').write_text(completed.stdout + completed.stderr)
            row = {'group': group, 'file': name, 'source_sha256': digest(path), 'exit': completed.returncode,
                   'log': str(target.with_suffix('.log').relative_to(out))}
            if completed.returncode == 0:
                row['object_sha256'] = digest(target)
            else:
                row['errors'] = re.findall(r'(?:fatal )?error: (.*)', completed.stderr)[:8]
            return row

        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            for row in pool.map(compile_one, entries):
                result['sources'].append(row)
                save()
        failed = [row['file'] for row in result['sources'] if row['exit']]
        if failed:
            raise RuntimeError('Compiler sources failed to compile: ' + ', '.join(failed))

        # 7. Link: the runtime objects of AndroDosArtVm.dll, unchanged, plus the compiler.
        runtime_objects = []
        for row in report['sources']:
            path = build / 'objects' / (row['file'].replace('/', '_') + '.o')
            if row['exit'] != 0 or digest(path) != row['object_sha256']:
                raise ValueError('Changed runtime object: ' + row['file'])
            runtime_objects.append(path)
        foundation = json.loads((build / 'dex/report.json').read_text())
        foundation_objects = []
        for row in foundation['commands']:
            command = row['command']
            if '-c' not in command or '-o' not in command:
                continue
            path = Path(command[command.index('-o') + 1])
            if path.suffix == '.o' and path.name not in ('provider.o', 'probe.o', 'artbase-base_membarrier.cc.o'):
                foundation_objects.append(path)
        dependency_objects = []
        for row in link_report['sources']:
            # The runtime carries only operator<<(Intrinsics) from intrinsics.cc; the
            # compiler links the whole original file instead. The palette backend is
            # its own DLL.
            if row['file'] in ('palette/backend.cpp', 'generated/original-intrinsics-stream.cc'):
                continue
            path = link / 'objects' / (row['file'].replace('/', '_') + '.o')
            if row['exit'] != 0 or digest(path) != row['object_sha256']:
                raise ValueError('Changed runtime dependency object: ' + row['file'])
            dependency_objects.append(path)

        def group_objects(*groups):
            return [objects / (row['file'].replace('/', '_') + '.o') for row in result['sources'] if row['group'] in groups]

        lld = shutil.which('ld.lld-18') or shutil.which('ld.lld')
        if not lld:
            raise RuntimeError('LLD is required for native PE TLS')
        gcc = Path(subprocess.check_output(['x86_64-w64-mingw32-g++', '-print-file-name=libstdc++.a'], text=True).strip()).parent
        sysroot = Path(flags[2].split('=', 1)[1])
        # ART's own threads get their stacks from the runtime; the main thread compiles
        # too (dex2oat -j1), so give it the 8 MiB a Linux host dex2oat main thread has.
        link_command = flags[:3] + ['-fuse-ld=' + lld, '-L' + str(gcc), '-static', '-pthread',
                                    '-Wl,--stack,8388608']
        libraries = [str(sysroot / 'lib/libz.a'), '-lsynchronization', '-ladvapi32', '-lws2_32', '-lbcrypt']
        common = foundation_objects + runtime_objects + dependency_objects + group_objects(
            'compiler', 'compiler_x86_64', 'compiler_x86', 'disassembler', 'dex2oat_library', 'windows')
        outputs = {'dex2oat.exe': common + group_objects('dex2oat_binary'),
                   'oatdump.exe': common + group_objects('oatdump'),
                   'profman.exe': common + group_objects('profman'),
                   'codegen-probe.exe': common + group_objects('probe')}
        with (out / 'link.log').open('w') as log:
            for name, inputs in outputs.items():
                run(link_command + list(map(str, inputs)) + libraries + ['-o', str(out / name)], log)
                headers = run(['x86_64-w64-mingw32-objdump', '-p', str(out / name)], log)
                if 'HIGHLOW' in headers or any(flag not in headers for flag in ('HIGH_ENTROPY_VA', 'DYNAMIC_BASE', 'NX_COMPAT')):
                    raise ValueError('Unsafe native TLS relocation or missing ASLR/NX: ' + name)
                # art_quick_do_long_jump changes RSP and RIP without a matching shadow stack.
                if 'CETCOMPAT' in headers.upper().replace(' ', '').replace('_', ''):
                    raise ValueError('ART binaries must not be marked CET-compatible: ' + name)
        if args.java_build:
            # dex2oat runs imageless against the same seven-jar boot class path as the VM.
            spec = importlib.util.spec_from_file_location('art_host_vm_build', REPO / 'scripts/art-vm-build.py')
            host = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(host)
            java_root = Path(args.java_build).resolve()
            _, jars, _ = host.java_inputs(java_root)
            (out / 'boot').mkdir()
            rows = []
            for row in jars:
                shutil.copyfile(java_root / row['file'], out / 'boot' / (row['name'] + '.jar'))
                rows.append({'file': row['name'] + '.jar', 'sha256': digest(out / 'boot' / (row['name'] + '.jar'))})
            (out / 'boot/boot-classpath.json').write_text(json.dumps(
                {'java_build_report_sha256': digest(java_root / 'java-build-report.json'), 'jars': rows}, indent=2) + '\n')
            result['boot_classpath'] = [row['file'] for row in rows]
        palette = link / 'AndroDos.ArtPalette.System.dll'
        shutil.copyfile(palette, out / palette.name)
        result['outputs'] = [{'file': name, 'bytes': (out / name).stat().st_size, 'sha256': digest(out / name)}
                             for name in ('dex2oat.exe', 'oatdump.exe', 'profman.exe', 'codegen-probe.exe',
                                          palette.name)]
        result['runtime_objects_linked'] = len(runtime_objects) + len(foundation_objects) + len(dependency_objects)
        # A6 M-c: what the app runtime links for the JIT (art-vm-windows-java-build.py
        # --compiler): the compiler as dex2oat links it, the disassembler it refers to,
        # and the registration of jit_create() with the runtime.
        result['jit_link'] = {'groups': list(JIT_GROUPS), 'objects': [
            {'file': row['file'], 'object': row['file'].replace('/', '_') + '.o', 'sha256': row['object_sha256']}
            for row in result['sources'] if row['group'] in JIT_GROUPS]}
        result['compiled'] = len(result['sources'])
        result['passed'] = True
    except BaseException as error:
        result['error'] = str(error)
        raise
    finally:
        save()
    print(json.dumps({key: result.get(key) for key in ('passed', 'compiled', 'layout', 'outputs')}, indent=2))


if __name__ == '__main__':
    main()
