"""Build and officially sign the window fixture (samples/art-window,
art/framework/WINDOW-HOST.md "Window modes"), without running it: one
activity, com.androdos.windowfixture.WindowActivity, that writes the
Configuration it sees of its window to files/window.txt after each layout,
and one, SurfaceActivity, that draws two squares and is late after a change of
size (WINDOW-HOST.md "A window's new size"), in these apps:

- portrait.apk, com.androdos.windowportrait: the launcher activity is locked
  to portrait (android:screenOrientation="portrait"), so the engine's
  automatic window mode must open it as a phone;
- free.apk, com.androdos.windowfree: no orientation lock and every screen
  size, so automatic opens it as a regular window; the phone, tablet,
  restore and full screen checks run it in those modes;
- surface.apk, com.androdos.windowsurface: SurfaceActivity.

Each APK is v2-signed with its own temporary key. Public Android APIs only,
compiled against the official Android 35 SDK like the other fixtures. No
APK is committed: CI builds them from these sources."""
import argparse, atexit, hashlib, json, os, re, shutil, subprocess, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
APPS = {'portrait': 'com.androdos.windowportrait', 'free': 'com.androdos.windowfree', 'landscape': 'com.androdos.windowlandscape',
        'surface': 'com.androdos.windowsurface'}
ACTIVITY = 'com.androdos.windowfixture.%s'
VERSION_CODE = 1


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
    source = ROOT / 'samples/art-window'
    work = out / 'work'
    work.mkdir()
    atexit.register(shutil.rmtree, work, True)
    steps = []

    def run(command, label):
        cmd = list(map(str, command))
        r = subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=180, cwd=work)
        (out / (label + '.log')).write_text(r.stdout + r.stderr)
        steps.append({'command': cmd, 'exit': r.returncode})
        if r.returncode:
            raise RuntimeError(label + ': ' + (r.stdout + r.stderr)[-4000:])
        return r.stdout + r.stderr

    versions = {name: run(cmd, 'version-' + name) for name, cmd in [('aapt2', [tools / 'aapt2', 'version']), ('d8', [tools / 'd8', '--version']),
                                                                     ('apksigner', [tools / 'apksigner', 'version']), ('javac', ['javac', '-version'])]}
    # The activity's classes, once for both apps.
    classes = work / 'classes'
    classes.mkdir()
    run(['javac', '-source', '8', '-target', '8', '-encoding', 'UTF-8', '-classpath', android, '-d', classes,
         *sorted(source.glob('*.java'))], 'javac')
    dex = work / 'dex'
    dex.mkdir()
    run([tools / 'd8', '--min-api', '26', '--lib', android, '--output', dex, *sorted(classes.rglob('*.class'))], 'd8')
    apps = {}
    for name, package in APPS.items():
        linked = work / (name + '-linked.apk')
        run([tools / 'aapt2', 'link', '-I', android, '--manifest', source / name / 'AndroidManifest.xml', '--min-sdk-version', '26',
             '--target-sdk-version', '35', '--version-code', str(VERSION_CODE), '--version-name', '1.0', '-o', linked], 'link-' + name)
        unsigned = work / (name + '.unsigned')
        with zipfile.ZipFile(linked) as z, zipfile.ZipFile(unsigned, 'w') as o:
            for info in z.infolist():
                o.writestr(info, z.read(info.filename))
            o.writestr(zipfile.ZipInfo('classes.dex', (1980, 1, 1, 0, 0, 0)), (dex / 'classes.dex').read_bytes(), zipfile.ZIP_DEFLATED)
        key = work / ('temporary-%s-key.p12' % name)
        run(['keytool', '-genkeypair', '-keystore', key, '-storetype', 'PKCS12', '-alias', 'fixture', '-storepass', 'androdos-fixture-only',
             '-keypass', 'androdos-fixture-only', '-keyalg', 'RSA', '-keysize', '2048', '-validity', '3650',
             '-dname', 'CN=AndroDos Window Fixture ' + name], 'keytool-' + name)
        aligned = work / (name + '.aligned')
        run([tools / 'zipalign', '-f', '-p', '4', unsigned, aligned], 'zipalign-' + name)
        target = out / (name + '.apk')
        run([tools / 'apksigner', 'sign', '--ks', key, '--ks-key-alias', 'fixture', '--ks-pass', 'pass:androdos-fixture-only',
             '--key-pass', 'pass:androdos-fixture-only', '--v1-signing-enabled', 'false', '--v2-signing-enabled', 'true',
             '--v3-signing-enabled', 'false', '--v4-signing-enabled', 'false', '--min-sdk-version', '26', '--out', target, aligned], 'sign-' + name)
        key.unlink()
        verification = run([tools / 'apksigner', 'verify', '--verbose', '--print-certs', '--min-sdk-version', '26', target], 'verify-' + name)
        if 'Verified using v2 scheme (APK Signature Scheme v2): true' not in verification:
            raise ValueError('Official APK v2 verification required: ' + name)
        certs = {v.replace(':', '').lower() for v in re.findall(r'certificate\s+SHA-256\s+digest:\s*([0-9a-fA-F:]{64,95})', verification, re.I)}
        if len(certs) != 1:
            raise ValueError('Unambiguous signer required: ' + name)
        with zipfile.ZipFile(target) as z:
            if not {'AndroidManifest.xml', 'classes.dex'} <= set(z.namelist()):
                raise ValueError('Incomplete APK: ' + name)
        # The launcher's orientation as linked (recorded; the engine's run reads it with the original PackageParser).
        tree = run([tools / 'aapt2', 'dump', 'xmltree', '--file', 'AndroidManifest.xml', target], 'dump-manifest-' + name)
        orientation = re.search(r'screenOrientation\(0x0101001e\)=([^\r\n]+)', tree)
        apps[name] = {'file': target.name, 'package': package, 'activity': ACTIVITY % ('SurfaceActivity' if name == 'surface' else 'WindowActivity'), 'portrait_locked': name == 'portrait',
                      'manifest_screen_orientation': orientation.group(1).strip() if orientation else None,
                      'bytes': target.stat().st_size, 'sha256': sha(target), 'certificate_sha256': next(iter(certs))}
    report = {'official_apk_v2_verified': True, 'version_code': VERSION_CODE, 'apps': apps, 'versions': versions, 'steps': steps,
              'sources': [{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)} for f in sorted(source.rglob('*')) if f.is_file()]}
    (out / 'report.json').write_text(json.dumps(report, indent=2, ensure_ascii=False) + '\n')
    print(json.dumps({name: {'package': row['package'], 'sha256': row['sha256']} for name, row in apps.items()}))


if __name__ == '__main__':
    main()
