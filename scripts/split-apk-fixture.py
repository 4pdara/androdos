"""Build and officially sign the split APK fixture (samples/art-split,
art/framework/SPLIT-APK.md), without running it: an app installed as Google
Play installs an app bundle on a phone, base.apk with

- split_config.mdpi.apk: the density split (aapt2 --split; the drawable
  split_swatch has an mdpi value only, so it lives only here);
- split_config.iw.apk: the language split (aapt2 --split; the Hebrew
  split_greeting);
- split_config.x86_64.apk: the ABI split, carrying lib/x86_64/libsplitnative.so
  (built with the official NDK; its natives registered through
  libnativehelper's MAKE_JNI_NATIVE_METHOD, the pinned header);
- split_feature.apk: a feature split with code (classes.dex).

Every APK is v2-signed with one key. The negative sets the gate must refuse,
each with the original PackageManager's message: a split signed with another
key, a split with another versionCode, the splits without their base, and the
set without the ABI split the base requires (requiredSplitTypes). Public
Android APIs only, compiled against the official Android 35 SDK like the
resource fixture. No APK is committed: CI builds them from these sources."""
import argparse, atexit, hashlib, io, json, os, re, shutil, struct, subprocess, tarfile, time, urllib.request, zipfile, zlib
from pathlib import Path, PurePosixPath

ROOT = Path(__file__).resolve().parents[1]
PACKAGE = 'com.androdos.splitfixture'
VERSION_CODE = 7
# Files as the installer names them (split_<name>.apk), and the split names.
SPLITS = {'split_config.mdpi.apk': 'config.mdpi', 'split_config.iw.apk': 'config.iw',
          'split_config.x86_64.apk': 'config.x86_64', 'split_feature.apk': 'feature'}
SET = ['base.apk'] + sorted(SPLITS)
# The swatch: 48x48 mdpi pixels of one colour (0x129a6b), nowhere but the density split.
SWATCH_RGB = (0x12, 0x9a, 0x6b)
# The negative sets and what the original PackageManager says about each
# (art/framework/SPLIT-APK.md "Refusals").
NEGATIVE = {
    'negative-signature': {'error': 'INSTALL_PARSE_FAILED_INCONSISTENT_CERTIFICATES', 'message': 'split_config.mdpi.apk has mismatched certificates'},
    'negative-version': {'error': 'INSTALL_PARSE_FAILED_BAD_MANIFEST', 'message': 'Inconsistent version 8 in /data/app/%s/split_config.x86_64.apk; expected 7' % PACKAGE},
    'negative-missing-base': {'error': 'INSTALL_PARSE_FAILED_BAD_MANIFEST', 'message': 'Missing base APK in /data/app/' + PACKAGE},
    'negative-missing-abi': {'error': 'INSTALL_FAILED_MISSING_SPLIT', 'message': 'Missing split for ' + PACKAGE},
}


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def png(path, width, height, rgb):
    """A truecolour PNG of one colour (written here, so no binary is committed)."""
    raw = (b'\0' + bytes(rgb) * width) * height
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)
    Path(path).write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)) +
                          chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


def nativehelper_headers(out):
    """libnativehelper's platform header-only include directory (jni_macros.h)
    from the archive pinned in art/source-inputs.lock.json, its tree checked
    as scripts/art-source-snapshot.py checks it."""
    lock = json.loads((ROOT / 'art/source-inputs.lock.json').read_text())
    spec = next(s for s in lock['archives'] if s['destination'] == 'libnativehelper')
    for attempt in range(4):
        try:
            with urllib.request.urlopen(spec['url'], timeout=60) as r:
                data = r.read(8 * 1024 * 1024 + 1)
            break
        except OSError:
            if attempt == 3:
                raise
            time.sleep(10 * (attempt + 1))
    if len(data) > 8 * 1024 * 1024:
        raise ValueError('libnativehelper archive too large')
    rows = []
    with tarfile.open(fileobj=io.BytesIO(data), mode='r:gz') as archive:
        for member in archive.getmembers():
            if member.isfile():
                rows.append([member.name, 'file', member.mode & 0o777, member.size, hashlib.sha256(archive.extractfile(member).read()).hexdigest()])
            elif member.issym() or member.islnk():
                rows.append([member.name, 'symlink' if member.issym() else 'hardlink', member.linkname])
            elif not member.isdir():
                raise ValueError(member.name)
        tree = hashlib.sha256(json.dumps(sorted(rows), separators=(',', ':')).encode()).hexdigest()
        if tree != spec['tree_sha256']:
            raise ValueError('Changed libnativehelper tree')
        include = out / 'nativehelper-include'
        for member in archive.getmembers():
            path = PurePosixPath(member.name)
            if not member.isfile() or path.is_absolute() or '..' in path.parts or path.parts[0] != 'include_platform_header_only':
                continue
            target = include.joinpath(*path.parts[1:])
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(archive.extractfile(member).read())
    if not (include / 'nativehelper/jni_macros.h').is_file():
        raise ValueError('jni_macros.h missing from the pinned libnativehelper')
    return include, {'project': spec['project'], 'commit': spec['commit'], 'tree_sha256': tree}


def rezip(source, target, drop=(), add_deflated=(), add_stored=()):
    """The APK's entries without `drop`, plus new entries (name, bytes)."""
    with zipfile.ZipFile(source) as z, zipfile.ZipFile(target, 'w') as o:
        for info in z.infolist():
            if info.filename not in drop:
                o.writestr(info, z.read(info.filename))
        for name, data in add_deflated:
            o.writestr(zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0)), data, zipfile.ZIP_DEFLATED)
        for name, data in add_stored:
            o.writestr(zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0)), data, zipfile.ZIP_STORED)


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
    source = ROOT / 'samples/art-split'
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
                                                                     ('apksigner', [tools / 'apksigner', 'version']), ('javac', ['javac', '-version']),
                                                                     ('ndk_clang', [ndks[-1] / 'bin/clang', '--version'])]}
    # The base with its density and language splits, linked in one step as
    # aapt2 builds configuration splits (one resource table, shared ids).
    res = work / 'res'
    shutil.copytree(source / 'base/res', res)
    (res / 'drawable-mdpi').mkdir()
    png(res / 'drawable-mdpi/split_swatch.png', 48, 48, SWATCH_RGB)
    compiled = work / 'compiled-res.zip'
    generated = work / 'generated'
    generated.mkdir()
    run([tools / 'aapt2', 'compile', '--dir', res, '-o', compiled], 'compile-resources')
    run([tools / 'aapt2', 'link', '-I', android, '--manifest', source / 'base/AndroidManifest.xml', '--min-sdk-version', '26',
         '--target-sdk-version', '35', '--version-code', str(VERSION_CODE), '--version-name', '1.0', '--java', generated,
         '-o', work / 'base-linked.apk', compiled, '--split', '%s:mdpi' % (work / 'mdpi-linked.apk'), '--split', '%s:iw' % (work / 'iw-linked.apk')],
        'link-base-and-config-splits')

    def dex(name, sources):
        classes = work / (name + '-classes')
        classes.mkdir()
        run(['javac', '-source', '8', '-target', '8', '-encoding', 'UTF-8', '-classpath', android, '-d', classes, *sources], 'javac-' + name)
        output = work / (name + '-dex')
        output.mkdir()
        run([tools / 'd8', '--min-api', '26', '--lib', android, '--output', output, *sorted(classes.rglob('*.class'))], 'd8-' + name)
        return (output / 'classes.dex').read_bytes()

    base_dex = dex('base', [*sorted((source / 'base').glob('*.java')), *sorted(generated.rglob('*.java'))])
    feature_dex = dex('feature', sorted((source / 'feature').glob('*.java')))

    def split_manifest(name, version):
        manifest = work / ('%s-%d.xml' % (name, version))
        manifest.write_text((source / name / 'AndroidManifest.xml').read_text().replace('@VERSION_CODE@', str(version)))
        linked = work / ('%s-%d-linked.apk' % (name, version))
        run([tools / 'aapt2', 'link', '-I', android, '--manifest', manifest, '-o', linked], 'link-%s-%d' % (name, version))
        return linked

    # The ABI split's library: the official NDK's clang for x86_64, libc++
    # linked statically (the library is self-contained), the pinned
    # libnativehelper header for MAKE_JNI_NATIVE_METHOD.
    include, nativehelper = nativehelper_headers(work)
    library = work / 'libsplitnative.so'
    run([ndks[-1] / 'bin/clang++', '--target=x86_64-linux-android26', '-shared', '-fPIC', '-O2', '-Wall', '-Werror', '-std=c++17',
         '-static-libstdc++', '-I', include, '-o', library, source / 'jni/splitnative.cpp'], 'ndk-splitnative')
    so = library.read_bytes()
    # Bundletool's code and ABI splits have no resource table.
    unsigned = {}
    rezip(work / 'base-linked.apk', work / 'base.unsigned', add_deflated=[('classes.dex', base_dex)])
    unsigned['base.apk'] = work / 'base.unsigned'
    rezip(work / 'mdpi-linked.apk', work / 'mdpi.unsigned')
    unsigned['split_config.mdpi.apk'] = work / 'mdpi.unsigned'
    rezip(work / 'iw-linked.apk', work / 'iw.unsigned')
    unsigned['split_config.iw.apk'] = work / 'iw.unsigned'
    for version in (VERSION_CODE, VERSION_CODE + 1):
        rezip(split_manifest('abi', version), work / ('abi-%d.unsigned' % version), drop=('resources.arsc',),
              add_stored=[('lib/x86_64/libsplitnative.so', so)])
    unsigned['split_config.x86_64.apk'] = work / ('abi-%d.unsigned' % VERSION_CODE)
    rezip(split_manifest('feature', VERSION_CODE), work / 'feature.unsigned', drop=('resources.arsc',), add_deflated=[('classes.dex', feature_dex)])
    unsigned['split_feature.apk'] = work / 'feature.unsigned'

    keys = {}
    for key in ('fixture', 'other'):
        keys[key] = work / ('temporary-split-%s-key.p12' % key)
        run(['keytool', '-genkeypair', '-keystore', keys[key], '-storetype', 'PKCS12', '-alias', 'fixture', '-storepass', 'androdos-fixture-only',
             '-keypass', 'androdos-fixture-only', '-keyalg', 'RSA', '-keysize', '2048', '-validity', '3650',
             '-dname', 'CN=AndroDos Split Fixture' + ('' if key == 'fixture' else ' Other Key')], 'keytool-' + key)
    certificates = {}

    def sign(source_apk, target, key):
        aligned = work / (target.name + '.aligned')
        run([tools / 'zipalign', '-f', '-p', '4', source_apk, aligned], 'zipalign-' + target.parent.name + '-' + target.name)
        run([tools / 'apksigner', 'sign', '--ks', keys[key], '--ks-key-alias', 'fixture', '--ks-pass', 'pass:androdos-fixture-only',
             '--key-pass', 'pass:androdos-fixture-only', '--v1-signing-enabled', 'false', '--v2-signing-enabled', 'true',
             '--v3-signing-enabled', 'false', '--v4-signing-enabled', 'false', '--min-sdk-version', '26', '--out', target, aligned],
            'sign-' + target.parent.name + '-' + target.name)
        aligned.unlink()
        verification = run([tools / 'apksigner', 'verify', '--verbose', '--print-certs', '--min-sdk-version', '26', target], 'verify-' + target.parent.name + '-' + target.name)
        if 'Verified using v2 scheme (APK Signature Scheme v2): true' not in verification:
            raise ValueError('Official APK v2 verification required: ' + target.name)
        certs = {v.replace(':', '').lower() for v in re.findall(r'certificate\s+SHA-256\s+digest:\s*([0-9a-fA-F:]{64,95})', verification, re.I)}
        if len(certs) != 1:
            raise ValueError('Unambiguous signer required: ' + target.name)
        certificates.setdefault(key, set()).add(next(iter(certs)))

    sets = {}
    good = out / 'set'
    good.mkdir()
    for name in SET:
        sign(unsigned[name], good / name, 'fixture')
    sets['set'] = SET
    for name in NEGATIVE:
        (out / name).mkdir()
    for name in SET:
        shutil.copyfile(good / name, out / 'negative-signature' / name)
        shutil.copyfile(good / name, out / 'negative-version' / name)
        if name != 'base.apk':
            shutil.copyfile(good / name, out / 'negative-missing-base' / name)
        if name != 'split_config.x86_64.apk':
            shutil.copyfile(good / name, out / 'negative-missing-abi' / name)
    (out / 'negative-signature/split_config.mdpi.apk').unlink()
    sign(unsigned['split_config.mdpi.apk'], out / 'negative-signature/split_config.mdpi.apk', 'other')
    (out / 'negative-version/split_config.x86_64.apk').unlink()
    sign(work / ('abi-%d.unsigned' % (VERSION_CODE + 1)), out / 'negative-version/split_config.x86_64.apk', 'fixture')
    for name in NEGATIVE:
        sets[name] = sorted(f.name for f in (out / name).iterdir())
    if len(certificates['fixture']) != 1 or len(certificates['other']) != 1 or certificates['fixture'] == certificates['other']:
        raise ValueError('Two distinct fixture signers required')
    for key in keys.values():
        key.unlink()
    # (Split manifests carry no uses-sdk: the set's minimum is the base's, 26.)
    # The payload of each APK is where a Play install has it.
    def names(path):
        with zipfile.ZipFile(path) as z:
            return set(z.namelist())
    base = names(good / 'base.apk')
    if not {'AndroidManifest.xml', 'classes.dex', 'resources.arsc'} <= base or any(n.startswith(('lib/', 'res/drawable')) for n in base):
        raise ValueError('The base APK must hold no native code and no swatch: %r' % sorted(base))
    if not any(n.startswith('res/drawable-mdpi') and n.endswith('/split_swatch.png') for n in names(good / 'split_config.mdpi.apk')):
        raise ValueError('The density split holds no swatch')
    if 'lib/x86_64/libsplitnative.so' not in names(good / 'split_config.x86_64.apk') or 'classes.dex' not in names(good / 'split_feature.apk'):
        raise ValueError('The ABI split needs its library and the feature split its code')
    run([tools / 'aapt2', 'dump', 'resources', good / 'split_config.iw.apk'], 'dump-language-split')
    report = {'official_apk_v2_verified': True, 'package': PACKAGE, 'activity': PACKAGE + '.SplitActivity', 'version_code': VERSION_CODE,
              'split_names': SPLITS, 'swatch_rgb': '%02x%02x%02x' % SWATCH_RGB,
              'certificate_sha256': next(iter(certificates['fixture'])), 'other_certificate_sha256': next(iter(certificates['other'])),
              'sets': {name: [{'file': f, 'bytes': (out / name / f).stat().st_size, 'sha256': sha(out / name / f)} for f in files] for name, files in sets.items()},
              'negative': NEGATIVE, 'native_library': {'file': 'lib/x86_64/libsplitnative.so', 'sha256': hashlib.sha256(so).hexdigest()},
              'nativehelper': nativehelper, 'versions': versions, 'steps': steps,
              'sources': [{'file': f.relative_to(source).as_posix(), 'sha256': sha(f)} for f in sorted(source.rglob('*')) if f.is_file()]}
    (out / 'report.json').write_text(json.dumps(report, indent=2, ensure_ascii=False) + '\n')
    print(json.dumps({k: [r['file'] for r in v] for k, v in report['sets'].items()}))


if __name__ == '__main__':
    main()
