"""Run actual linked ART DEX/profile code; never label parsing as Java execution."""
from pathlib import Path
import argparse
import hashlib
import json
import struct
import subprocess
import zipfile
import zlib

def main():
    p = argparse.ArgumentParser()
    p.add_argument('--executable', required=True)
    p.add_argument('--fixtures', required=True)
    p.add_argument('--output', required=True)
    a = p.parse_args()
    fixture = Path(a.fixtures).resolve()
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    manifest = json.loads((fixture / 'manifest.json').read_text())
    if manifest.get('official_apk_v2_verified') is not True or manifest.get('java_executed') is not False:
        raise ValueError('Wrong fixture provenance')
    for spec in manifest['files']:
        file = fixture / spec['file']
        if file.parent != fixture or len(file.read_bytes()) != spec['bytes'] or hashlib.sha256(file.read_bytes()).hexdigest() != spec['sha256']:
            raise ValueError('Fixture hash/size/path mismatch')
    records = []
    def run(label, file, positive, reason=None, count=None):
        command = [str(Path(a.executable).resolve()), str(file)]
        if positive:
            command.append(str(out / (label + '.prof')))
        r = subprocess.run(command, capture_output=True, text=True, encoding='utf-8', timeout=30)
        record = {'case': label, 'exit': r.returncode, 'stdout': r.stdout, 'stderr': r.stderr}
        records.append(record)
        (out / 'cases.json').write_text(json.dumps(records, indent=2) + '\n')
        if (r.returncode == 0) != positive:
            raise RuntimeError(record)
        result = json.loads(r.stdout)
        if result.get('java_executed') is not False:
            raise ValueError('Unexpected Java execution claim')
        if positive:
            if not all(result.get(k) is True for k in ['accepted', 'answer_bytecode_verified', 'profile_round_trip', 'palette_tracing_verified', 'verify', 'verify_checksum']):
                raise ValueError(record)
            if result.get('art_vm_created') is not False or result.get('dex_files') != count:
                raise ValueError(record)
        else:
            # A filename such as bad-checksum.dex must not satisfy the expected
            # diagnostic by itself. Match the actual message after removing paths.
            message = result.get('error', '')
            if not isinstance(message, str):
                raise ValueError('Non-string rejection diagnostic')
            message = message.replace(str(file), '').replace(file.name, '')
            if result.get('accepted') is not False or reason.lower() not in message.lower():
                raise ValueError('Wrong negative reason: ' + str(record))
        return result
    positives = {
        'raw-dex': run('raw-dex', fixture / 'classes.dex', True, count=1),
        'signed-java-apk': run('signed-java-apk', fixture / 'java-fixture.apk', True, count=1),
        'multidex': run('multidex', fixture / 'multidex.jar', True, count=2)}
    original = (fixture / 'classes.dex').read_bytes()
    def fix(data):
        data[12:32] = hashlib.sha1(data[32:]).digest()
        struct.pack_into('<I', data, 8, zlib.adler32(data[12:]) & 0xffffffff)
    def mutate(label, edit, reason, repair=True):
        data = bytearray(original); edit(data)
        if repair:
            fix(data)
        file = out / (label + '.dex'); file.write_bytes(data)
        run(label, file, False, reason)
    file = out / 'truncated.dex'; file.write_bytes(original[:16])
    run('truncated-header', file, False, 'truncated')
    mutate('bad-magic', lambda b: b.__setitem__(0, ord('X')), 'Expected valid zip or dex', False)
    mutate('bad-checksum', lambda b: b.__setitem__(8, b[8] ^ 1), 'checksum', False)
    mutate('bad-endian', lambda b: struct.pack_into('<I', b, 40, 0), 'endian_tag')
    mutate('bad-header-size', lambda b: struct.pack_into('<I', b, 36, 1), 'header size')
    mutate('bad-file-size', lambda b: struct.pack_into('<I', b, 32, len(b) + 64), 'File size is')
    mutate('bad-map-offset', lambda b: struct.pack_into('<I', b, 52, len(b) + 4), 'map')
    # A changed method can remain a structurally valid DEX. The separate
    # program-content check must distinguish it from the intended answer.
    pattern = b'\x13\x00\x2a\x00\x0f\x00'
    if original.count(pattern) != 1:
        raise ValueError('Ambiguous official D8 answer method')
    mutate('different-program', lambda b: b.__setitem__(b.index(pattern) + 2, 41), 'bytecode differs')
    bad = bytearray(original); bad[8] ^= 1
    file = out / 'zip-with-corrupt-dex.jar'
    with zipfile.ZipFile(file, 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('classes.dex', bad)
    run('zip-corrupt-dex', file, False, 'checksum')
    summary = {'kind': 'Original ART libdexfile/libprofile host behavior acceptance',
               'passed': True, 'positive_cases': 3, 'negative_cases': 9,
               'profile_round_trip_and_truncation_controls': 3,
               'positives': positives, 'java_executed': False, 'art_vm_created': False,
               'windows_execution': False, 'source': 'Pinned AOSP production libraries',
               'scope': 'DEX verification, class/method/code inspection, APK/JAR decompression and profile serialization. No interpreter, VM or Activity execution.'}
    (out / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')
    print('ART_DEX_ACCEPTANCE_JSON_BEGIN')
    print(json.dumps(summary, separators=(',', ':')))
    print('ART_DEX_ACCEPTANCE_JSON_END')

if __name__ == '__main__':
    main()
