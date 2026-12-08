"""Build and officially sign the WebView fixture APK (samples/art-webview,
art/framework/WEBVIEW-HOST.md), without running it. Public Android APIs only,
compiled against the official Android 35 SDK like the resource fixture."""
import argparse
import atexit
import hashlib
import json
import os
import re
import subprocess
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', required=True)
    a = p.parse_args()
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    sdk = Path(os.environ.get('ANDROID_HOME', '/usr/local/lib/android/sdk'))
    candidates = sorted((sdk / 'build-tools').glob('*/aapt2'))
    if not candidates:
        raise ValueError('Official Android build tools required')
    tools = candidates[-1].parent
    android = sdk / 'platforms/android-35/android.jar'
    if not android.is_file():
        raise ValueError('Official Android 35 compile-time API required')
    source = ROOT / 'samples/art-webview'
    steps = []

    def run(command, label):
        cmd = list(map(str, command))
        r = subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=180)
        (out / (label + '.log')).write_text(r.stdout + r.stderr)
        steps.append({'command': cmd, 'exit': r.returncode})
        if r.returncode:
            raise RuntimeError(label + ': ' + (r.stdout + r.stderr)[-4000:])
        return r.stdout + r.stderr

    versions = {name: run(cmd, 'version-' + name) for name, cmd in [('aapt2', [tools / 'aapt2', 'version']), ('d8', [tools / 'd8', '--version']),
                                                                     ('apksigner', [tools / 'apksigner', 'version']), ('javac', ['javac', '-version'])]}
    compiled = out / 'compiled-res.zip'
    generated = out / 'generated'
    generated.mkdir()
    unsigned = out / 'unsigned.apk'
    run([tools / 'aapt2', 'compile', '--dir', source / 'res', '-o', compiled], 'compile-resources')
    run([tools / 'aapt2', 'link', '-I', android, '--manifest', source / 'AndroidManifest.xml', '--min-sdk-version', '26',
         '--target-sdk-version', '35', '--java', generated, '-A', source / 'assets', '-o', unsigned, compiled], 'link-resources')
    classes = out / 'classes'
    classes.mkdir()
    run(['javac', '-source', '8', '-target', '8', '-encoding', 'UTF-8', '-classpath', android, '-d', classes,
         *sorted(source.glob('*.java')), *sorted(generated.rglob('*.java'))], 'javac')
    dex = out / 'dex'
    dex.mkdir()
    run([tools / 'd8', '--min-api', '26', '--lib', android, '--output', dex, *sorted(classes.rglob('*.class'))], 'd8')
    with zipfile.ZipFile(unsigned, 'a', zipfile.ZIP_DEFLATED) as z:
        z.writestr('classes.dex', (dex / 'classes.dex').read_bytes())
    with zipfile.ZipFile(unsigned) as z:
        if not all(n in z.namelist() for n in ['AndroidManifest.xml', 'classes.dex', 'resources.arsc', 'assets/index.html']):
            raise ValueError('Missing genuine APK payload')
    aligned = out / 'aligned.apk'
    run([tools / 'zipalign', '-f', '-p', '4', unsigned, aligned], 'zipalign')
    key = out / 'temporary-webview-fixture-key.p12'
    atexit.register(key.unlink, missing_ok=True)
    run(['keytool', '-genkeypair', '-keystore', key, '-storetype', 'PKCS12', '-alias', 'fixture', '-storepass', 'androdos-fixture-only',
         '-keypass', 'androdos-fixture-only', '-keyalg', 'RSA', '-keysize', '2048', '-validity', '3650', '-dname', 'CN=AndroDos WebView Fixture'], 'keytool')
    apk = out / 'webview-fixture.apk'
    run([tools / 'apksigner', 'sign', '--ks', key, '--ks-key-alias', 'fixture', '--ks-pass', 'pass:androdos-fixture-only',
         '--key-pass', 'pass:androdos-fixture-only', '--v1-signing-enabled', 'false', '--v2-signing-enabled', 'true',
         '--v3-signing-enabled', 'false', '--v4-signing-enabled', 'false', '--out', apk, aligned], 'sign')
    verification = run([tools / 'apksigner', 'verify', '--verbose', '--print-certs', apk], 'verify')
    if 'Verified using v2 scheme (APK Signature Scheme v2): true' not in verification:
        raise ValueError('Official APK v2 verification required')
    certs = {v.replace(':', '').lower() for v in re.findall(r'certificate\s+SHA-256\s+digest:\s*([0-9a-fA-F:]{64,95})', verification, re.I)}
    for temporary in [unsigned, aligned, compiled]:
        temporary.unlink()
    key.unlink()
    report = {'official_apk_v2_verified': True, 'certificate_sha256': next(iter(certs)), 'package': 'com.androdos.webviewfixture',
              'activity': 'com.androdos.webviewfixture.WebViewActivity', 'apk': {'file': apk.name, 'bytes': apk.stat().st_size, 'sha256': sha(apk)},
              'versions': versions, 'steps': steps,
              'sources': [{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)} for f in sorted(source.rglob('*')) if f.is_file()]}
    (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report['apk']))


if __name__ == '__main__':
    main()
