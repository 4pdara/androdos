#!/usr/bin/env python3
"""A6 M2 on Windows x64: dex2oat.exe compiles real DEX code to x86-64 OAT files.

Runs the Windows-built ART compiler without a boot image (imageless mode against
the source-built boot class path), checks the OAT files with oatdump.exe and with
an independent ELF/OAT header reader, writes the probe trampolines and JNI stubs,
and gates all generated code on the TEB-slot Thread access. Compiled code is
never loaded into a runtime or executed here (that is M1/M-a).
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import time

REPO = Path(__file__).resolve().parents[1]


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', required=True, help='art-compiler-windows-build.py output')
    parser.add_argument('--fixtures', required=True, help='Signed DEX/APK fixtures')
    parser.add_argument('--output', required=True)
    parser.add_argument('--objdump', help='x86-64 disassembler for the code gate')
    args = parser.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ('amd64', 'x86_64'),
            'Actual Windows x64 required')
    compiler = Path(args.compiler).resolve()
    fixtures = Path(args.fixtures).resolve()
    out = Path(args.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    build = json.loads((compiler / 'report.json').read_text())
    result = {'passed': False, 'windows': platform.platform(), 'windows_release': platform.release(),
              'windows_version': platform.version(), 'image': os.environ.get('ImageOS'),
              'image_version': os.environ.get('ImageVersion'),
              'compiler_report_sha256': digest(compiler / 'report.json'), 'compiled_code_loaded': False,
              'compiled_code_executed': False, 'cases': []}

    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2) + '\n')

    def run(label, command, cwd, timeout=900):
        start = time.monotonic()
        process = subprocess.run([str(value) for value in command], cwd=cwd, capture_output=True, text=True,
                                 encoding='utf-8', errors='replace', timeout=timeout)
        record = {'case': label, 'command': [str(value) for value in command], 'exit': process.returncode,
                  'seconds': round(time.monotonic() - start, 2)}
        (out / (label + '.stdout.log')).write_text(process.stdout, encoding='utf-8')
        (out / (label + '.stderr.log')).write_text(process.stderr, encoding='utf-8')
        result['cases'].append(record)
        save()
        print(json.dumps(record), flush=True)
        if process.returncode:
            print(process.stderr[-6000:], file=sys.stderr)
        return process, record

    save()
    try:
        require(build['passed'] and build['layout']['equal'], 'The compiler build did not pass')
        for row in build['outputs']:
            require(digest(compiler / row['file']) == row['sha256'], 'Changed compiler output: ' + row['file'])
        boot = json.loads((compiler / 'boot/boot-classpath.json').read_text())
        for row in boot['jars']:
            require(digest(compiler / 'boot' / row['file']) == row['sha256'], 'Changed boot jar: ' + row['file'])
        manifest = json.loads((fixtures / 'manifest.json').read_text())
        for row in manifest['files']:
            path = fixtures / row['file']
            require(path.parent == fixtures and digest(path) == row['sha256'], 'Changed fixture: ' + row['file'])

        # Work directory: the tools, the boot class path and the inputs, all addressed
        # by relative paths (ART splits class paths on ':', which Windows drive paths contain).
        work = out / 'work'
        work.mkdir()
        for row in build['outputs']:
            shutil.copyfile(compiler / row['file'], work / row['file'])
        shutil.copytree(compiler / 'boot', work / 'boot')
        shutil.copyfile(fixtures / 'java-fixture.apk', work / 'java-fixture.apk')

        # 1. Trampolines and JNI stubs from the same compiler.
        probe = out / 'probe'
        probe.mkdir()
        process, record = run('codegen-probe', [work / 'codegen-probe.exe', probe], work, timeout=300)
        require(process.returncode == 0, 'codegen-probe.exe failed')

        # 2. dex2oat, imageless: -Xbootclasspath without --boot-image.
        jars = [row['file'] for row in boot['jars']]

        def compile_case(label, dex, excluded):
            classpath = ':'.join('boot/' + name for name in jars if name != excluded)
            target = Path(label + '.odex')
            command = [work / 'dex2oat.exe', '--dex-file=' + dex, '--dex-location=' + dex,
                       '--oat-file=' + target.as_posix(), '--instruction-set=x86_64',
                       '--compiler-filter=speed', '--android-root=.', '-j2', '--dump-stats',
                       # Imageless mode still requires a non-zero --base (dex2oat.cc).
                       '--base=0x70000000',
                       '--runtime-arg', '-Xbootclasspath:' + classpath,
                       '--runtime-arg', '-Xbootclasspath-locations:' + classpath,
                       # The SS heap reserves two spaces of -Xmx inside the 1 GiB MemMap budget,
                       # and the Windows runtime requires the JIT off (dex2oat never uses it).
                       '--runtime-arg', '-Xms64m', '--runtime-arg', '-Xmx256m',
                       '--runtime-arg', '-Xusejit:false']
            process, record = run('dex2oat-' + label, command, work)
            require(process.returncode == 0, 'dex2oat.exe failed for ' + label)
            odex, vdex = work / target, work / (label + '.vdex')
            require(odex.is_file() and vdex.is_file(), 'dex2oat.exe wrote no OAT/VDEX for ' + label)
            shutil.copyfile(odex, out / odex.name)
            shutil.copyfile(vdex, out / vdex.name)
            log = process.stdout + process.stderr
            stats = {name: int(value) for name, value in re.findall(r'OptStat#(\w+): (\d+)', log)}
            attempted = re.search(r'Attempted compilation of (\d+) methods: [0-9.]+% \((\d+)\) compiled', log)
            require(attempted is not None, 'dex2oat.exe reported no compilation statistics for ' + label)
            stats['attempted_methods'], stats['compiled_methods'] = map(int, attempted.groups())
            record.update({'odex': odex.name, 'odex_bytes': odex.stat().st_size, 'odex_sha256': digest(odex),
                           'vdex_bytes': vdex.stat().st_size, 'vdex_sha256': digest(vdex),
                           'dump_stats': stats})
            # oatdump.exe: header and every method, without disassembly (the gate disassembles).
            # Opening an OAT file maps its ELF segments at fixed addresses, which the Windows
            # MemMap backend does not offer yet (M-a); the result is recorded, not required.
            dump, dump_record = run('oatdump-' + label,
                                    [work / 'oatdump.exe', '--oat-file=' + target.as_posix(), '--no-disassemble',
                                     '--runtime-arg', '-Xbootclasspath:' + classpath,
                                     '--runtime-arg', '-Xbootclasspath-locations:' + classpath], work)
            text = dump.stdout
            sizes = [int(size) for size in re.findall(r'CODE: \(code_offset=0x[0-9a-f]+ size=(\d+)\)', text)]
            failure = re.findall(r'Failed to open oat file[^\n]*', dump.stderr)
            record['oatdump'] = {'exit': dump.returncode, 'open_error': failure[0][:400] if failure else None,
                                 'compiled_methods': sum(1 for size in sizes if size > 0),
                                 'code_bytes': sum(sizes),
                                 'methods_without_code': text.count('NO CODE!'),
                                 'thread_register': (re.findall(r'thread-register = (\S+)', text) or [None])[0],
                                 'version': (re.findall(r'^MAGIC:\s*\n(\S.*)$', text, re.MULTILINE) or [None])[0]}
            save()
            return work / target

        oat_files = [compile_case('fixture', 'java-fixture.apk', None)]
        for name in ('okhttp.jar', 'conscrypt.jar'):
            if name in jars:
                shutil.copyfile(compiler / 'boot' / name, work / name)
                oat_files.append(compile_case(name[:-4], name, name))

        # 3. Code gate over everything generated on this host.
        command = [sys.executable, REPO / 'scripts/art-compiler-code-gate.py', '--probe', probe,
                   '--output', out / 'code-gate.json']
        if args.objdump:
            command += ['--objdump', args.objdump]
        for path in oat_files:
            command += ['--oat', path]
        process, record = run('code-gate', command, out)
        require(process.returncode == 0, 'Generated code failed the TEB thread-slot gate')
        gate = json.loads((out / 'code-gate.json').read_text())
        result['code_gate'] = {'probe_slot_loads': gate['probe']['slot_loads'],
                               'probe_blobs': gate['probe']['blobs'],
                               'oat': [{key: row[key] for key in ('file', 'bytes', 'text_bytes', 'code_bodies',
                                                                  'code_bytes', 'slot_loads', 'instructions',
                                                                  'constant_area_bytes')}
                                       | {'thread_register': row['header']['key_value_store'].get('thread-register'),
                                          'version': row['header']['version'],
                                          'dex_file_count': row['header']['dex_file_count']}
                                       for row in gate['oat']]}
        result['passed'] = True
    except BaseException as error:
        result['error'] = str(error)
        raise
    finally:
        save()
    print(json.dumps({key: result.get(key) for key in ('passed', 'code_gate')}, indent=2))


if __name__ == '__main__':
    main()
