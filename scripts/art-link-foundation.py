"""Strictly link real ART foundation libraries; never report this as an ART VM."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
import time
import zipfile


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--snapshot', required=True)
    parser.add_argument('--output', required=True)
    parser.add_argument('--profile', choices=['host-foundation', 'host-dex', 'android-palette'], required=True)
    parser.add_argument('--cxx', help='Explicit host C++ compiler (otherwise prefer clang++-18)')
    parser.add_argument('--arch', choices=['x64', 'arm64'], default='x64')
    parser.add_argument('--fixtures', help='Official-tool DEX/APK fixtures required for host-dex')
    args = parser.parse_args()
    if args.profile == 'host-dex' and not args.fixtures:
        parser.error('--fixtures is required for host-dex')
    if os.name == 'nt':
        raise SystemExit('This is a Linux build-host stage, not a Windows runtime')
    root = Path(__file__).resolve().parents[1]
    snapshot = Path(args.snapshot).resolve()
    source = snapshot / 'source'
    out = Path(args.output).resolve()
    if out.is_relative_to(snapshot):
        raise SystemExit('The output directory must be outside the verified source snapshot')
    out.mkdir(parents=True, exist_ok=True)
    build = out / 'build'
    if (build / 'CMakeCache.txt').exists() or (out / 'report.json').exists():
        raise SystemExit('Use a fresh output directory; stale linked libraries are not accepted')
    build.mkdir(exist_ok=True)
    profile = json.loads((root / 'art/link/source-profile.json').read_text())
    manifest = json.loads((snapshot / 'source-manifest.json').read_text())
    by_path = {entry['file']: entry for entry in manifest}
    steps = []
    report = {
        'kind': 'Strict ART foundation linking, not libart or VM execution',
        'workflow_commit': os.environ.get('GITHUB_SHA'),
        'art_commit': profile['art_commit'],
        'profile': args.profile, 'arch': args.arch, 'platform': platform.platform(),
        'configuration': profile, 'source_verification': False, 'source_modified': False,
        'steps': steps, 'libraries': [], 'tests': {'status': 'not-run'},
        'source_audit': [], 'libart_linked': False, 'java_executed': False,
        'apk_executed': False, 'windows_execution': False, 'status': 'blocked',
        'production_configuration': False, 'palette_system_backend_supplied': False,
        'automatic_stack_initialization': 'zero',
    }

    def run(command, label, timeout=180):
        start = time.monotonic()
        try:
            result = subprocess.run(command, capture_output=True, text=True,
                                    encoding='utf-8', errors='replace', timeout=timeout)
            status, output = result.returncode, result.stdout + result.stderr
        except subprocess.TimeoutExpired as error:
            status = 124
            output = str(error)
        (out / (label + '.log')).write_text(output)
        step = {'command': command, 'exit': status, 'seconds': time.monotonic() - start,
                'log': label + '.log',
                'errors': [line[:1800] for line in output.splitlines()
                           if re.search(r'error:|undefined (?:reference|symbol)|not found|CMake Error', line)][:30]}
        steps.append(step)
        if status:
            print(label + ' failed:\n' + output[-14000:])
        return step, output

    def verify_source(file):
        rel = (file.relative_to(snapshot) if file.is_relative_to(snapshot)
               else Path('source') / file.relative_to(source)).as_posix()
        spec = by_path[rel]
        data = file.read_bytes()
        if len(data) != spec['bytes'] or hashlib.sha256(data).hexdigest() != spec['sha256']:
            raise ValueError('Source mismatch: ' + rel)
        return spec

    try:
        for entry in manifest:
            verify_source(snapshot / entry['file'])
        report['source_verification'] = True
        report['applied_patches'] = []
        if args.profile in ['host-foundation', 'host-dex']:
            compiled_source = out / 'compiled-source'
            shutil.copytree(source, compiled_source)
            source = compiled_source
            report['compiled_source_root'] = 'compiled-source'
            report['original_snapshot_modified'] = False
            policy = json.loads((root / 'art/link/host-patches.json').read_text())
            for patch in policy:
                file = source / patch['file']
                original_spec = verify_source(file)
                original_bytes = file.read_bytes()
                original = original_bytes.decode('utf-8')
                if original.count(patch['old']) != 1:
                    raise ValueError('Ambiguous host patch: ' + patch['file'])
                preserved = out / 'original-source' / patch['file']
                preserved.parent.mkdir(parents=True, exist_ok=True)
                preserved.write_bytes(original_bytes)
                changed = original.replace(patch['old'], patch['new']).encode('utf-8')
                file.write_bytes(changed)
                report['applied_patches'].append({
                    **patch, 'original_sha256': original_spec['sha256'],
                    'compiled_sha256': hashlib.sha256(changed).hexdigest(),
                    'preserved_original': str(preserved.relative_to(out)),
                })
            report['source_modified'] = bool(report['applied_patches'])
        flags = json.loads((snapshot / 'generated-flags/report.json').read_text())
        for spec in flags['files']:
            file = snapshot / spec['file']
            if hashlib.sha256(file.read_bytes()).hexdigest() != spec['sha256']:
                raise ValueError('Generated flags mismatch: ' + spec['file'])
        report['aconfig_mode'] = flags['mode']
        mapping = {'ARTBASE': ('art/libartbase', profile['sources']['artbase']),
                   'BASE': ('system/libbase', profile['sources']['base']),
                   'LOG': ('system/logging/liblog', profile['sources']['log']),
                   'ZIP': ('system/libziparchive', profile['sources']['ziparchive'])}
        if args.profile == 'host-dex':
            mapping.update({'DEX': ('art/libdexfile', profile['sources']['dexfile']),
                            'PROFILE': ('art/libprofile', profile['sources']['profile'])})
        if args.profile in ['host-foundation', 'host-dex']:
            lines = []
            for name, (folder, files) in mapping.items():
                paths = [source / folder / item for item in files]
                report['source_audit'].extend(verify_source(f) for f in paths)
                lines.append('set(' + name + '_SOURCES ' +
                             ' '.join('"' + f.as_posix() + '"' for f in paths) + ')')
            (build / 'source-lists.cmake').write_text('\n'.join(lines) + '\n')
            generator = source / 'art/tools/generate_operator_out.py'
            headers = [source / 'art/libartbase' / h for h in profile['operator_headers']]
            report['operator_inputs'] = [verify_source(f) for f in [generator] + headers]
            step, generated = run([sys.executable, str(generator), str(source / 'art/libartbase')] +
                                  [str(h) for h in headers], 'generate-operators')
            if step['exit']:
                raise RuntimeError('Original enum operator generator failed')
            (build / 'operator_out.cc').write_text(generated)
            report['operator_output'] = {'sha256': hashlib.sha256((build / 'operator_out.cc').read_bytes()).hexdigest(),
                                         'bytes': (build / 'operator_out.cc').stat().st_size}
        if args.profile == 'host-dex':
            generator = source / 'art/tools/generate_operator_out.py'
            headers = [source / 'art/libdexfile' / h for h in profile['dex_operator_headers']]
            report['dex_operator_inputs'] = [verify_source(f) for f in [generator] + headers]
            step, generated = run([sys.executable, str(generator), str(source / 'art/libdexfile')] +
                                  [str(h) for h in headers], 'generate-dex-operators')
            if step['exit']:
                raise RuntimeError('Original DEX enum operator generator failed')
            (build / 'dex_operator_out.cc').write_text(generated)
            report['dex_operator_sha256'] = hashlib.sha256((build / 'dex_operator_out.cc').read_bytes()).hexdigest()
        report['palette_inputs'] = [verify_source(source / 'art' / p) for p in
                                   ['libartpalette/apex/palette.cc', 'libartpalette/libartpalette.map']]
        config = ['cmake', '-S', str(root / 'art/link'), '-B', str(build), '-G', 'Ninja',
                  '-DCMAKE_BUILD_TYPE=Release', '-DAOSP_SOURCE=' + str(source),
                  '-DGENERATED_FLAGS=' + str(snapshot / 'generated-flags')]
        if args.profile == 'android-palette':
            ndks = sorted((Path(os.environ.get('ANDROID_HOME', '/usr/local/lib/android/sdk')) / 'ndk')
                          .glob('*/build/cmake/android.toolchain.cmake'))
            if not ndks:
                raise RuntimeError('A real Android NDK is required')
            config += ['-DCMAKE_TOOLCHAIN_FILE=' + str(ndks[-1]),
                       '-DANDROID_ABI=' + ('x86_64' if args.arch == 'x64' else 'arm64-v8a'),
                       '-DANDROID_PLATFORM=android-35', '-DANDROID_STL=c++_shared']
        else:
            compiler = args.cxx or shutil.which('clang++-18') or shutil.which('clang++')
            if not compiler:
                raise RuntimeError('Clang is required')
            config += ['-DCMAKE_CXX_COMPILER=' + compiler, '-DCMAKE_CXX_FLAGS=-stdlib=libc++']
            report['host_cxx_standard_library'] = 'libc++ (same C++ library family used by AOSP)'
        if args.profile == 'host-dex':
            report['palette_host_backend'] = {
                'kind': 'AndroDos Linux-host timed-trace implementation; not Android system palette',
                'implemented': ['PaletteTraceEnabled', 'PaletteTraceBegin', 'PaletteTraceEnd'],
                'other_apis': 'Original client returns PALETTE_STATUS_NOT_SUPPORTED',
                'source_sha256': hashlib.sha256((root / 'art/link/palette-host.cc').read_bytes()).hexdigest(),
                'production_android_backend': False, 'windows_backend': False}
            report['palette_host_backend_supplied'] = True
            config.append('-DANDRODOS_DEX_STAGE=ON')
        step, output = run(config, 'configure')
        if step['exit']:
            raise RuntimeError('CMake configuration failed')
        targets = (['artpalette_original'] if args.profile == 'android-palette' else
                   ['log_original', 'base_original', 'ziparchive_original',
                    'artpalette_original', 'artbase_original', 'art_foundation_smoke'])
        if args.profile == 'host-dex':
            targets += ['palette_host_backend', 'art_palette_host_smoke', 'dexfile_original', 'profile_original', 'art_dex_smoke']
        failures = []
        for target in targets:
            step, output = run(['cmake', '--build', str(build), '--target', target,
                                '--parallel', '4', '--verbose'], 'build-' + target, 360)
            if step['exit']:
                failures.append(target)
                break
        readelf = shutil.which('readelf') or shutil.which('llvm-readelf')
        if not readelf:
            raise RuntimeError('readelf is required for linked binary inspection')
        expected_machine = 183 if args.arch == 'arm64' else 62
        for file in sorted(build.glob('lib*.so')):
            header = file.read_bytes()[:64]
            if header[:6] != b'\x7fELF\x02\x01' or struct.unpack_from('<H', header, 16)[0] != 3:
                raise ValueError('Expected little-endian ELF64 shared object: ' + file.name)
            machine = struct.unpack_from('<H', header, 18)[0]
            if machine != expected_machine:
                raise ValueError('Unexpected ELF architecture: ' + file.name)
            step, elf = run([readelf, '--wide', '--dynamic', '--dyn-syms', '--version-info', '--relocs',
                             str(file)], 'elf-' + file.name)
            if step['exit']:
                raise RuntimeError('ELF inspection failed: ' + file.name)
            imports, exports = [], []
            for line in elf.splitlines():
                fields = line.strip().split(maxsplit=7)
                if len(fields) == 8 and re.fullmatch(r'\d+:', fields[0]):
                    name = fields[7].split(' ')[0]
                    if fields[6] == 'UND':
                        imports.append(name)
                    elif fields[4] in ['GLOBAL', 'WEAK']:
                        exports.append(name)
            data = file.read_bytes()
            report['libraries'].append({
                'file': str(file.relative_to(out)), 'bytes': len(data),
                'sha256': hashlib.sha256(data).hexdigest(), 'elf_machine': machine,
                'needed_libraries': re.findall(r'\(NEEDED\).*?\[([^\]]+)\]', elf),
                'soname': re.findall(r'\(SONAME\).*?\[([^\]]+)\]', elf),
                'exported_symbols': sorted(set(exports)), 'imported_symbols': sorted(set(imports)),
                'relocation_types': sorted(set(re.findall(r'\bR_(?:X86_64|AARCH64)_[A-Z0-9_]+', elf))),
                'inspection_log': step['log'], 'strict_no_undefined_link': True,
                'import_note': 'ELF imports are references to linked runtime dependencies, not unresolved-link successes.',
            })
        if failures:
            report['blocked_targets'] = failures
            raise RuntimeError('Original source build/link failed: ' + ', '.join(failures))
        if args.profile in ['host-foundation', 'host-dex']:
            if args.profile == 'host-dex':
                step, output = run([str(build / 'art_palette_host_smoke')], 'palette-host-contract', 30)
                if step['exit']:
                    raise RuntimeError('Host palette implementation contract failed')
                report['palette_host_tests'] = json.loads(output)
                # A genuinely missing backend must still be fatal in the original client.
                library = build / 'libartpalette-system.so'
                parked = build / 'libartpalette-system.parked'
                library.rename(parked)
                try:
                    rejected, missing_output = run([str(build / 'art_palette_host_smoke')],
                                                   'palette-missing-backend', 30)
                finally:
                    parked.rename(library)
                if rejected['exit'] == 0 or 'libartpalette-system.so' not in missing_output:
                    raise ValueError('Missing palette backend was not rejected')
                report['palette_host_tests']['missing_backend_rejected'] = True
            with zipfile.ZipFile(out / 'valid.zip', 'w', zipfile.ZIP_DEFLATED) as archive:
                archive.writestr('metadata.txt', 'androdos foundation archive')
            (out / 'invalid.zip').write_bytes(b'not a zip archive')
            step, output = run([str(build / 'art_foundation_smoke'), str(out / 'valid.zip'),
                                str(out / 'invalid.zip')], 'foundation-smoke', 30)
            report['tests'] = {'status': 'passed' if step['exit'] == 0 else 'blocked',
                               'step': step, 'output': output}
            if step['exit']:
                raise RuntimeError('Linked ART foundation smoke checks failed')
            report['status'] = 'host-foundation-linked-and-tested'
            if args.profile == 'host-dex':
                step, output = run([sys.executable, str(root / 'scripts/art-dex-tests.py'),
                                    '--executable', str(build / 'art_dex_smoke'),
                                    '--fixtures', str(Path(args.fixtures).resolve()),
                                    '--output', str(out / 'dex-tests')], 'dex-acceptance', 90)
                if step['exit']:
                    raise RuntimeError('Original libdexfile/libprofile acceptance failed')
                checks = json.loads((out / 'dex-tests/summary.json').read_text())
                if checks.get('passed') is not True or checks.get('java_executed') is not False:
                    raise ValueError('Invalid DEX acceptance result')
                report['dex_tests'] = checks
                report['status'] = 'host-dex-and-profile-linked-and-tested'
        else:
            report['tests'] = {'status': 'not-run-cross-compiled'}
            report['status'] = 'android-palette-linked-not-executed'
    except Exception as error:
        report['status'] = 'blocked'
        report['error'] = str(error)
    finally:
        (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
        compact = {k: v for k, v in report.items() if k not in ['source_audit', 'configuration']}
        (out / 'compact-report.json').write_text(json.dumps(compact, indent=2) + '\n')
        print('ART_LINK_JSON_BEGIN')
        print(json.dumps(compact, separators=(',', ':')))
        print('ART_LINK_JSON_END')
    return 1 if report['status'] == 'blocked' else 0


if __name__ == '__main__':
    raise SystemExit(main())
