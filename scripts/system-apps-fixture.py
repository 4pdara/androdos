"""Build and officially sign the system apps fixture (samples/art-system,
art/framework/SYSTEM-APPS.md, M4 groundwork), without running it:

- the system fixture, com.androdos.systemfixture: a privileged system app
  (two normal permissions it defines, two privileged platform permissions,
  two runtime permissions, an exported bound service with a permission, a
  service that is not exported, an exported content provider);
- the folder the engine installs system apps from, laid out as /system
  (priv-app/AndroDosSystemFixture/AndroDosSystemFixture.apk and the
  etc/permissions, etc/default-permissions and etc/sysconfig files of
  samples/art-system/etc), with its manifest system-apps.sha256 (each file's
  SHA-256, size and path), which the caller pins by its SHA-256;
- a copy of that folder with one configuration file changed after the
  manifest was written, which the engine must refuse;
- the client app, com.androdos.systemclient: an ordinary app that binds to
  the service and queries the provider.

Each APK is v2-signed with its own temporary key. Public Android APIs only,
compiled against the official Android 35 SDK like the other fixtures. No
APK is committed: CI builds them from these sources."""
import argparse, atexit, hashlib, json, os, re, shutil, subprocess, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SYSTEM_PACKAGE = 'com.androdos.systemfixture'
CLIENT_PACKAGE = 'com.androdos.systemclient'
SYSTEM_DIRECTORY = 'priv-app/AndroDosSystemFixture'
SYSTEM_APK = SYSTEM_DIRECTORY + '/AndroDosSystemFixture.apk'
VERSION_CODE = 3
CHANGED = 'etc/permissions/privapp-permissions-androdos-fixture.xml'


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def manifest_text(folder):
    """The engine's manifest format: a header, then one line per file, sorted by path."""
    lines = ['androdos-system-apps 1']
    for path in sorted(p for p in folder.rglob('*') if p.is_file() and p.name != 'system-apps.sha256'):
        relative = path.relative_to(folder).as_posix()
        lines.append('file %s %d %s' % (sha(path), path.stat().st_size, relative))
    return '\n'.join(lines) + '\n'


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
    source = ROOT / 'samples/art-system'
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
    certificates = {}

    def build(name):
        """One app: its manifest linked by aapt2, its classes by javac and d8, v2-signed with its own key."""
        linked = work / (name + '-linked.apk')
        run([tools / 'aapt2', 'link', '-I', android, '--manifest', source / name / 'AndroidManifest.xml', '--min-sdk-version', '26',
             '--target-sdk-version', '35', '--version-code', str(VERSION_CODE), '--version-name', '1.0', '-o', linked], 'link-' + name)
        classes = work / (name + '-classes')
        classes.mkdir()
        run(['javac', '-source', '8', '-target', '8', '-encoding', 'UTF-8', '-classpath', android, '-d', classes,
             *sorted((source / name).glob('*.java'))], 'javac-' + name)
        dex = work / (name + '-dex')
        dex.mkdir()
        run([tools / 'd8', '--min-api', '26', '--lib', android, '--output', dex, *sorted(classes.rglob('*.class'))], 'd8-' + name)
        unsigned = work / (name + '.unsigned')
        with zipfile.ZipFile(linked) as z, zipfile.ZipFile(unsigned, 'w') as o:
            for info in z.infolist():
                o.writestr(info, z.read(info.filename))
            o.writestr(zipfile.ZipInfo('classes.dex', (1980, 1, 1, 0, 0, 0)), (dex / 'classes.dex').read_bytes(), zipfile.ZIP_DEFLATED)
        key = work / ('temporary-%s-key.p12' % name)
        run(['keytool', '-genkeypair', '-keystore', key, '-storetype', 'PKCS12', '-alias', 'fixture', '-storepass', 'androdos-fixture-only',
             '-keypass', 'androdos-fixture-only', '-keyalg', 'RSA', '-keysize', '2048', '-validity', '3650',
             '-dname', 'CN=AndroDos System Apps Fixture ' + name], 'keytool-' + name)
        aligned = work / (name + '.aligned')
        run([tools / 'zipalign', '-f', '-p', '4', unsigned, aligned], 'zipalign-' + name)
        target = work / (name + '.apk')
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
        certificates[name] = next(iter(certs))
        with zipfile.ZipFile(target) as z:
            if not {'AndroidManifest.xml', 'classes.dex', 'resources.arsc'} <= set(z.namelist()):
                raise ValueError('Incomplete APK: ' + name)
        return target

    system_apk = build('system')
    client_apk = build('client')
    if certificates['system'] == certificates['client']:
        raise ValueError('Two distinct signers required')
    run([tools / 'aapt2', 'dump', 'permissions', system_apk], 'dump-permissions-system')
    run([tools / 'aapt2', 'dump', 'xmltree', '--file', 'AndroidManifest.xml', system_apk], 'dump-manifest-system')
    # The folder the engine installs from, as /system.
    folder = out / 'set'
    (folder / SYSTEM_DIRECTORY).mkdir(parents=True)
    shutil.copyfile(system_apk, folder / SYSTEM_APK)
    configuration = sorted(p for p in (source / 'etc').rglob('*.xml'))
    for path in configuration:
        target = folder / 'etc' / path.relative_to(source / 'etc')
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, target)
    text = manifest_text(folder)
    (folder / 'system-apps.sha256').write_text(text, encoding='ascii', newline='\n')
    # The same folder with one file changed after its manifest was written.
    changed = out / 'negative-changed'
    shutil.copytree(folder, changed)
    with open(changed / CHANGED, 'a', encoding='utf-8', newline='\n') as f:
        f.write('<!-- changed after the manifest was written -->\n')
    shutil.copyfile(client_apk, out / 'client.apk')
    files = [{'path': line.split(' ', 3)[3], 'sha256': line.split(' ')[1], 'bytes': int(line.split(' ')[2])} for line in text.splitlines()[1:]]
    report = {'official_apk_v2_verified': True, 'system_package': SYSTEM_PACKAGE, 'client_package': CLIENT_PACKAGE,
              'client_activity': CLIENT_PACKAGE + '.ClientActivity', 'version_code': VERSION_CODE,
              'system_apk': SYSTEM_APK, 'files': files, 'manifest_sha256': sha(folder / 'system-apps.sha256'),
              'negative': {'negative-changed': {'changed': CHANGED, 'message': 'Changed system apps file: ' + CHANGED}},
              'client': {'file': 'client.apk', 'bytes': (out / 'client.apk').stat().st_size, 'sha256': sha(out / 'client.apk')},
              'certificate_sha256': certificates, 'versions': versions, 'steps': steps,
              'sources': [{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)} for f in sorted(source.rglob('*')) if f.is_file()]}
    (out / 'report.json').write_text(json.dumps(report, indent=2, ensure_ascii=False) + '\n')
    print(json.dumps({'manifest_sha256': report['manifest_sha256'], 'files': [f['path'] for f in files]}))


if __name__ == '__main__':
    main()
