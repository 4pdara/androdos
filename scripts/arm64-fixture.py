"""Build and officially sign the ARM fixture (samples/art-arm64, driven by
scripts/arm64-windows-tests.py), without running it: an app whose native code is
built for one ARM ABI only (--abi arm64-v8a, or armeabi-v7a), by the official
NDK's clang, with the NDK's shared C++ library beside it as in most apps. The
engine translates it (docs/ARM-TRANSLATION.md).

The APK is v2-signed with a temporary key. No APK is committed: CI builds it
from these sources."""
import argparse, atexit, hashlib, json, os, re, shutil, subprocess, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PACKAGE = 'com.androdos.armapp'
LIBRARIES = ['libarmapp', 'libc++_shared', 'libplaced']
ABIS = {'arm64-v8a': ('aarch64-linux-android26', 'aarch64-linux-android'), 'armeabi-v7a': ('armv7a-linux-androideabi26', 'arm-linux-androideabi')}
VERSION_CODE = 1


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', required=True)
    p.add_argument('--abi', choices=sorted(ABIS), default='arm64-v8a')
    a = p.parse_args()
    triple, sysroot = ABIS[a.abi]
    libraries = ['lib/%s/%s.so' % (a.abi, name) for name in LIBRARIES]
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
    source = ROOT / 'samples/art-arm64'
    work = out / 'work'
    work.mkdir()
    atexit.register(shutil.rmtree, work, True)
    steps = []

    def run(command, label):
        cmd = list(map(str, command))
        r = subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=300, cwd=work)
        (out / (label + '.log')).write_text(r.stdout + r.stderr)
        steps.append({'command': cmd, 'exit': r.returncode})
        if r.returncode:
            raise RuntimeError(label + ': ' + (r.stdout + r.stderr)[-4000:])
        return r.stdout + r.stderr

    versions = {name: run(cmd, 'version-' + name) for name, cmd in [('aapt2', [tools / 'aapt2', 'version']), ('d8', [tools / 'd8', '--version']),
                                                                     ('apksigner', [tools / 'apksigner', 'version']), ('javac', ['javac', '-version']),
                                                                     ('ndk_clang', [ndks[-1] / 'bin/clang', '--version'])]}
    library = work / 'libarmapp.so'
    run([ndks[-1] / 'bin/clang++', '--target=' + triple, '-std=c++20', '-fPIC', '-O2', '-shared', '-Wall', '-Wextra', '-Werror',
         '-Wl,-soname,libarmapp.so', '-o', library, source / 'jni/armapp.cpp', '-landroid', '-ljnigraphics', '-lEGL', '-lGLESv2', '-lOpenSLES', '-llog', '-lm'], 'ndk-armapp')
    placed = work / 'libplaced.so'  # samples/native/reserved_address.h
    run([ndks[-1] / 'bin/clang', '--target=' + triple, '-fPIC', '-O2', '-shared', '-Wall', '-Wextra', '-Werror',
         '-Wl,-soname,libplaced.so', '-o', placed, source.parent / 'native/placed.c'], 'ndk-placed')
    shared = ndks[-1] / 'sysroot/usr/lib' / sysroot / 'libc++_shared.so'
    classes = work / 'classes'
    classes.mkdir()
    run(['javac', '-source', '8', '-target', '8', '-encoding', 'UTF-8', '-classpath', android, '-d', classes, *sorted((source / 'java').rglob('*.java'))], 'javac')
    dex = work / 'dex'
    dex.mkdir()
    run([tools / 'd8', '--min-api', '26', '--lib', android, '--output', dex, *sorted(classes.rglob('*.class'))], 'd8')
    linked = work / 'linked.apk'
    run([tools / 'aapt2', 'link', '-I', android, '--manifest', source / 'AndroidManifest.xml', '--min-sdk-version', '26',
         '--target-sdk-version', '35', '--version-code', str(VERSION_CODE), '--version-name', '1.0', '-A', source / 'assets', '-o', linked], 'link')
    unsigned = work / 'unsigned.apk'
    with zipfile.ZipFile(linked) as z, zipfile.ZipFile(unsigned, 'w') as o:
        for info in z.infolist():
            o.writestr(info, z.read(info.filename))
        for name, file in [('classes.dex', dex / 'classes.dex'), *zip(libraries, [library, shared, placed])]:
            o.writestr(zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0)), file.read_bytes(), zipfile.ZIP_DEFLATED)
    key = work / 'temporary-arm64-key.p12'
    run(['keytool', '-genkeypair', '-keystore', key, '-storetype', 'PKCS12', '-alias', 'fixture', '-storepass', 'androdos-fixture-only',
         '-keypass', 'androdos-fixture-only', '-keyalg', 'RSA', '-keysize', '2048', '-validity', '3650',
         '-dname', 'CN=AndroDos ARM Fixture'], 'keytool')
    aligned = work / 'aligned.apk'
    run([tools / 'zipalign', '-f', '-p', '4', unsigned, aligned], 'zipalign')
    target = out / ('%s-fixture.apk' % ('arm64' if a.abi == 'arm64-v8a' else 'arm'))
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
        if sorted(n for n in z.namelist() if n.startswith('lib/')) != sorted(libraries):
            raise ValueError('Native code for %s only required: %r' % (a.abi, z.namelist()))
    row = {'file': target.name, 'package': PACKAGE, 'abi': a.abi, 'bytes': target.stat().st_size, 'sha256': sha(target),
           'certificate_sha256': next(iter(certs)), 'library_sha256': sha(library)}
    report = {'official_apk_v2_verified': True, 'version_code': VERSION_CODE, 'apk': row, 'versions': versions, 'steps': steps,
              'sources': [{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)} for f in sorted(source.rglob('*')) if f.is_file()]}
    (out / 'report.json').write_text(json.dumps(report, indent=2, ensure_ascii=False) + '\n')
    print(json.dumps({'package': PACKAGE, 'sha256': row['sha256'], 'bytes': row['bytes']}))


if __name__ == '__main__':
    main()
