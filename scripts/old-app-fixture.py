"""Build the old app fixture (samples/art-old, run by
scripts/old-app-windows-tests.py) and sign it with JAR (v1) signing only, as
apps were signed before Android 7, without running it:

- old.apk: target API 22, minimum API 9, so apksigner writes SHA-1 digests and
  an RSA with SHA-1 block, as the tools of that time did;
- set/base.apk and set/split_extra.apk: the same app with a split;
- old-target30.apk: the same app for API 30, which Android refuses with only a
  v1 signature.

Public Android APIs only, compiled against the official Android 35 SDK like
the other fixtures. No APK is committed: CI builds it from these sources."""
import argparse, atexit, hashlib, json, os, re, shutil, subprocess, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PACKAGE = 'com.androdos.oldfixture'
PASSWORD = 'androdos-fixture-only'
MIN_SDK = '9'


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', required=True)
    a = p.parse_args()
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    (out / 'set').mkdir()
    sdk = Path(os.environ.get('ANDROID_HOME', '/usr/local/lib/android/sdk'))
    candidates = sorted((sdk / 'build-tools').glob('*/aapt2'))
    if not candidates:
        raise ValueError('Official Android build tools required')
    tools = candidates[-1].parent
    android = sdk / 'platforms/android-35/android.jar'
    if not android.is_file():
        raise ValueError('Official Android 35 compile-time API required')
    apache = sdk / 'platforms/android-35/optional/org.apache.http.legacy.jar'  # compile time only: Android has the library itself
    if not apache.is_file():
        raise ValueError('The compile-time API of org.apache.http.legacy required')
    source = ROOT / 'samples/art-old'
    work = out / 'work'
    work.mkdir()
    atexit.register(shutil.rmtree, work, True)
    steps = []

    def run(command, label, code=0):
        cmd = list(map(str, command))
        r = subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=180, cwd=work)
        (out / (label + '.log')).write_text(r.stdout + r.stderr)
        steps.append({'command': cmd, 'exit': r.returncode})
        if r.returncode != code:
            raise RuntimeError(label + ': ' + (r.stdout + r.stderr)[-4000:])
        return r.stdout + r.stderr

    versions = {name: run(cmd, 'version-' + name) for name, cmd in [('aapt2', [tools / 'aapt2', 'version']), ('d8', [tools / 'd8', '--version']),
                                                                     ('apksigner', [tools / 'apksigner', 'version']), ('javac', ['javac', '-version'])]}
    classes = work / 'classes'
    classes.mkdir()
    run(['javac', '-source', '8', '-target', '8', '-encoding', 'UTF-8', '-classpath', '%s:%s' % (android, apache), '-d', classes, *sorted(source.glob('*.java'))], 'javac')
    dex = work / 'dex'
    dex.mkdir()
    run([tools / 'd8', '--min-api', MIN_SDK, '--lib', android, '--lib', apache, '--output', dex, *sorted(classes.rglob('*.class'))], 'd8')
    key = work / 'temporary-key.p12'
    run(['keytool', '-genkeypair', '-keystore', key, '-storetype', 'PKCS12', '-alias', 'fixture', '-storepass', PASSWORD, '-keypass', PASSWORD,
         '-keyalg', 'RSA', '-keysize', '2048', '-validity', '3650', '-dname', 'CN=AndroDos Old App Fixture'], 'keytool')
    apks = {}
    for name, manifest, target_sdk, code in [('old.apk', 'AndroidManifest.xml', '22', True), ('set/base.apk', 'AndroidManifest.xml', '22', True),
                                             ('set/split_extra.apk', 'SplitManifest.xml', '22', False), ('old-target30.apk', 'AndroidManifest.xml', '30', True)]:
        label = name.replace('/', '-')[:-4]
        # aapt2 takes a manifest by its usual name.
        folder = work / label
        folder.mkdir()
        shutil.copy(source / manifest, folder / 'AndroidManifest.xml')
        linked, unsigned, aligned, apk = work / (label + '.linked'), work / (label + '.unsigned'), work / (label + '.aligned'), out / name
        run([tools / 'aapt2', 'link', '-I', android, '--manifest', folder / 'AndroidManifest.xml', '--min-sdk-version', MIN_SDK,
             '--target-sdk-version', target_sdk, '--version-code', '1', '--version-name', '1.0', '-o', linked], 'link-' + label)
        with zipfile.ZipFile(linked) as z, zipfile.ZipFile(unsigned, 'w') as o:
            for info in z.infolist():
                o.writestr(info, z.read(info.filename))
            if code:
                o.writestr(zipfile.ZipInfo('classes.dex', (1980, 1, 1, 0, 0, 0)), (dex / 'classes.dex').read_bytes(), zipfile.ZIP_DEFLATED)
        run([tools / 'zipalign', '-f', '4', unsigned, aligned], 'zipalign-' + label)
        run([tools / 'apksigner', 'sign', '--ks', key, '--ks-key-alias', 'fixture', '--ks-pass', 'pass:' + PASSWORD, '--key-pass', 'pass:' + PASSWORD,
             '--v1-signing-enabled', 'true', '--v2-signing-enabled', 'false', '--v3-signing-enabled', 'false', '--v4-signing-enabled', 'false',
             '--min-sdk-version', MIN_SDK, '--out', apk, aligned], 'sign-' + label)
        # apksigner itself refuses the last one, for the reason AndroDos must.
        verification = run([tools / 'apksigner', 'verify', '--verbose', '--print-certs', '--min-sdk-version', MIN_SDK, apk], 'verify-' + label,
                           code=1 if target_sdk == '30' else 0)
        row = {'bytes': apk.stat().st_size, 'sha256': sha(apk), 'target_sdk': int(target_sdk)}
        if target_sdk != '30':
            certs = {v.replace(':', '').lower() for v in re.findall(r'certificate\s+SHA-256\s+digest:\s*([0-9a-fA-F:]{64,95})', verification, re.I)}
            if 'Verified using v1 scheme (JAR signing): true' not in verification or 'v2 scheme (APK Signature Scheme v2): false' not in verification or len(certs) != 1:
                raise ValueError('An APK with a JAR signature alone, by one signer, required: ' + name)
            row['certificate_sha256'] = next(iter(certs))
        with zipfile.ZipFile(apk) as z:
            signature = [n for n in z.namelist() if n.startswith('META-INF/')]
            if 'SHA1-Digest' not in z.read('META-INF/MANIFEST.MF').decode() or not any(n.endswith('.RSA') for n in signature):
                raise ValueError('SHA-1 digests, as the tools of that time wrote, required: ' + name)
        if b'APK Sig Block 42' in apk.read_bytes():
            raise ValueError('An APK Signing Block in ' + name)
        apks[name] = row
    key.unlink()
    report = {'jar_signature_alone': True, 'package': PACKAGE, 'apks': apks, 'versions': versions, 'steps': steps,
              'sources': [{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)} for f in sorted(source.rglob('*')) if f.is_file()]}
    (out / 'report.json').write_text(json.dumps(report, indent=2, ensure_ascii=False) + '\n')
    print(json.dumps({name: row['sha256'] for name, row in apks.items()}))


if __name__ == '__main__':
    main()
