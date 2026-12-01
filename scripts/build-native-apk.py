"""Build and sign real NativeActivity APK fixtures with official Android SDK/NDK tools."""
from pathlib import Path
import argparse
import atexit
import hashlib
import json
import os
import re
import shutil
import subprocess
import zipfile


def sha(data):
    return hashlib.sha256(data).hexdigest()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--output', required=True)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    out = Path(args.output).resolve()
    out.mkdir(parents=True, exist_ok=True)
    if any(out.iterdir()):
        raise SystemExit('Use a fresh fixture output directory')
    sdk = Path(os.environ.get('ANDROID_HOME', '/usr/local/lib/android/sdk'))
    build_tools = sorted((sdk / 'build-tools').glob('*/aapt2'))
    platforms = sorted((sdk / 'platforms').glob('android-*/android.jar'))
    ndks = sorted((sdk / 'ndk').glob('*/toolchains/llvm/prebuilt/linux-x86_64'))
    if not build_tools or not platforms or not ndks:
        raise SystemExit('Official Android SDK build-tools/platform and NDK are required')
    tools = build_tools[-1].parent
    android_jar = next((p for p in platforms if p.parent.name == 'android-35'), platforms[-1])
    ndk = ndks[-1]
    compiler = ndk / 'bin/clang'
    steps = []

    def run(command, label):
        result = subprocess.run([str(x) for x in command], capture_output=True, text=True,
                                encoding='utf-8', errors='replace', timeout=180)
        output = result.stdout + result.stderr
        (out / (label + '.log')).write_text(output)
        steps.append({'command': [str(x) for x in command], 'exit': result.returncode, 'log': label + '.log'})
        if result.returncode:
            print(output)
            result.check_returncode()
        return output

    run([compiler, '--version'], 'ndk-clang-version')
    run([tools / 'aapt2', 'version'], 'aapt2-version')
    run([tools / 'apksigner', 'version'], 'apksigner-version')
    keystore = out / 'fixture-key.p12'
    atexit.register(keystore.unlink, missing_ok=True)
    # Build-only disposable fixture key, never a production publishing credential.
    run(['keytool', '-genkeypair', '-keystore', keystore, '-storetype', 'PKCS12', '-alias', 'fixture',
         '-storepass', 'androdos-fixture-only', '-keypass', 'androdos-fixture-only', '-keyalg', 'RSA',
         '-keysize', '2048', '-validity', '3650', '-dname', 'CN=AndroDos Development Fixture'], 'create-fixture-key')
    manifest_template = (root / 'samples/native-activity/AndroidManifest.xml').read_text()
    samples = []
    for variant, number in [('a', 0), ('b', 1)]:
        manifest = out / ('manifest-' + variant + '.xml')
        manifest.write_text(manifest_template.replace('android:versionCode="1"', f'android:versionCode="{number + 1}"')
                            .replace('android:versionName="A"', f'android:versionName="{variant.upper()}"'))
        unsigned = out / ('unsigned-' + variant + '.apk')
        run([tools / 'aapt2', 'link', '-I', android_jar, '--manifest', manifest,
             '--min-sdk-version', '26', '--target-sdk-version', '35', '-o', unsigned], 'aapt2-' + variant)
        libraries = {}
        with zipfile.ZipFile(unsigned, 'a', zipfile.ZIP_STORED) as archive:
            binary_manifest = archive.read('AndroidManifest.xml')
            (out / ('manifest-' + variant + '.bin')).write_bytes(binary_manifest)
            for abi, target in [('x86_64', 'x86_64-linux-android26'), ('arm64-v8a', 'aarch64-linux-android26')]:
                file = out / (variant + '-' + abi + '.so')
                arch_flags = ['-mno-red-zone'] if abi == 'x86_64' else ['-ffixed-x18']
                run([compiler, '--target=' + target, '--sysroot=' + str(ndk / 'sysroot'), '-shared', '-nostdlib',
                     '-fPIC', '-O2', '-fno-stack-protector', '-fno-exceptions', '-fno-rtti',
                     '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', *arch_flags,
                     '-Wl,--hash-style=sysv', '-Wl,--pack-dyn-relocs=none', '-Wl,-z,max-page-size=16384',
                     '-Wl,-soname,libandrodos_sample.so', '-Wl,--no-undefined',
                     '-DSAMPLE_VARIANT=' + str(number), root / 'samples/native-activity/native_activity.c',
                     '-landroid', '-llog', '-o', file], 'native-' + variant + '-' + abi)
                metadata = run([ndk / 'bin/llvm-readelf', '--dyn-syms', '--version-info', '--dynamic', file],
                               'elf-metadata-' + variant + '-' + abi)
                print(metadata)
                data = file.read_bytes()
                name = 'lib/' + abi + '/libandrodos_sample.so'
                archive.writestr(name, data)
                libraries[abi] = {'entry': name, 'sha256': sha(data), 'bytes': len(data), 'file': file.name}
        aligned = out / ('aligned-' + variant + '.apk')
        run([tools / 'zipalign', '-P', '16', '-f', '4', unsigned, aligned], 'zipalign-' + variant)
        apk = out / ('sample-' + variant + '.apk')
        run([tools / 'apksigner', 'sign', '--ks', keystore, '--ks-key-alias', 'fixture',
             '--ks-pass', 'pass:androdos-fixture-only', '--key-pass', 'pass:androdos-fixture-only',
             '--v1-signing-enabled', 'false', '--v2-signing-enabled', 'true', '--v3-signing-enabled', 'false',
             '--v4-signing-enabled', 'false', '--out', apk, aligned], 'sign-' + variant)
        verified = run([tools / 'apksigner', 'verify', '--verbose', '--print-certs', apk], 'verify-' + variant)
        if not re.search(r'Verified using v2 scheme.*true', verified):
            raise RuntimeError('Official apksigner did not confirm v2 signing')
        certs = [value.replace(':', '').lower() for value in
                 re.findall(r'certificate\s+SHA-256\s+digest:\s*([0-9a-fA-F:]{64,95})', verified, re.IGNORECASE)]
        certs = sorted(set(value for value in certs if len(value) == 64))
        if len(certs) != 1:
            print(verified)
            raise RuntimeError('Missing verified signer certificate digest')
        samples.append({'variant': variant, 'apk': apk.name, 'apk_sha256': sha(apk.read_bytes()),
                        'certificate_sha256': certs[0], 'manifest_sha256': sha(binary_manifest),
                        'libraries': libraries, 'official_v2_signature_verified': True,
                        'expected_pixels': [dict(x=x, y=y, rgba=[0xd0 if number else 0x20, (x+y)&255,
                                                              0x20 if number else 0xd0, 255])
                                            for x, y in [(0, 0), (128, 96), (255, 191)]],
                        'native_activity': True, 'has_code': False, 'java_art_execution': False})
    # Parser-only version metadata controls. These stub providers are never
    # packaged into an APK or executed, and do not replace official NDK imports.
    parser_dir = out / 'parser-only'
    parser_dir.mkdir()
    provider_names = {
        'android': ['ANativeWindow_getWidth', 'ANativeWindow_getHeight', 'ANativeWindow_getFormat',
                    'ANativeWindow_lock', 'ANativeWindow_unlockAndPost', 'ANativeActivity_finish'],
        'log': ['__android_log_write']}
    for abi, target in [('x86_64', 'x86_64-linux-android26'), ('arm64-v8a', 'aarch64-linux-android26')]:
        directory = parser_dir / abi
        directory.mkdir()
        providers = []
        for provider, names in provider_names.items():
            source = directory / (provider + '.c')
            source.write_text('\n'.join('void ' + name + '(void) {}' for name in names) + '\n')
            version_map = directory / (provider + '.map')
            version_map.write_text('LIB' + provider.upper() + ' { global: ' + '; '.join(names) + '; local: *; };\n')
            library = directory / ('lib' + provider + '.so')
            run([compiler, '--target=' + target, '-shared', '-nostdlib', '-fPIC', source,
                 '-Wl,--hash-style=sysv', '-Wl,-soname,lib' + provider + '.so',
                 '-Wl,--version-script=' + str(version_map), '-o', library],
                'parser-provider-' + provider + '-' + abi)
            providers.append(library)
        arch_flags = ['-mno-red-zone'] if abi == 'x86_64' else ['-ffixed-x18']
        run([compiler, '--target=' + target, '--sysroot=' + str(ndk / 'sysroot'), '-shared', '-nostdlib',
             '-fPIC', '-O2', '-fno-stack-protector', '-fno-unwind-tables', '-fno-asynchronous-unwind-tables',
             *arch_flags, '-Wl,--hash-style=sysv', '-Wl,--pack-dyn-relocs=none', '-Wl,--no-undefined',
             '-Wl,-soname,libandrodos_sample.so', root / 'samples/native-activity/native_activity.c',
             *providers, '-o', out / ('parser-versioned-' + abi + '.so')], 'parser-versioned-' + abi)

        # Standard NativeActivity negative controls, never signed/approved APKs.
        negative_source = (root / 'samples/native-activity/native_activity.c').read_text()
        for label, before, after in [
            ('callback', '= window_created;', '= (void (*)(ANativeActivity*, ANativeWindow*))(uintptr_t)1;'),
            ('api-error', '__android_log_write(ANDROID_LOG_INFO,', '__android_log_write(999,')]:
            if negative_source.count(before) != 1:
                raise RuntimeError('Negative control source marker changed')
            source = directory / ('negative-' + label + '.c')
            source.write_text(negative_source.replace(before, after))
            run([compiler, '--target=' + target, '--sysroot=' + str(ndk / 'sysroot'), '-shared', '-nostdlib',
                 '-fPIC', '-O2', '-fno-stack-protector', '-fno-unwind-tables', '-fno-asynchronous-unwind-tables',
                 *arch_flags, '-Wl,--hash-style=sysv', '-Wl,--pack-dyn-relocs=none', '-Wl,--no-undefined',
                 '-Wl,-soname,libandrodos_sample.so', source, '-landroid', '-llog',
                 '-o', out / ('negative-' + label + '-' + abi + '.so')], 'negative-' + label + '-' + abi)

    generated = ['// Build-generated trust registry: only officially verified development fixtures.',
                 'namespace AndroDos.NativeApkDemo;', 'internal static class NativeApkTrust {',
                 ' internal static readonly System.Collections.Generic.IReadOnlyDictionary<string, TrustedApk> Entries =',
                 ' new System.Collections.Generic.Dictionary<string, TrustedApk>(System.StringComparer.OrdinalIgnoreCase) {']
    for sample in samples:
        libs = ', '.join(json.dumps(abi) + ':' + json.dumps(spec['sha256']) for abi, spec in sample['libraries'].items())
        # C# collection initializer syntax is deliberately generated, not loaded at runtime.
        entries = ', '.join('{ ' + json.dumps(abi) + ', ' + json.dumps(spec['sha256']) + ' }'
                            for abi, spec in sample['libraries'].items())
        generated.append(' { ' + json.dumps(sample['apk_sha256']) + ', new TrustedApk(' +
                         ', '.join(json.dumps(sample[key]) for key in
                                   ['apk_sha256', 'certificate_sha256', 'manifest_sha256', 'variant']) +
                         ', new System.Collections.Generic.Dictionary<string,string> { ' + entries + ' }) },')
    generated += [' };', '}']
    (out / 'NativeApkTrust.g.cs').write_text('\n'.join(generated) + '\n')
    record = {'kind': 'Officially built and signed native-only APK development fixtures',
              'package': 'com.androdos.nativefixture', 'activity': 'android.app.NativeActivity',
              'library_name': 'androdos_sample', 'samples': samples, 'steps': steps,
              'sdk_build_tools': str(tools), 'android_jar': str(android_jar), 'ndk': str(ndk),
              'uses_external_compatibility_engine': False, 'jni_supported': False, 'art_used': False}
    (out / 'native-apk-manifest.json').write_text(json.dumps(record, indent=2) + '\n')
    # Disposable signing material is not part of the distributable test artifact.
    keystore.unlink()
    print('NATIVE_APK_BUILD_JSON_BEGIN')
    print(json.dumps(record, separators=(',', ':')))
    print('NATIVE_APK_BUILD_JSON_END')


if __name__ == '__main__':
    main()
