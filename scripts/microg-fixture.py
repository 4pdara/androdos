"""Build and officially sign the microG fixture (samples/art-microg,
art/framework/MICROG-HOST.md), without running it, and fetch the two pinned
microG packages the test runs it with:

- com.androdos.microgfixture contains Google's own client library
  (play-services-basement, and -maps with what it needs, from Google's Maven
  repository, pinned by SHA-256; tests only, never shipped), so the check is the one real apps make;
- the microG packages are the ones src/AndroDos.Core/MicroG.cs pins, laid out
  as the manager keeps them. The manifests' SHA-256 are computed here from the
  same pins (tests only: the product never contains microG): in the app's
  process (version 1), and as the manager has them, in a process of its own
  with microG's settings file and nothing registered with Google (version 2).

The APK is v2-signed with a temporary key and compiled against the official
Android 35 SDK like the other fixtures. No APK is committed."""
import argparse, atexit, hashlib, json, os, re, shutil, subprocess, textwrap, urllib.request, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# The second is the same app under another name: with microG in a process of its own it also registers for push and opens microG's screens.
APPS = {'microg': 'com.androdos.microgfixture', 'shared': 'com.androdos.microgshared'}
ACTIVITY = 'com.androdos.microgfixture.MicroGActivity'
MAVEN = 'https://dl.google.com/dl/android/maven2/com/google/android/gms/'
CLIENT = {'play-services-basement/18.4.0': 'ce5c936fd66814b3602f5c6a5e929911ff973d4b05f6de9996da596bef97cad2',
          'play-services-base/18.4.0': 'eb1a063e5f2bccfc0568957d6699b6efbe741eb7ca785d8dcc9fac4de5d092bc',
          'play-services-tasks/18.1.0': 'd60575eae39350e6234858bc9d7d775375707ae82a684e6caf7f3e41a12e25a2',
          'play-services-maps/19.0.0': 'eeb5e23ef456b816010009b4c94a88d88334430eb1c3678aebdfa67ecefa0ab1'}
PIN = re.compile(r'new\("([a-z.]+)", "(\w+)", (\d+), (\d+), "([0-9a-f]{64})"\)')


def fetch(sources, digest, target):
    problems = []
    for source in sources:
        try:
            with urllib.request.urlopen(urllib.request.Request(source, headers={'User-Agent': 'AndroDos-CI'}), timeout=300) as r, open(target, 'wb') as f:
                shutil.copyfileobj(r, f)
            if sha(target) == digest:
                return source
            problems.append(source + ': another file')
        except OSError as error:
            problems.append('%s: %s' % (source, error))
    raise RuntimeError('; '.join(problems))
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
    source = ROOT / 'samples/art-microg'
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
    client = []
    for path, digest in CLIENT.items():
        name = path.replace('/', '-')
        fetch(['%s%s/%s.aar' % (MAVEN, path, name)], digest, work / (name + '.aar'))
        client.append(work / (name + '.jar'))
        with zipfile.ZipFile(work / (name + '.aar')) as z:
            client[-1].write_bytes(z.read('classes.jar'))
    classes = work / 'classes'
    classes.mkdir()
    run(['javac', '-source', '8', '-target', '8', '-encoding', 'UTF-8', '-classpath', ':'.join(map(str, [android, *client])), '-d', classes,
         *sorted(source.glob('*.java'))], 'javac')
    dex = work / 'dex'
    dex.mkdir()
    run([tools / 'd8', '--min-api', '26', '--lib', android, '--output', dex, *client, *sorted(classes.rglob('*.class'))], 'd8')
    apps = {}
    for name, package in APPS.items():
        linked = work / (name + '-linked.apk')
        run([tools / 'aapt2', 'link', '-I', android, '--manifest', source / 'AndroidManifest.xml', '--rename-manifest-package', package, '--min-sdk-version', '26',
             '--target-sdk-version', '35', '--version-code', str(VERSION_CODE), '--version-name', '1.0', '-o', linked], 'link-' + name)
        unsigned = work / (name + '.unsigned')
        with zipfile.ZipFile(linked) as z, zipfile.ZipFile(unsigned, 'w') as o:
            for info in z.infolist():
                o.writestr(info, z.read(info.filename))
            o.writestr(zipfile.ZipInfo('classes.dex', (1980, 1, 1, 0, 0, 0)), (dex / 'classes.dex').read_bytes(), zipfile.ZIP_DEFLATED)
        key = work / ('temporary-%s-key.p12' % name)
        run(['keytool', '-genkeypair', '-keystore', key, '-storetype', 'PKCS12', '-alias', 'fixture', '-storepass', 'androdos-fixture-only',
             '-keypass', 'androdos-fixture-only', '-keyalg', 'RSA', '-keysize', '2048', '-validity', '3650',
             '-dname', 'CN=AndroDos microG Fixture'], 'keytool-' + name)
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
    # The folder as the manager keeps it (MicroG.InstallAsync), from the same pins.
    code = (ROOT / 'src/AndroDos.Core/MicroG.cs').read_text(encoding='utf-8')
    release = re.search(r'Release = "([^"]+)"', code).group(1)
    pins = PIN.findall(code)
    if [p[0] for p in pins] != ['com.android.vending', 'com.google.android.gms']:
        raise ValueError('Unexpected microG pins: %r' % pins)
    folder, lines, fetched = out / 'set', ['androdos-system-apps 1'], []
    for package, directory, version, size, digest in sorted(pins, key=lambda p: p[1]):
        target = folder / 'priv-app' / directory / (directory + '.apk')
        target.parent.mkdir(parents=True)
        name = '%s-%s.apk' % (package, version)
        fetched.append(fetch(['https://microg.org/fdroid/repo/' + name, 'https://github.com/microg/GmsCore/releases/download/%s/%s' % (release, name)], digest, target))
        if target.stat().st_size != int(size):
            raise ValueError('Unexpected size: ' + name)
        lines.append('file %s %s priv-app/%s/%s.apk' % (digest, size, directory, directory))
    (folder / 'system-apps.sha256').write_text('\n'.join(lines) + '\n', encoding='ascii', newline='\n')
    # As the manager has them (MicroG.Manifest; SYSTEM-APPS.md, version 2): each package is its own Android user (no sharedUserId).
    settings = textwrap.dedent(re.search(r'SettingsText = """\n(.*?)\n *""";', code, re.S).group(1)).replace('ACCOUNT', 'false') + '\n'
    (out / 'shared-microg.xml').write_text(settings, encoding='ascii', newline='\n')
    processes = ['androdos-system-apps 2'] + ['package %s priv-app/%s %s' % (p[0], p[1], p[0]) for p in sorted(pins, key=lambda p: p[1])] + [
        'file %s %d etc/microg.xml' % (sha(out / 'shared-microg.xml'), len(settings))] + lines[1:]
    (out / 'shared-system-apps.sha256').write_text('\n'.join(processes) + '\n', encoding='ascii', newline='\n')
    report = {'microg_manifest_sha256': sha(folder / 'system-apps.sha256'), 'shared_manifest_sha256': sha(out / 'shared-system-apps.sha256'), 'microg_sources': fetched, 'official_apk_v2_verified': True, 'version_code': VERSION_CODE, 'apps': apps, 'versions': versions, 'steps': steps,
              'sources': [{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)} for f in sorted(source.rglob('*')) if f.is_file()]}
    (out / 'report.json').write_text(json.dumps(report, indent=2, ensure_ascii=False) + '\n')
    print(json.dumps({name: {'package': row['package'], 'sha256': row['sha256']} for name, row in apps.items()}))


if __name__ == '__main__':
    main()
