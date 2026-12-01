"""End-to-end signed NativeActivity fixture checks and authentication negative cases."""
if not __debug__:
    raise RuntimeError('Optimized Python disables required validation; run without -O')
from pathlib import Path
import argparse
import hashlib
import json
import shutil
import struct
import subprocess
import zipfile


def pixel(data, x, y):
    if len(data) < 54 or data[:2] != b'BM':
        raise ValueError('Not a BMP screenshot')
    offset, dib = struct.unpack_from('<II', data, 10)
    width, height = struct.unpack_from('<ii', data, 18)
    planes, bits = struct.unpack_from('<HH', data, 26)
    compression = struct.unpack_from('<I', data, 30)[0]
    if dib < 40 or planes != 1 or bits not in [24, 32] or compression != 0 or width != 256 or abs(height) != 192:
        raise ValueError('Expected bounded 256x192 RGB client-surface BMP')
    row = y if height < 0 else height - y - 1
    stride = ((width * bits + 31) // 32) * 4
    at = offset + row * stride + x * (bits // 8)
    if at + 3 > len(data):
        raise ValueError('Truncated screenshot')
    b, g, r = data[at:at + 3]
    return [r, g, b]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--launcher', required=True)
    parser.add_argument('--engine', required=True)
    parser.add_argument('--fixtures', required=True)
    parser.add_argument('--abi', choices=['x86_64', 'arm64-v8a'], required=True)
    parser.add_argument('--output', required=True)
    args = parser.parse_args()
    out = Path(args.output).resolve()
    out.mkdir(parents=True, exist_ok=True)
    fixtures = Path(args.fixtures).resolve()
    manifest = json.loads((fixtures / 'native-apk-manifest.json').read_text())
    records = []

    def launch(label, apk, positive):
        target = out / label
        result = subprocess.run([str(Path(args.launcher).resolve()), str(apk), '--engine',
                                 str(Path(args.engine).resolve()), '--abi', args.abi, '--output', str(target)],
                                capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=60)
        item = {'case': label, 'exit': result.returncode, 'stdout': result.stdout, 'stderr': result.stderr}
        records.append(item)
        (out / 'cases.json').write_text(json.dumps(records, indent=2) + '\n')
        if positive:
            if result.returncode:
                raise RuntimeError(item)
            report = json.loads(result.stdout)
            engine = report['engine']
            assert report['build_approved_signature_verified_fixture'] is True, report
            assert report['engine_invoked'] is True and report['java_art_supported'] is False, report
            assert engine['appcontainer'] in [1, True] and engine['sid_match'] in [1, True], engine
            assert engine['guest_executed'] in [1, True] and engine['native_activity'] in [1, True], engine
            assert int(engine['frames']) >= 1 and int(engine['callbacks']) >= 2 and int(engine['log_calls']) >= 1, engine
            assert engine['protocol'] == 1 and engine['passed'] is True and int(engine['api_errors']) == 0, engine
            assert engine['profiles_removed'] is True and engine['workspace_removed'] is True, engine
            assert engine['art'] is False and engine['jni'] is False, engine
            assert engine['host_read'] == -5 and engine['peer_read'] == -5 and int(engine['frame_checksum']) != 0, engine
            assert int(engine['machine']) == (62 if args.abi == 'x86_64' else 183), engine
            return report, target
        assert result.returncode != 0, item
        report = json.loads(result.stderr)
        assert report['engine_invoked'] is False, item
        assert not target.exists(), 'Rejected APK created an engine output directory'
        return None, target

    screenshots = []
    for sample in manifest['samples']:
        apk = fixtures / sample['apk']
        assert hashlib.sha256(apk.read_bytes()).hexdigest() == sample['apk_sha256']
        report, target = launch('signed-' + sample['variant'], apk, True)
        assert report['apk_sha256'] == sample['apk_sha256']
        assert report['library_sha256'] == sample['libraries'][args.abi]['sha256']
        assert report['signer_certificate_sha256'] == sample['certificate_sha256']
        screenshot = (target / 'frame.bmp').read_bytes()
        for expected in sample['expected_pixels']:
            assert pixel(screenshot, expected['x'], expected['y']) == expected['rgba'][:3], sample
        screenshots.append(hashlib.sha256(screenshot).hexdigest())
    assert screenshots[0] != screenshots[1], 'Two distinct APK programs rendered the same captured frame'
    original = (fixtures / manifest['samples'][0]['apk']).read_bytes()
    tampered = bytearray(original)
    tampered[len(tampered) // 2] ^= 1
    file = out / 'tampered.apk'; file.write_bytes(tampered); launch('reject-tampered', file, False)
    file = out / 'appended.apk'; file.write_bytes(original + b'appended'); launch('reject-appended', file, False)
    file = out / 'unsigned.apk'
    with zipfile.ZipFile(file, 'w') as archive:
        archive.writestr('AndroidManifest.xml', (fixtures / 'manifest-a.bin').read_bytes())
        archive.writestr('lib/' + args.abi + '/libandrodos_sample.so', (fixtures / ('a-' + args.abi + '.so')).read_bytes())
    launch('reject-unsigned', file, False)
    file = out / 'traversal.apk'
    with zipfile.ZipFile(file, 'w') as archive:
        archive.writestr('../escape.txt', 'must not extract')
        archive.writestr('AndroidManifest.xml', (fixtures / 'manifest-a.bin').read_bytes())
    launch('reject-traversal-package', file, False)
    file = out / 'case-collision.apk'
    with zipfile.ZipFile(file, 'w') as archive:
        archive.writestr('AndroidManifest.xml', b'one')
        archive.writestr('androidmanifest.xml', b'two')
    launch('reject-case-collision-package', file, False)
    # Exercise the native loader directly with mutations of the actual NDK ELF.
    # These are isolated runtime negatives, never approved/signed APK successes.
    library = bytearray((fixtures / ('a-' + args.abi + '.so')).read_bytes())
    def layout(data):
        loads, tags = [], {}
        table = struct.unpack_from('<Q', data, 32)[0]
        for i in range(struct.unpack_from('<H', data, 56)[0]):
            at = table + i * 56
            kind = struct.unpack_from('<I', data, at)[0]
            off, addr = struct.unpack_from('<QQ', data, at + 8)
            size = struct.unpack_from('<Q', data, at + 32)[0]
            if kind == 1:
                loads.append((addr, off, size))
            if kind == 2:
                for pos in range(off, off + size, 16):
                    key, value = struct.unpack_from('<QQ', data, pos)
                    if key == 0:
                        break
                    tags.setdefault(key, []).append((pos, value))
        def offset(address):
            for addr, off, size in loads:
                if addr <= address < addr + size:
                    return off + address - addr
            raise RuntimeError('Negative control address is not file-backed')
        return tags, offset
    tags, offset = layout(library)
    strings = offset(tags[5][0][1])
    def name(index):
        at = strings + index
        return bytes(library[at:library.index(0, at)])
    def reject_native(label, file, expected):
        target = out / ('native-' + label)
        result = subprocess.run([str(Path(args.engine).resolve()), 'native-activity', str(file), str(target)],
                                capture_output=True, text=True, encoding='utf-8', timeout=30)
        item = {'case': 'native-' + label, 'exit': result.returncode,
                'stdout': result.stdout, 'stderr': result.stderr, 'scope': 'raw ELF negative control'}
        records.append(item)
        (out / 'cases.json').write_text(json.dumps(records, indent=2) + '\n')
        if result.returncode == 0 or expected not in result.stderr or target.exists():
            raise RuntimeError(item)
    def mutate_native(label, edit, reason):
        data = bytearray(library)
        edit(data)
        file = out / ('native-' + label + '.so')
        file.write_bytes(data)
        reject_native(label, file, reason)
    log_needed = next(at for at, value in tags[1] if name(value) == b'liblog.so')
    def remove_provider(data):
        struct.pack_into('<QQ', data, log_needed, 21, 0)  # DT_DEBUG=0, no provider requirement
    mutate_native('missing-provider', remove_provider, 'Unsupported NativeActivity import')
    mutate_native('unknown-import', lambda b: b.__setitem__(slice(None), b.replace(b'__android_log_write', b'__android_log_writx')),
                  'Unsupported NativeActivity import')
    mutate_native('unknown-provider', lambda b: b.__setitem__(slice(None), b.replace(b'liblog.so', b'libbad.so')),
                  'Unsupported NativeActivity system dependency')
    symbol_table = offset(tags[6][0][1])
    symbol_count = struct.unpack_from('<I', library, offset(tags[4][0][1]) + 4)[0]
    log_symbol = next(i for i in range(symbol_count)
                      if name(struct.unpack_from('<I', library, symbol_table + i * 24)[0]) == b'__android_log_write')
    rela = offset(tags[23][0][1])
    reloc = next(at for at in range(rela, rela + tags[2][0][1], 24)
                 if struct.unpack_from('<Q', library, at + 8)[0] >> 32 == log_symbol)
    mutate_native('host-import-addend', lambda b: struct.pack_into('<Q', b, reloc + 16, 1),
                  'host import relocation addend must be zero')
    reject_native('invalid-callback', fixtures / ('negative-callback-' + args.abi + '.so'),
                  'callback is not guest executable code')
    reject_native('api-error', fixtures / ('negative-api-error-' + args.abi + '.so'),
                  'execution or containment evidence failed')

    summary = {'kind': 'Actual signed native-only APK execution acceptance', 'abi': args.abi,
               'positive_apks': 2, 'authentication_negative_cases': 5, 'native_negative_cases': 6, 'pixel_sha256': screenshots,
               'signed_apk_to_library_hash_to_appcontainer_to_guest_frame': True,
               'arbitrary_apk_acceptance': False, 'java_art_supported': False, 'passed': True,
               'negative_scope': 'These CLI negatives exercise immutable allowlist rejection before engine invocation. Separate parser unit tests exercise ZIP/AXML guards with test-only trust registries.'}
    (out / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')
    print('NATIVE_APK_ACCEPTANCE_JSON_BEGIN')
    print(json.dumps(summary, separators=(',', ':')))
    print('NATIVE_APK_ACCEPTANCE_JSON_END')


if __name__ == '__main__':
    main()
