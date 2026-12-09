#!/usr/bin/env python3
"""A6 M1/M-a on Windows x64: a fixture runs as compiled code inside the AppContainer.

dex2oat.exe compiles the fixture jar on this host with the engine's own boot class
path (and its locations) and class-loader context; a second copy, whose odex gets
the Linux-style thread-register value, is the interpreted reference and the negative
control. The engine stages both read-only with their SHA-256 checked and runs them
without -Xint (art-compiled-test). Product apps are untouched and stay on -Xint.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import time

REPO = Path(__file__).resolve().parents[1]
# The engine's boot class path (engine/src/sandbox.cpp): paths and locations alike.
BOOT = ['core-oj.jar', 'core-libart.jar', 'okhttp.jar', 'bouncycastle.jar', 'apache-xml.jar', 'core-icu4j.jar',
        'conscrypt.jar']
WINDOWS_VALUE = b'windows-teb-tls-slot-63'
LINUX_VALUE = b'linux-gs-thread-pointer'


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', required=True, help='art-compiler-windows-build.py output')
    parser.add_argument('--fixture', required=True, help='art-compiled-fixture.py output')
    parser.add_argument('--native-build', required=True, help='art-vm-windows-java-build.py output')
    parser.add_argument('--engine', required=True)
    parser.add_argument('--output', required=True)
    parser.add_argument('--objdump')
    args = parser.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ('amd64', 'x86_64'),
            'Actual Windows x64 required')
    compiler, fixture = Path(args.compiler).resolve(), Path(args.fixture).resolve()
    native, engine = Path(args.native_build).resolve(), Path(args.engine).resolve()
    out = Path(args.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    result = {'passed': False, 'windows': platform.platform(), 'image_version': os.environ.get('ImageVersion'),
              'engine_sha256': digest(engine), 'product_apps_interpreted': True, 'cases': []}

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
            print(process.stderr[-8000:], file=sys.stderr)
        return process, record

    save()
    try:
        build = json.loads((compiler / 'report.json').read_text())
        require(build['passed'] and build['layout']['equal'], 'The compiler build did not pass')
        for row in build['outputs']:
            require(digest(compiler / row['file']) == row['sha256'], 'Changed compiler output: ' + row['file'])
        bundle = json.loads((native / 'report.json').read_text())
        runtime = native / 'runtime'
        for row in bundle['outputs']:
            require(digest(runtime / row['file']) == row['sha256'], 'Changed Windows runtime bundle: ' + row['file'])
        # dex2oat records the boot class path checksums; the runtime compares them.
        for name in BOOT:
            require(digest(compiler / 'boot' / name) == digest(runtime / 'boot' / name),
                    'dex2oat and the runtime must use the same boot jar: ' + name)
        manifest = json.loads((fixture / 'manifest.json').read_text())
        jar = fixture / 'compiled-fixture.jar'
        require(digest(jar) == manifest['jar']['sha256'], 'Changed compiled fixture jar')
        # A Windows checkout may turn the source's line ends into CRLF.
        source = (REPO / manifest['source']['file']).read_bytes().replace(b'\r\n', b'\n')
        require(hashlib.sha256(source).hexdigest() == manifest['source']['sha256'], 'Fixture source changed')
        result['fixture'] = manifest['jar']

        work = out / 'work'
        (work / 'oat/x86_64').mkdir(parents=True)
        for row in build['outputs']:
            shutil.copyfile(compiler / row['file'], work / row['file'])
        shutil.copytree(compiler / 'boot', work / 'boot')
        compiled = out / 'compiled'
        (compiled / 'oat/x86_64').mkdir(parents=True)
        classpath = ':'.join('boot/' + name for name in BOOT)
        for name in ('compiled-fixture', 'keyless-fixture'):
            shutil.copyfile(jar, work / (name + '.jar'))
            # The jar's location as the app process names it: the guest's "/" is the runtime
            # directory where the engine stages it (art/windows/java/guest_system_mount.hpp).
            command = [work / 'dex2oat.exe', f'--dex-file={name}.jar', f'--dex-location=/{name}.jar',
                       f'--oat-file=oat/x86_64/{name}.odex', '--instruction-set=x86_64', '--compiler-filter=speed',
                       '--class-loader-context=PCL[]', '--android-root=.', '-j2', '--dump-stats', '--base=0x70000000',
                       '--runtime-arg', '-Xbootclasspath:' + classpath,
                       '--runtime-arg', '-Xbootclasspath-locations:' + classpath,
                       '--runtime-arg', '-Xms64m', '--runtime-arg', '-Xmx256m', '--runtime-arg', '-Xusejit:false']
            process, record = run('dex2oat-' + name, command, work)
            require(process.returncode == 0, 'dex2oat.exe failed for ' + name)
            for suffix in ('odex', 'vdex'):
                shutil.copyfile(work / f'oat/x86_64/{name}.{suffix}', compiled / f'oat/x86_64/{name}.{suffix}')
        shutil.copyfile(jar, compiled / 'compiled-fixture.jar')
        # Negative control: the same odex as compiled by a Linux-style dex2oat would read.
        keyless = compiled / 'oat/x86_64/keyless-fixture.odex'
        data = keyless.read_bytes()
        require(data.count(WINDOWS_VALUE) == 1 and len(WINDOWS_VALUE) == len(LINUX_VALUE),
                'The thread-register value must occur once in the odex')
        keyless.write_bytes(data.replace(WINDOWS_VALUE, LINUX_VALUE))
        hashes = {name: digest(compiled / name) for name in
                  ('compiled-fixture.jar', 'oat/x86_64/compiled-fixture.odex', 'oat/x86_64/keyless-fixture.odex')}
        result['staged'] = {name: {'sha256': value, 'bytes': (compiled / name).stat().st_size}
                            for name, value in hashes.items()}

        # The compiled fixture passes the TEB-slot code gate; name every entrypoint it calls.
        probe = out / 'probe'
        probe.mkdir()
        process, _ = run('codegen-probe', [work / 'codegen-probe.exe', probe], work, timeout=300)
        require(process.returncode == 0, 'codegen-probe.exe failed')
        command = [sys.executable, REPO / 'scripts/art-compiler-code-gate.py', '--probe', probe,
                   '--oat', compiled / 'oat/x86_64/compiled-fixture.odex', '--output', out / 'code-gate.json']
        if args.objdump:
            command += ['--objdump', args.objdump]
        process, _ = run('code-gate', command, out)
        require(process.returncode == 0, 'The compiled fixture failed the TEB thread-slot gate')
        gate = json.loads((out / 'code-gate.json').read_text())
        result['code_gate'] = {key: gate['oat'][0][key] for key in ('code_bodies', 'slot_loads', 'instructions',
                                                                   'entrypoints_called')}

        # Compiled code in the AppContainer.
        process, record = run('art-compiled-test', [engine, 'art-compiled-test', runtime, compiled,
                                                    hashes['compiled-fixture.jar'],
                                                    hashes['oat/x86_64/compiled-fixture.odex'],
                                                    hashes['oat/x86_64/keyless-fixture.odex']], out, timeout=300)
        require(process.returncode == 0, 'Compiled code did not pass inside the AppContainer')
        proof = json.loads(process.stdout.strip().splitlines()[-1])
        require(proof['passed'] is True and proof['appcontainer'] == 1 and proof['compiled_methods'] == 4 and
                proof['reference_interpreted'] == 4 and proof['checksum_cases'] == 5 and proof['suspend_rounds'] > 0 and
                proof['null_pointer_caught'] == 1 and proof['stack_overflow_depth'] > 1000 and
                proof['keyless_refused'] == 1 and proof['compiled_odex_opened'] == 1, 'Incorrect compiled-code proof')
        lines = [line for line in process.stderr.splitlines() if line.startswith('ANDRODOS_COMPILED_')]
        result['proof'] = proof
        result['proof_lines'] = lines
        result['passed'] = True
    except BaseException as error:
        result['error'] = str(error)
        raise
    finally:
        save()
    print(json.dumps({'passed': result['passed'], 'proof': result.get('proof')}, indent=2))


if __name__ == '__main__':
    main()
