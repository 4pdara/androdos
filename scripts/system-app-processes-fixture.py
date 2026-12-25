"""Build and officially sign the system app processes fixture
(samples/art-system-processes, art/framework/SYSTEM-APPS.md "Processes of their
own"), without running it. Four apps of our own stand in for the packages the
real ones will be:

- accounts (com.androdos.accountfixture): an authenticator with a sign-in
  screen and a native library, and settings (com.androdos.settingsfixture): a
  provider; both of one Android user, so one process, as GmsCore and GSF;
- push (com.androdos.pushfixture): a persistent service apps register with;
- client (com.androdos.processclient): the ordinary app that uses them.

Output:
- set: the folder the engine installs from, with its version 2 manifest;
- negative-changed (one byte of an APK changed), negative-missing (an APK that
  is not there), negative-package (a manifest that names another Android user
  than the APK): the engine or the process must refuse each;
- client-other.apk: the client signed by another key, as a changed app;
- client-second.apk: the client under another package name, as a second app;
- delivery: the same files as an owner delivers them, flat, and lock.json, which
  pins them as art/google/gms-inputs.lock.json pins the real ones;
- delivery-signer: one of them signed by another key, and a lock whose digest
  is that file's but whose signer is the right one.

Each APK is v2-signed with a temporary key (the system apps with one, the client
with another). Public Android APIs only, compiled against the official Android
35 SDK; the native library by the official NDK. No APK is committed."""
import argparse, atexit, hashlib, json, os, re, shutil, subprocess, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'samples/art-system-processes'
USER = 'com.androdos.uid.fixture'
SYSTEM = {  # name: (package, directory, Android user, persistent)
    'accounts': ('com.androdos.accountfixture', 'priv-app/AndroDosAccountFixture', USER, False),
    'settings': ('com.androdos.settingsfixture', 'priv-app/AndroDosSettingsFixture', USER, False),
    'push': ('com.androdos.pushfixture', 'priv-app/AndroDosPushFixture', 'com.androdos.pushfixture', True),
}
CLIENT_PACKAGE = 'com.androdos.processclient'
# The permission file of a store of the system's (push): as Google's packages bring theirs.
ALLOWED = 'etc/permissions/privapp-permissions-com.androdos.pushfixture.xml'
ALLOWED_TEXT = '''<?xml version="1.0" encoding="utf-8"?>
<permissions>
  <privapp-permissions package="com.androdos.pushfixture">
    <permission name="android.permission.INSTALL_PACKAGES"/>
  </privapp-permissions>
</permissions>
'''
SECOND_PACKAGE = CLIENT_PACKAGE + '2'
VERSION_CODE = 5
PASSWORD = 'androdos-fixture-only'


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def apk_path(name):
    directory = SYSTEM[name][1]
    return directory + '/' + directory.split('/')[1] + '.apk'


def manifest_text(folder, users=None):
    """The engine's manifest format, version 2: the packages, then one line per file, sorted by path."""
    lines = ['androdos-system-apps 2']
    for name, (package, directory, user, persistent) in SYSTEM.items():
        lines.append('package %s %s %s%s' % (package, directory, (users or {}).get(name, user), ' persistent' if persistent else ''))
    for path in sorted(p for p in folder.rglob('*') if p.is_file() and p.name != 'system-apps.sha256'):
        lines.append('file %s %d %s' % (sha(path), path.stat().st_size, path.relative_to(folder).as_posix()))
    return '\n'.join(lines) + '\n'


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', required=True)
    out = Path(p.parse_args().output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    sdk = Path(os.environ.get('ANDROID_HOME', '/usr/local/lib/android/sdk'))
    candidates = sorted((sdk / 'build-tools').glob('*/aapt2'))
    ndks = sorted((sdk / 'ndk').glob('*/toolchains/llvm/prebuilt/linux-x86_64'))
    if not candidates or not ndks:
        raise ValueError('Official Android build tools and NDK required')
    tools, ndk = candidates[-1].parent, ndks[-1]
    android = sdk / 'platforms/android-35/android.jar'
    if not android.is_file():
        raise ValueError('Official Android 35 compile-time API required')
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

    versions = {name: run(cmd, 'version-' + name) for name, cmd in [
        ('aapt2', [tools / 'aapt2', 'version']), ('d8', [tools / 'd8', '--version']), ('apksigner', [tools / 'apksigner', 'version']),
        ('javac', ['javac', '-version']), ('ndk_clang', [ndk / 'bin/clang', '--version'])]}

    def key(name):
        path = work / ('temporary-%s-key.p12' % name)
        run(['keytool', '-genkeypair', '-keystore', path, '-storetype', 'PKCS12', '-alias', 'fixture', '-storepass', PASSWORD, '-keypass', PASSWORD,
             '-keyalg', 'RSA', '-keysize', '2048', '-validity', '3650', '-dname', 'CN=AndroDos System Processes Fixture ' + name], 'keytool-' + name)
        return path

    def sign(aligned, target, with_key, label):
        run([tools / 'apksigner', 'sign', '--ks', with_key, '--ks-key-alias', 'fixture', '--ks-pass', 'pass:' + PASSWORD, '--key-pass', 'pass:' + PASSWORD,
             '--v1-signing-enabled', 'false', '--v2-signing-enabled', 'true', '--v3-signing-enabled', 'false', '--v4-signing-enabled', 'false',
             '--min-sdk-version', '26', '--out', target, aligned], 'sign-' + label)
        verification = run([tools / 'apksigner', 'verify', '--verbose', '--print-certs', '--min-sdk-version', '26', target], 'verify-' + label)
        if 'Verified using v2 scheme (APK Signature Scheme v2): true' not in verification:
            raise ValueError('Official APK v2 verification required: ' + label)
        certs = {v.replace(':', '').lower() for v in re.findall(r'certificate\s+SHA-256\s+digest:\s*([0-9a-fA-F:]{64,95})', verification, re.I)}
        if len(certs) != 1:
            raise ValueError('Unambiguous signer required: ' + label)
        return next(iter(certs))

    def build(source_name, package=None):
        """One app, aligned and not signed: resources and manifest by aapt2, classes by javac and d8, native code by the NDK.
        `package`: the same app under another package name, with its permission named after that and its classes the same."""
        name = source_name + ('-second' if package else '')
        source, linked = SOURCE / source_name, work / (name + '-linked.apk')
        extra, manifest = [], source / 'AndroidManifest.xml'
        if package:
            text = manifest.read_text(encoding='utf-8').replace('"%s' % CLIENT_PACKAGE, '"' + package).replace('android:name=".', 'android:name="%s.' % CLIENT_PACKAGE)
            manifest = work / (name + '-manifest') / 'AndroidManifest.xml'
            manifest.parent.mkdir()
            manifest.write_text(text, encoding='utf-8', newline='\n')
        if (source / 'res').is_dir():
            compiled = work / (name + '-res.zip')
            run([tools / 'aapt2', 'compile', '--dir', source / 'res', '-o', compiled], 'compile-' + name)
            extra.append(compiled)
        run([tools / 'aapt2', 'link', '-I', android, '--manifest', manifest, '--min-sdk-version', '26', '--target-sdk-version', '35',
             '--version-code', str(VERSION_CODE), '--version-name', '1.0', '-o', linked, *extra], 'link-' + name)
        classes, dex = work / (name + '-classes'), work / (name + '-dex')
        classes.mkdir()
        dex.mkdir()
        run(['javac', '-source', '8', '-target', '8', '-encoding', 'UTF-8', '-classpath', android, '-d', classes, *sorted(source.glob('*.java'))], 'javac-' + name)
        run([tools / 'd8', '--min-api', '26', '--lib', android, '--output', dex, *sorted(classes.rglob('*.class'))], 'd8-' + name)
        libraries = []
        for code in sorted(source.glob('jni/*.c')):
            library = work / ('lib%s.so' % code.stem)
            run([ndk / 'bin/clang', '--target=x86_64-linux-android26', '-shared', '-fPIC', '-O2', '-Wall', '-Wextra', '-Werror',
                 '-Wl,-soname,' + library.name, '-o', library, code], 'ndk-' + code.stem)
            libraries.append(library)
        unsigned = work / (name + '.unsigned')
        stamp = (1980, 1, 1, 0, 0, 0)
        with zipfile.ZipFile(linked) as z, zipfile.ZipFile(unsigned, 'w') as o:
            for info in z.infolist():
                o.writestr(info, z.read(info.filename))
            o.writestr(zipfile.ZipInfo('classes.dex', stamp), (dex / 'classes.dex').read_bytes(), zipfile.ZIP_DEFLATED)
            for library in libraries:
                o.writestr(zipfile.ZipInfo('lib/x86_64/' + library.name, stamp), library.read_bytes(), zipfile.ZIP_DEFLATED)
        aligned = work / (name + '.aligned')
        run([tools / 'zipalign', '-f', '-p', '4', unsigned, aligned], 'zipalign-' + name)
        return aligned

    keys = {name: key(name) for name in ('system', 'client', 'other')}
    folder = out / 'set'
    certificates, aligned = {}, {}
    for name in SYSTEM:
        aligned[name] = build(name)
        target = folder / apk_path(name)
        target.parent.mkdir(parents=True)
        certificates[name] = sign(aligned[name], target, keys['system'], name)
    aligned['client'] = build('client')
    certificates['client'] = sign(aligned['client'], out / 'client.apk', keys['client'], 'client')
    other = sign(aligned['client'], out / 'client-other.apk', keys['other'], 'client-other')
    if sign(build('client', SECOND_PACKAGE), out / 'client-second.apk', keys['client'], 'client-second') != certificates['client']:
        raise ValueError('The second client has the first one\'s signer')
    if len({certificates[n] for n in SYSTEM}) != 1 or certificates['client'] == certificates['push']:
        raise ValueError('One signer for the system apps and another for the client required')
    allowed = folder / ALLOWED
    allowed.parent.mkdir(parents=True)
    allowed.write_text(ALLOWED_TEXT, encoding='utf-8', newline='\n')
    text = manifest_text(folder)
    write = lambda where, value: (where / 'system-apps.sha256').write_text(value, encoding='ascii', newline='\n')
    write(folder, text)

    push = apk_path('push')
    changed = out / 'negative-changed'
    shutil.copytree(folder, changed)
    data = bytearray((changed / push).read_bytes())
    data[len(data) // 2] ^= 1
    (changed / push).write_bytes(data)
    missing = out / 'negative-missing'
    shutil.copytree(folder, missing)
    (missing / push).unlink()
    package = out / 'negative-package'
    shutil.copytree(folder, package)
    write(package, manifest_text(package, {'settings': SYSTEM['settings'][0]}))

    # As the owner delivers them.
    def lock(where, name='lock.json'):
        rows = []
        for app, (package_name, directory, user, persistent) in SYSTEM.items():
            file = where / (app + '.apk')
            rows.append({'file': file.name, 'package': package_name, 'version_code': VERSION_CODE, 'bytes': file.stat().st_size, 'sha256': sha(file),
                         'signer_sha256': [certificates[app]], 'directory': directory, 'user': user, 'persistent': persistent})
        (where / name).write_text(json.dumps({'schema': 1, 'status': 'fixture', 'packages': rows, 'configuration': [
            {'file': Path(ALLOWED).name, 'path': ALLOWED, 'bytes': allowed.stat().st_size, 'sha256': sha(allowed)}]}, indent=2) + '\n')

    delivery = out / 'delivery'
    delivery.mkdir()
    for app in SYSTEM:
        shutil.copyfile(folder / apk_path(app), delivery / (app + '.apk'))
    shutil.copyfile(allowed, delivery / allowed.name)
    lock(delivery)
    signer = out / 'delivery-signer'
    shutil.copytree(delivery, signer)
    if sign(aligned['push'], signer / 'push.apk', keys['other'], 'push-other') != other:
        raise ValueError('One other signer required')
    for path in signer.glob('*.idsig'):
        path.unlink()
    lock(signer)
    for path in keys.values():
        path.unlink()

    with zipfile.ZipFile(folder / apk_path('accounts')) as z:
        if 'lib/x86_64/libaccountfixture.so' not in z.namelist():
            raise ValueError('The native library is missing')
    report = {
        'official_apk_v2_verified': True, 'client_package': CLIENT_PACKAGE, 'version_code': VERSION_CODE,
        'system': {name: {'package': row[0], 'path': apk_path(name), 'user': row[2], 'persistent': row[3]} for name, row in SYSTEM.items()},
        'manifest_sha256': sha(folder / 'system-apps.sha256'), 'manifest': text,
        'negative': {'negative-changed': {'manifest_sha256': sha(changed / 'system-apps.sha256'), 'message': 'Changed system apps file: ' + push},
                     'negative-missing': {'manifest_sha256': sha(missing / 'system-apps.sha256'), 'message': 'Missing system apps file: ' + push},
                     'negative-package': {'manifest_sha256': sha(package / 'system-apps.sha256')}},
        'client': {'file': 'client.apk', 'bytes': (out / 'client.apk').stat().st_size, 'sha256': sha(out / 'client.apk')},
        'client_other': {'file': 'client-other.apk', 'bytes': (out / 'client-other.apk').stat().st_size, 'sha256': sha(out / 'client-other.apk')},
        'client_second': {'file': 'client-second.apk', 'package': SECOND_PACKAGE, 'bytes': (out / 'client-second.apk').stat().st_size, 'sha256': sha(out / 'client-second.apk')},
        'certificate_sha256': certificates, 'other_certificate_sha256': other, 'versions': versions, 'steps': steps,
        'sources': [{'file': f.relative_to(SOURCE).as_posix(), 'sha256': sha(f)} for f in sorted(SOURCE.rglob('*')) if f.is_file()]}
    (out / 'report.json').write_text(json.dumps(report, indent=2, ensure_ascii=False) + '\n')
    print(json.dumps({'manifest_sha256': report['manifest_sha256'], 'system': sorted(report['system'])}))


if __name__ == '__main__':
    main()
