"""Accept actual Windows production DEX/ZIP APIs; no parser result is Java execution."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import zipfile
import zlib

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--probe', required=True)
    parser.add_argument('--fixtures', required=True)
    parser.add_argument('--output', required=True)
    args = parser.parse_args()
    exe, fixture, out = [Path(v).resolve() for v in [args.probe, args.fixtures, args.output]]
    out.mkdir(parents=True, exist_ok=False)
    manifest = json.loads((fixture / 'manifest.json').read_text())
    if manifest.get('official_apk_v2_verified') is not True: raise ValueError('Official signed fixture required')
    for spec in manifest['files']:
        path = fixture / spec['file']
        if path.parent != fixture or path.is_symlink(): raise ValueError('Unsafe fixture path')
        data = path.read_bytes()
        if len(data) != spec['bytes'] or hashlib.sha256(data).hexdigest() != spec['sha256']: raise ValueError('Modified fixture')
    records = []
    def run(label, filename, accepted=True, count=1, reason=None, dex_verified=None):
        process = subprocess.run([str(exe), str(filename)], capture_output=True, text=True, encoding='utf-8', timeout=30)
        record = {'case': label, 'exit': process.returncode, 'stdout': process.stdout, 'stderr': process.stderr}
        records.append(record); (out / 'cases.json').write_text(json.dumps(records, indent=2))
        if process.returncode != (0 if accepted else 1): raise RuntimeError(record)
        result = json.loads(process.stdout)
        if result.get('java_executed') is not False or result.get('art_vm_created') is not False: raise ValueError(record)
        if label == 'embedded-self-test':
            if not (result['passed'] and result['positive_cases'] == 3 and result['negative_cases'] == 9 and
                    result['repeat_rounds'] == 64 and result['live_regions'] == result['live_pages'] == result['failure_line'] == 0): raise ValueError(record)
            return result
        if result.get('accepted') != accepted: raise ValueError(record)
        if dex_verified is not None and result['dex_verified'] != dex_verified: raise ValueError(record)
        if accepted:
            if not all(result[k] is True for k in ['dex_verified', 'answer_bytecode_verified', 'verify', 'verify_checksum']): raise ValueError(record)
            if result['dex_files'] != count or result['classes'] < 2 or result['methods'] < 2: raise ValueError(record)
        else:
            message = result['error'].replace(str(filename), '').replace(Path(filename).name, '')
            if reason.lower() not in message.lower(): raise ValueError(record)
        return result
    proof = run('embedded-self-test', '--self-test')
    raw = run('raw-dex-file-mapping', fixture / 'classes.dex')
    if raw['native_file_maps'] < 1: raise ValueError('Raw DEX did not use original MemMap native file storage')
    run('signed-apk', fixture / 'java-fixture.apk')
    run('compressed-multidex', fixture / 'multidex.jar', count=2)
    unicode = out / 'תיקיית אפליקציה שלום'; unicode.mkdir()
    for name in ['classes.dex', 'java-fixture.apk']:
        path = unicode / ('בדיקת קוד ' + name); shutil.copyfile(fixture / name, path)
        run('unicode-' + name, path)
    stored = out / 'stored-multidex.jar'
    with zipfile.ZipFile(stored, 'w', zipfile.ZIP_STORED) as archive:
        archive.writestr('classes.dex', (fixture / 'classes.dex').read_bytes())
        archive.writestr('classes2.dex', (fixture / 'secondary.dex').read_bytes())
    run('stored-multidex', stored, count=2)
    original = (fixture / 'classes.dex').read_bytes()
    def repair(data):
        data[12:32] = hashlib.sha1(data[32:]).digest()
        struct.pack_into('<I', data, 8, zlib.adler32(data[12:]) & 0xffffffff)
    def mutate(label, edit, reason, fix=True, verified=False):
        data = bytearray(original); edit(data)
        if fix: repair(data)
        path = out / (label + '.dex'); path.write_bytes(data)
        run(label, path, False, reason=reason, dex_verified=verified)
    truncated = out / 'truncated.dex'; truncated.write_bytes(original[:16])
    run('truncated', truncated, False, reason='truncated')
    mutate('bad-magic', lambda b: b.__setitem__(0, ord('X')), 'Expected valid zip or dex', False)
    mutate('bad-checksum', lambda b: b.__setitem__(8, b[8] ^ 1), 'checksum', False)
    mutate('bad-endian', lambda b: struct.pack_into('<I', b, 40, 0), 'endian_tag')
    mutate('bad-header-size', lambda b: struct.pack_into('<I', b, 36, 0), 'header size')
    mutate('bad-file-size', lambda b: struct.pack_into('<I', b, 32, len(b) + 64), 'File size is')
    mutate('bad-map-offset', lambda b: struct.pack_into('<I', b, 52, len(b) + 64), 'map')
    pattern = b'\x13\x00\x2a\x00\x0f\x00'
    if original.count(pattern) != 1: raise ValueError('Ambiguous D8 answer method')
    mutate('different-valid-program', lambda b: b.__setitem__(b.index(pattern)+2, 41), 'bytecode differs', verified=True)
    corrupt = bytearray(original); corrupt[8] ^= 1
    path = out / 'corrupt-dex.jar'
    with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED) as archive: archive.writestr('classes.dex', corrupt)
    run('corrupt-dex-in-zip', path, False, reason='checksum')
    path = out / 'truncated-apk.apk'; path.write_bytes((fixture / 'java-fixture.apk').read_bytes()[:32])
    run('truncated-zip', path, False, reason='Invalid file')
    summary = {'passed': True, 'windows_execution': True, 'cases': len(records), 'embedded_proof': proof,
               'raw_file_mapping_proof': raw, 'official_tool_signed_apk': True,
               'apk_signature_verified_by_runtime': False, 'java_executed': False, 'art_vm_created': False,
               'scope': 'Original DEX verification and instruction inspection, APK/JAR decoding, native MemMap, Unicode paths. No Java interpreter or Android Activity.'}
    (out / 'summary.json').write_text(json.dumps(summary, indent=2))
    print(json.dumps(summary, indent=2))

if __name__ == '__main__': main()
