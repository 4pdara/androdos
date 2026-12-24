"""Build and officially sign the app patterns fixture (samples/art-apps,
driven by scripts/apps-windows-tests.py), without running it: things real apps
do that failed in beta 5 and that no other fixture did.

The APK is v2-signed with a temporary key. Public Android APIs only, compiled
against the official Android 35 SDK like the other fixtures. No APK is
committed: CI builds it from these sources."""
import argparse, atexit, hashlib, json, os, random, re, shutil, subprocess, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
APPS = {'apps': 'com.androdos.appsfixture'}
ACTIVITY = 'com.androdos.appsfixture.IconDefault'
VERSION_CODE = 1


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def packed_library(run, ndk, source, work):
    """libpacked.so (jni/packed.c): random bytes in its executable section with the encrypted
    code of jni/payload.c in the middle. Some of the bytes read as `mov $N,%eax; syscall`."""
    build = [ndk / 'bin/clang', '--target=x86_64-linux-android26', '-fPIC', '-O2', '-Wall', '-Wextra', '-Werror']
    run([*build, '-fno-asynchronous-unwind-tables', '-fcf-protection=none', '-c', '-o', work / 'payload.o', source / 'jni/payload.c'], 'ndk-payload')
    run([ndk / 'bin/llvm-objcopy', '-O', 'binary', '--only-section=.text', work / 'payload.o', work / 'payload.bin'], 'ndk-payload-bytes')
    if 'RELOCATION RECORDS' in run([ndk / 'bin/llvm-objdump', '-r', work / 'payload.o'], 'ndk-payload-check'):
        raise ValueError('The payload must not refer to anything outside itself')
    # Between other instructions, as in a real library's code: next to random bytes a few
    # instructions alone could not be told from chance.
    code, key = bytearray(b'\x90' * 48 + (work / 'payload.bin').read_bytes() + b'\x90' * 48), 20261222
    k = key
    for i in range(len(code)):
        k = (k * 1103515245 + 12345) & 0xffffffff
        code[i] ^= (k >> 16) & 255
    rnd = random.Random(20261222)
    around = [bytearray(rnd.randbytes(96 * 1024)) for _ in range(2)]
    for part in around:
        for at in range(1024, len(part), 4096):
            part[at:at + 7] = b'\xb8' + bytes([rnd.randrange(200), 0, 0, 0]) + b'\x0f\x05'
    total = 1
    for byte in around[0] + code + around[1]:
        total = (total * 31 + byte) & 0xffffffff

    def lines(data):
        return ''.join('.byte ' + ','.join(map(str, data[i:i + 32])) + '\n' for i in range(0, len(data), 32))
    (work / 'packed.S').write_text(
        '.section .text.packed,"ax",@progbits\n.p2align 12\n.hidden packed_start,packed_code,packed_code_end,packed_end,packed_sum,packed_key\n'
        '.globl packed_start,packed_code,packed_code_end,packed_end,packed_sum,packed_key\npacked_start:\n' + lines(around[0]) +
        'packed_code:\n' + lines(code) + 'packed_code_end:\n' + lines(around[1]) + 'packed_end:\n.p2align 12\n'
        '.section .rodata,"a",@progbits\n.p2align 2\npacked_sum: .long %d\npacked_key: .long %d\n.section .note.GNU-stack,"",@progbits\n' % (total, key))
    run([*build, '-shared', '-Wl,-z,max-page-size=16384', '-o', work / 'libpacked.so', source / 'jni/packed.c', work / 'packed.S'], 'ndk-packed')
    return (work / 'libpacked.so').read_bytes()


def needed_libraries(run, ndk, source, work):
    """libinner.so (jni/inner.c), with native methods, and libouter.so (jni/outer.c), which needs it."""
    build = [ndk / 'bin/clang', '--target=x86_64-linux-android26', '-fPIC', '-O2', '-Wall', '-Wextra', '-Werror', '-shared', '-Wl,--no-undefined',
             '-Wl,-z,max-page-size=16384']
    run([*build, '-Wl,-soname,libinner.so', '-o', work / 'libinner.so', source / 'jni/inner.c'], 'ndk-inner')
    run([*build, '-Wl,-soname,libouter.so', '-o', work / 'libouter.so', source / 'jni/outer.c', work / 'libinner.so'], 'ndk-outer')
    if '[libinner.so]' not in run([ndk / 'bin/llvm-readelf', '-d', work / 'libouter.so'], 'ndk-outer-check'):
        raise ValueError('libouter.so does not need libinner.so')
    # Loaded by libndk.so only, into address space it reserved (samples/native/reserved_address.h).
    run([*build, '-Wl,-soname,libplaced.so', '-o', work / 'libplaced.so', source.parent / 'native/placed.c'], 'ndk-placed')
    return {name: (work / name).read_bytes() for name in ('libinner.so', 'libouter.so', 'libplaced.so')}


def ndk_library(run, ndk, source, work):
    """libndk.so (jni/ndk*.c, *.cpp): calls the NDK's system libraries, as real apps' native code does."""
    run([ndk / 'bin/clang', '--target=x86_64-linux-android35', '-fPIC', '-O2', '-Wall', '-Wextra', '-Werror', '-shared', '-Wl,--no-undefined',
         '-Wl,-z,max-page-size=16384', '-o', work / 'libndk.so', *sorted((source / 'jni').glob('ndk*.c*')),
         '-landroid', '-lEGL', '-lGLESv2', '-ljnigraphics', '-lmediandk', '-lnativewindow', '-llog', '-lsync', '-lnativehelper', '-ldl'], 'ndk-library')
    return (work / 'libndk.so').read_bytes()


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
    ndks = sorted((sdk / 'ndk').glob('*/toolchains/llvm/prebuilt/linux-x86_64'))
    if not ndks:
        raise ValueError('Official Android NDK required')
    source = ROOT / 'samples/art-apps'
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
    # The activity's classes.
    classes = work / 'classes'
    classes.mkdir()
    run(['javac', '-source', '8', '-target', '8', '-encoding', 'UTF-8', '-classpath', android, '-d', classes,
         *sorted(source.glob('*.java'))], 'javac')
    dex = work / 'dex'
    dex.mkdir()
    run([tools / 'd8', '--min-api', '26', '--lib', android, '--output', dex, *sorted(classes.rglob('*.class'))], 'd8')
    packed = packed_library(run, ndks[-1], source, work)
    ndk = ndk_library(run, ndks[-1], source, work)
    needed = needed_libraries(run, ndks[-1], source, work)
    apps = {}
    for name, package in APPS.items():
        linked = work / (name + '-linked.apk')
        run([tools / 'aapt2', 'link', '-I', android, '--manifest', source / 'AndroidManifest.xml', '--min-sdk-version', '26',
             '--target-sdk-version', '35', '--version-code', str(VERSION_CODE), '--version-name', '1.0', '-o', linked], 'link-' + name)
        unsigned = work / (name + '.unsigned')
        with zipfile.ZipFile(linked) as z, zipfile.ZipFile(unsigned, 'w') as o:
            for info in z.infolist():
                o.writestr(info, z.read(info.filename))
            o.writestr(zipfile.ZipInfo('classes.dex', (1980, 1, 1, 0, 0, 0)), (dex / 'classes.dex').read_bytes(), zipfile.ZIP_DEFLATED)
            o.writestr(zipfile.ZipInfo('lib/x86_64/libpacked.so', (1980, 1, 1, 0, 0, 0)), packed, zipfile.ZIP_STORED)
            o.writestr(zipfile.ZipInfo('lib/x86_64/libndk.so', (1980, 1, 1, 0, 0, 0)), ndk, zipfile.ZIP_STORED)
            for library, data in needed.items():
                o.writestr(zipfile.ZipInfo('lib/x86_64/' + library, (1980, 1, 1, 0, 0, 0)), data, zipfile.ZIP_STORED)
        key = work / ('temporary-%s-key.p12' % name)
        run(['keytool', '-genkeypair', '-keystore', key, '-storetype', 'PKCS12', '-alias', 'fixture', '-storepass', 'androdos-fixture-only',
             '-keypass', 'androdos-fixture-only', '-keyalg', 'RSA', '-keysize', '2048', '-validity', '3650',
             '-dname', 'CN=AndroDos App Patterns Fixture'], 'keytool-' + name)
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
        apps[name] = {'file': target.name, 'package': package, 'activity': ACTIVITY,
                      'bytes': target.stat().st_size, 'sha256': sha(target), 'certificate_sha256': next(iter(certs))}
    report = {'official_apk_v2_verified': True, 'version_code': VERSION_CODE, 'apps': apps, 'versions': versions, 'steps': steps,
              'sources': [{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)} for f in sorted(source.rglob('*')) if f.is_file()]}
    (out / 'report.json').write_text(json.dumps(report, indent=2, ensure_ascii=False) + '\n')
    print(json.dumps({name: {'package': row['package'], 'sha256': row['sha256']} for name, row in apps.items()}))


if __name__ == '__main__':
    main()
