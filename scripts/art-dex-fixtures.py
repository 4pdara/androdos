"""Build a real Java/DEX APK with Android tools. This does not execute Java."""
from pathlib import Path
import argparse
import atexit
import hashlib
import json
import os
import re
import subprocess
import zipfile

def main():
    p = argparse.ArgumentParser()
    p.add_argument('--output', required=True)
    a = p.parse_args()
    root = Path(__file__).resolve().parents[1]
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    sdk = Path(os.environ.get('ANDROID_HOME', '/usr/local/lib/android/sdk'))
    tools = sorted((sdk / 'build-tools').glob('*/aapt2'))[-1].parent
    android = sdk / 'platforms/android-35/android.jar'
    if not android.is_file():
        raise RuntimeError('Android 35 SDK platform required')
    steps = []
    def run(command, label):
        command = [str(v) for v in command]
        r = subprocess.run(command, capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=180)
        output = r.stdout + r.stderr
        (out / (label + '.log')).write_text(output)
        steps.append({'command': command, 'exit': r.returncode, 'log': label + '.log'})
        if r.returncode:
            raise RuntimeError(label + ': ' + output)
        return output
    versions = {name: run(cmd, 'version-' + name) for name, cmd in [
        ('javac', ['javac', '-version']), ('d8', [tools / 'd8', '--version']),
        ('aapt2', [tools / 'aapt2', 'version']), ('apksigner', [tools / 'apksigner', 'version'])]}
    source = root / 'samples/art-java'
    classes = out / 'classes'; classes.mkdir()
    secondary_classes = out / 'secondary-classes'; secondary_classes.mkdir()
    run(['javac', '-source', '8', '-target', '8', '-classpath', android, '-d', classes,
         source / 'Bootstrap.java', source / 'ProbeActivity.java'], 'javac-main')
    run(['javac', '-source', '8', '-target', '8', '-d', secondary_classes,
         source / 'Secondary.java'], 'javac-secondary')
    for name, directory in [('main', classes), ('secondary', secondary_classes)]:
        dex_out = out / ('d8-' + name); dex_out.mkdir()
        run([tools / 'd8', '--min-api', '26', '--lib', android, '--output', dex_out,
             *sorted(directory.rglob('*.class'))], 'd8-' + name)
        (out / ('classes.dex' if name == 'main' else 'secondary.dex')).write_bytes((dex_out / 'classes.dex').read_bytes())
    with zipfile.ZipFile(out / 'multidex.jar', 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('classes.dex', (out / 'classes.dex').read_bytes())
        z.writestr('classes2.dex', (out / 'secondary.dex').read_bytes())
    unsigned = out / 'unsigned.apk'
    run([tools / 'aapt2', 'link', '-I', android, '--manifest', source / 'AndroidManifest.xml',
         '--min-sdk-version', '26', '--target-sdk-version', '35', '-o', unsigned], 'aapt2')
    with zipfile.ZipFile(unsigned, 'a', zipfile.ZIP_DEFLATED) as z:
        z.writestr('classes.dex', (out / 'classes.dex').read_bytes())
    aligned = out / 'aligned.apk'
    run([tools / 'zipalign', '-f', '4', unsigned, aligned], 'zipalign')
    key = out / 'temporary-fixture-key.p12'
    atexit.register(key.unlink, missing_ok=True)
    run(['keytool', '-genkeypair', '-keystore', key, '-storetype', 'PKCS12', '-alias', 'fixture',
         '-storepass', 'androdos-fixture-only', '-keypass', 'androdos-fixture-only', '-keyalg', 'RSA',
         '-keysize', '2048', '-validity', '3650', '-dname', 'CN=AndroDos ART Development Fixture'], 'keytool')
    apk = out / 'java-fixture.apk'
    run([tools / 'apksigner', 'sign', '--ks', key, '--ks-key-alias', 'fixture', '--ks-pass',
         'pass:androdos-fixture-only', '--key-pass', 'pass:androdos-fixture-only',
         '--v1-signing-enabled', 'false', '--v2-signing-enabled', 'true',
         '--v3-signing-enabled', 'false', '--v4-signing-enabled', 'false', '--out', apk, aligned], 'sign')
    verified = run([tools / 'apksigner', 'verify', '--verbose', '--print-certs', apk], 'verify')
    if not re.search(r'Verified using v2 scheme.*true', verified):
        raise RuntimeError('Official signature verification did not confirm v2')
    certs = re.findall(r'certificate\s+SHA-256\s+digest:\s*([0-9a-fA-F:]{64,95})', verified, re.I)
    certs = sorted(set(v.replace(':', '').lower() for v in certs))
    if len(certs) != 1 or len(certs[0]) != 64:
        raise RuntimeError('Missing unambiguous signer certificate digest')
    names = ['classes.dex', 'secondary.dex', 'multidex.jar', 'java-fixture.apk']
    record = {'kind': 'Official-tool Java/DEX fixtures, not Java execution', 'java_executed': False,
              'art_vm_created': False, 'official_apk_v2_verified': True, 'certificate_sha256': certs[0],
              'files': [{'file': name, 'bytes': (out / name).stat().st_size,
                         'sha256': hashlib.sha256((out / name).read_bytes()).hexdigest()} for name in names],
              'sources': [{'file': f.name, 'sha256': hashlib.sha256(f.read_bytes()).hexdigest()}
                          for f in sorted(source.iterdir()) if f.is_file()],
              'versions': versions, 'steps': steps}
    (out / 'manifest.json').write_text(json.dumps(record, indent=2) + '\n')
    key.unlink()
    print('ART_DEX_FIXTURE_JSON_BEGIN')
    print(json.dumps(record, separators=(',', ':')))
    print('ART_DEX_FIXTURE_JSON_END')

if __name__ == '__main__':
    main()
