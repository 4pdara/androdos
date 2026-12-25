"""Build and officially sign the native activity fixture
(samples/art-native-activity, driven by scripts/native-activity-windows-tests.py),
without running it: an app written wholly in native code, as games are. It has
no classes.dex: its activity is the framework's android.app.NativeActivity, and
its library is built by the official NDK's clang with the NDK's own
native_app_glue (Apache 2.0; compiled from the NDK, not copied here).

The APK is v2-signed with a temporary key. No APK is committed: CI builds it
from these sources."""
import argparse, atexit, hashlib, json, os, re, shutil, subprocess, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PACKAGE = 'com.androdos.nativegame'
ACTIVITY = 'android.app.NativeActivity'
TRIPLES = {'x86_64': 'x86_64-linux-android26', 'armeabi-v7a': 'armv7a-linux-androideabi26'}
VERSION_CODE = 1


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', required=True)
    p.add_argument('--abi', choices=sorted(TRIPLES), default='x86_64', help='armeabi-v7a: the same app for 32-bit ARM only (docs/ARM-TRANSLATION.md)')
    a = p.parse_args()
    packed = 'lib/%s/libnativegame.so' % a.abi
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
    ndks = sorted((sdk / 'ndk').glob('*/toolchains/llvm/prebuilt/linux-x86_64'))
    if not ndks:
        raise ValueError('Official Android NDK required')
    glue = ndks[-1].parents[3] / 'sources/android/native_app_glue'
    source = ROOT / 'samples/art-native-activity'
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

    versions = {name: run(cmd, 'version-' + name) for name, cmd in [('aapt2', [tools / 'aapt2', 'version']), ('apksigner', [tools / 'apksigner', 'version']),
                                                                     ('ndk_clang', [ndks[-1] / 'bin/clang', '--version'])]}
    library = work / 'libnativegame.so'
    clang = [ndks[-1] / 'bin/clang', '--target=' + TRIPLES[a.abi], '-fPIC', '-O2', '-I', glue]
    run([*clang, '-w', '-c', '-o', work / 'glue.o', glue / 'android_native_app_glue.c'], 'ndk-glue')
    run([*clang, '-shared', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-o', library, source / 'jni/nativegame.c', work / 'glue.o',
         '-landroid', '-lEGL', '-lGLESv2', '-llog', '-lm'], 'ndk-nativegame')
    linked = work / 'linked.apk'
    run([tools / 'aapt2', 'link', '-I', android, '--manifest', source / 'AndroidManifest.xml', '--min-sdk-version', '26',
         '--target-sdk-version', '35', '--version-code', str(VERSION_CODE), '--version-name', '1.0', '-A', source / 'assets', '-o', linked], 'link')
    unsigned = work / 'unsigned.apk'
    with zipfile.ZipFile(linked) as z, zipfile.ZipFile(unsigned, 'w') as o:
        for info in z.infolist():
            o.writestr(info, z.read(info.filename))
        o.writestr(zipfile.ZipInfo(packed, (1980, 1, 1, 0, 0, 0)), library.read_bytes(), zipfile.ZIP_DEFLATED)
    key = work / 'temporary-native-activity-key.p12'
    run(['keytool', '-genkeypair', '-keystore', key, '-storetype', 'PKCS12', '-alias', 'fixture', '-storepass', 'androdos-fixture-only',
         '-keypass', 'androdos-fixture-only', '-keyalg', 'RSA', '-keysize', '2048', '-validity', '3650',
         '-dname', 'CN=AndroDos Native Activity Fixture'], 'keytool')
    aligned = work / 'aligned.apk'
    run([tools / 'zipalign', '-f', '-p', '4', unsigned, aligned], 'zipalign')
    target = out / 'native-activity-fixture.apk'
    run([tools / 'apksigner', 'sign', '--ks', key, '--ks-key-alias', 'fixture', '--ks-pass', 'pass:androdos-fixture-only',
         '--key-pass', 'pass:androdos-fixture-only', '--v1-signing-enabled', 'false', '--v2-signing-enabled', 'true',
         '--v3-signing-enabled', 'false', '--v4-signing-enabled', 'false', '--min-sdk-version', '26', '--out', target, aligned], 'sign')
    key.unlink()
    verification = run([tools / 'apksigner', 'verify', '--verbose', '--print-certs', '--min-sdk-version', '26', target], 'verify')
    if 'Verified using v2 scheme (APK Signature Scheme v2): true' not in verification:
        raise ValueError('Official APK v2 verification required')
    certs = {v.replace(':', '').lower() for v in re.findall(r'certificate\s+SHA-256\s+digest:\s*([0-9a-fA-F:]{64,95})', verification, re.I)}
    if len(certs) != 1:
        raise ValueError('Unambiguous signer required')
    with zipfile.ZipFile(target) as z:
        names = set(z.namelist())
        if not {'AndroidManifest.xml', 'assets/greeting.txt', packed} <= names or any(n.endswith('.dex') for n in names):
            raise ValueError('An APK of native code only required: %r' % sorted(names))
    row = {'file': target.name, 'package': PACKAGE, 'abi': a.abi, 'activity': ACTIVITY, 'bytes': target.stat().st_size, 'sha256': sha(target),
           'certificate_sha256': next(iter(certs)), 'library_sha256': sha(library)}
    report = {'official_apk_v2_verified': True, 'version_code': VERSION_CODE, 'apk': row, 'versions': versions, 'steps': steps,
              'sources': [{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)} for f in sorted(source.rglob('*')) if f.is_file()]}
    (out / 'report.json').write_text(json.dumps(report, indent=2, ensure_ascii=False) + '\n')
    print(json.dumps({'package': PACKAGE, 'sha256': row['sha256']}))


if __name__ == '__main__':
    main()
