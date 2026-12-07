#!/usr/bin/env python3
"""A6 M-b on Windows x64: the boot image of the product boot class path, built by dex2oat.exe.

profman.exe turns the pinned text profiles Android compiles its own boot image with
(ART's for the core libraries, frameworks/base's for the Framework; every class of the
AndroDos host services jar is added in full) into the binary boot profile. dex2oat.exe
then compiles the engine's boot class path (engine/src/sandbox.cpp, same order and
locations) into a multi-image boot image: speed-profile, the listed classes in the
image, base 0x70000000 (the runtime relocates it by up to 16 MiB; it must end below
0x7ffe0000, where Windows maps the shared user page), the Windows thread-slot key in
the first oat file. Every compiled body passes the TEB-slot code gate. The image goes
beside the boot jars of the runtime bundle (boot/x86_64), with the manifest the engine
verifies before it stages the image for run-app (boot/boot-image.sha256).
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import struct
import subprocess
import sys
import time
import zipfile

REPO = Path(__file__).resolve().parents[1]
LOCK = REPO / 'art/windows/boot-image/inputs.lock.json'
# The engine's product boot class path (engine/src/sandbox.cpp): paths and locations alike.
BOOT = ['core-oj', 'core-libart', 'okhttp', 'bouncycastle', 'apache-xml', 'core-icu4j', 'conscrypt', 'framework',
        'androdos-host']
BASE = 0x70000000
# ART_BASE_ADDRESS plus the largest relocation (ART_BASE_ADDRESS_MAX_DELTA) must leave the
# whole reservation below KUSER_SHARED_DATA (0x7ffe0000) in the low 4 GiB.
RESERVATION_LIMIT = 0x7ffe0000 - (BASE + 0x1000000)
WINDOWS_VALUE = 'windows-teb-tls-slot-63'


def digest(path):
    value = hashlib.sha256()
    with open(path, 'rb') as stream:
        for chunk in iter(lambda: stream.read(1 << 22), b''):
            value.update(chunk)
    return value.hexdigest()


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def stems():
    return ['boot' if index == 0 else 'boot-' + name for index, name in enumerate(BOOT)]


def dex_class_descriptors(jar):
    """Class descriptors defined in a jar's classes*.dex (header, type_ids, class_defs)."""
    names = []
    with zipfile.ZipFile(jar) as archive:
        for entry in sorted(name for name in archive.namelist() if name.startswith('classes') and name.endswith('.dex')):
            dex = archive.read(entry)
            require(dex[:4] == b'dex\n', 'Not a dex file: ' + entry)

            def word(offset):
                return struct.unpack_from('<I', dex, offset)[0]
            string_ids, type_ids, class_defs, class_count = word(0x3C), word(0x44), word(0x64), word(0x60)

            def string(index):
                offset = word(string_ids + 4 * index)
                while dex[offset] & 0x80:  # uleb128 UTF-16 length
                    offset += 1
                offset += 1
                return dex[offset:dex.index(b'\0', offset)].decode('utf-8', 'surrogatepass')
            names += [string(word(type_ids + 4 * word(class_defs + 32 * index))) for index in range(class_count)]
    return names


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', required=True, help='art-compiler-windows-build.py output')
    parser.add_argument('--inputs', required=True, help='art-boot-image-inputs.py output')
    parser.add_argument('--runtime', required=True, help='Runtime bundle (boot jars in boot/); receives the image')
    parser.add_argument('--framework', required=True, help='framework-dex-build.py output')
    parser.add_argument('--output', required=True)
    parser.add_argument('--objdump')
    parser.add_argument('--jobs', type=int, default=4)
    args = parser.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ('amd64', 'x86_64'),
            'Actual Windows x64 required')
    compiler, inputs = Path(args.compiler).resolve(), Path(args.inputs).resolve()
    runtime, out = Path(args.runtime).resolve(), Path(args.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    result = {'passed': False, 'windows': platform.platform(), 'image_version': os.environ.get('ImageVersion'),
              'boot_class_path': ['boot/%s.jar' % name for name in BOOT], 'base': hex(BASE), 'cases': []}

    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2) + '\n')

    def run(label, command, cwd, timeout=1800):
        start = time.monotonic()
        process = subprocess.run([str(value) for value in command], cwd=cwd, capture_output=True, text=True,
                                 encoding='utf-8', errors='replace', timeout=timeout)
        record = {'case': label, 'command': [str(value) for value in command], 'exit': process.returncode,
                  'seconds': round(time.monotonic() - start, 2)}
        (out / (label + '.stdout.log')).write_text(process.stdout, encoding='utf-8')
        (out / (label + '.stderr.log')).write_text(process.stderr, encoding='utf-8')
        result['cases'].append(record)
        save()
        print(json.dumps({key: record[key] for key in ('case', 'exit', 'seconds')}), flush=True)
        if process.returncode:
            print(process.stderr[-8000:], file=sys.stderr)
        return process, record

    save()
    try:
        build = json.loads((compiler / 'report.json').read_text())
        require(build['passed'] and build['layout']['equal'], 'The compiler build did not pass')
        for row in build['outputs']:
            require(digest(compiler / row['file']) == row['sha256'], 'Changed compiler output: ' + row['file'])
        lock = json.loads(LOCK.read_text())
        for row in lock['files']:
            path = inputs / row['name']
            require(path.stat().st_size == row['bytes'] and digest(path) == row['sha256'],
                    'Changed boot image input: ' + row['name'])
        manifest = json.loads((Path(args.framework) / 'report.json').read_text())
        framework = Path(args.framework).resolve() / manifest['output']['file']
        require(digest(framework) == manifest['output']['sha256'], 'Changed Framework candidate')
        jars = {name: runtime / 'boot' / (name + '.jar') for name in BOOT}
        jars['framework'] = framework
        result['jars'] = {name: {'sha256': digest(path), 'bytes': path.stat().st_size} for name, path in jars.items()}
        result['inputs'] = {row['name']: {'project': row['project'], 'commit': row['commit'], 'path': row['path'],
                                          'sha256': row['sha256']} for row in lock['files']}

        work = out / 'work'
        (work / 'boot/x86_64').mkdir(parents=True)
        for name in ('dex2oat.exe', 'profman.exe', 'codegen-probe.exe', 'AndroDos.ArtPalette.System.dll'):
            shutil.copyfile(compiler / name, work / name)
        for name, path in jars.items():
            shutil.copyfile(path, work / 'boot' / (name + '.jar'))
        locations = ['boot/%s.jar' % name for name in BOOT]

        # 1. The text profile: ART's and the Framework's, and all of the host services
        #    (not in either list; it is AndroDos code every app runs).
        host_classes = dex_class_descriptors(work / 'boot/androdos-host.jar')
        require(host_classes and all(name.startswith('Lcom/androdos/') for name in host_classes),
                'Unexpected host services classes')
        profile_text = b''.join((inputs / name).read_bytes().rstrip(b'\n') + b'\n'
                                for name in ('art-boot-image-profile.txt', 'framework-boot-image-profile.txt'))
        profile_text += ''.join('HSP%s->*\n' % name for name in host_classes).encode()
        (work / 'boot-image-profile.txt').write_bytes(profile_text)
        (work / 'preloaded-classes').write_bytes(b''.join(
            (inputs / name).read_bytes().rstrip(b'\n') + b'\n' for name in ('art-preloaded-classes',
                                                                             'framework-preloaded-classes')))
        result['profile'] = {'text_lines': profile_text.count(b'\n'), 'host_classes': len(host_classes),
                             'text_sha256': hashlib.sha256(profile_text).hexdigest()}
        command = [work / 'profman.exe', '--output-profile-type=boot', '--create-profile-from=boot-image-profile.txt',
                   '--reference-profile-file=boot.prof']
        for location in locations:
            command += ['--apk=' + location, '--dex-location=' + location]
        process, _ = run('profman', command, work, timeout=600)
        require(process.returncode == 0 and (work / 'boot.prof').stat().st_size > 1024, 'profman.exe failed')
        result['profile']['binary_bytes'] = (work / 'boot.prof').stat().st_size
        result['profile']['binary_sha256'] = digest(work / 'boot.prof')
        result['profile']['unmatched_entries'] = process.stderr.count('Could not find')

        # 2. The boot image.
        classpath = ':'.join(locations)
        command = [work / 'dex2oat.exe']
        for location in locations:
            command += ['--dex-file=' + location, '--dex-location=' + location]
        command += ['--image=boot/x86_64/boot.art', '--oat-file=boot/x86_64/boot.oat',
                    '--oat-location=boot/x86_64/boot.oat', '--instruction-set=x86_64',
                    '--compiler-filter=speed-profile', '--profile-file=boot.prof',
                    '--preloaded-classes=preloaded-classes', '--image-format=uncompressed', '--base=%#x' % BASE,
                    '--android-root=.', '-j%d' % args.jobs, '--avoid-storing-invocation', '--dump-timings',
                    '--runtime-arg', '-Xbootclasspath:' + classpath,
                    '--runtime-arg', '-Xbootclasspath-locations:' + classpath,
                    '--runtime-arg', '-Xms64m', '--runtime-arg', '-Xmx256m', '--runtime-arg', '-Xusejit:false']
        process, record = run('dex2oat-boot-image', command, work)
        require(process.returncode == 0, 'dex2oat.exe could not compile the boot image')
        result['compile_seconds'] = record['seconds']
        files = []
        for stem in stems():
            for extension in ('.art', '.oat', '.vdex'):
                path = work / 'boot/x86_64' / (stem + extension)
                require(path.is_file() and path.stat().st_size > 0, 'Missing boot image file: ' + path.name)
                files.append(path)
        require(sorted(path.name for path in (work / 'boot/x86_64').iterdir()) == sorted(path.name for path in files),
                'Unexpected boot image files')
        result['image'] = [{'file': 'boot/x86_64/' + path.name, 'bytes': path.stat().st_size, 'sha256': digest(path)}
                           for path in files]
        sizes = {kind: sum(row['bytes'] for row in result['image'] if row['file'].endswith(kind))
                 for kind in ('.art', '.oat', '.vdex')}
        result['sizes'] = sizes
        # The runtime reserves the images and oat files (with their vdex) in one range.
        require(sum(sizes.values()) < RESERVATION_LIMIT, 'The boot image does not fit below the shared user page')

        # 3. The code gate: every compiled body and trampoline reaches Thread* only
        #    through TEB slot 63; only the first oat file has a key-value store.
        probe = out / 'probe'
        probe.mkdir()
        process, _ = run('codegen-probe', [work / 'codegen-probe.exe', probe], work, timeout=300)
        require(process.returncode == 0, 'codegen-probe.exe failed')
        oats = [work / 'boot/x86_64' / (stem + '.oat') for stem in stems()]
        command = [sys.executable, REPO / 'scripts/art-compiler-code-gate.py', '--probe', probe, '--oat', oats[0],
                   '--output', out / 'code-gate.json']
        for path in oats[1:]:
            command += ['--boot-image-component', path]
        if args.objdump:
            command += ['--objdump', args.objdump]
        process, _ = run('code-gate', command, out, timeout=1800)
        require(process.returncode == 0, 'The boot image failed the TEB thread-slot gate')
        gate = json.loads((out / 'code-gate.json').read_text())
        require(gate['oat'][0]['header']['key_value_store'].get('thread-register') == WINDOWS_VALUE,
                'The first oat file lacks the Windows thread-register key')
        result['code_gate'] = [{key: row[key] for key in ('file', 'code_bodies', 'trampolines', 'slot_loads',
                                                          'instructions')} for row in gate['oat']]
        result['compiled_bodies'] = sum(row['code_bodies'] for row in gate['oat'])

        # 4. Into the runtime bundle, with the manifest the engine checks.
        target = runtime / 'boot/x86_64'
        if target.exists():
            shutil.rmtree(target)
        target.mkdir()
        for path in files:
            shutil.copyfile(path, target / path.name)
            require(digest(target / path.name) == digest(path), 'Copy changed ' + path.name)
        lines = ['androdos-boot-image 1']
        lines += ['jar %s boot/%s.jar' % (result['jars'][name]['sha256'], name) for name in BOOT]
        lines += ['file %s %d %s' % (row['sha256'], row['bytes'], row['file']) for row in result['image']]
        (runtime / 'boot/boot-image.sha256').write_bytes(('\n'.join(lines) + '\n').encode())
        result['manifest_sha256'] = digest(runtime / 'boot/boot-image.sha256')
        shutil.copyfile(runtime / 'boot/boot-image.sha256', out / 'boot-image.sha256')
        shutil.rmtree(work / 'boot')
        result['passed'] = True
    except BaseException as error:
        result['error'] = str(error)
        raise
    finally:
        save()
    print(json.dumps({key: result.get(key) for key in ('passed', 'compile_seconds', 'sizes', 'compiled_bodies')},
                     indent=2))


if __name__ == '__main__':
    main()
