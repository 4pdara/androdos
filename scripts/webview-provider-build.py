"""Build the AndroDos WebView provider package com.androdos.webview
(art/framework/WEBVIEW-HOST.md): the APK the host webviewupdate service names
and the original WebViewFactory loads into apps.

Its Java (art/framework/webview/provider/java) is compiled against the
source-built boot class jars and the audited Framework class jar (it
implements the Framework's WebViewFactoryProvider and WebViewProvider, system
APIs), converted with the pinned D8, and packaged with its manifest (meta-data
com.android.webview.WebViewLibrary) and its resources built as a shared
library (aapt2 --shared-lib, as Android's WebView is, so the original
WebViewFactory can add them to an app's AssetManager), then signed with
APK Signature Scheme v2 and verified with the official apksigner. Every DEX
class must be in the provider's own packages. Build evidence only: execution
is qualified on Windows (scripts/webview-windows-tests.py).
"""
import argparse
import atexit
import hashlib
import importlib.util
import json
import os
import re
import subprocess
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'art/framework/webview/provider'
# org/chromium/support_lib_glue: the class AndroidX WebKit loads from the provider (SupportLib.java).
PACKAGES = ('com/androdos/webview/', 'com/android/webview/chromium/', 'org/chromium/support_lib_glue/')


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def require(ok, message):
    if not ok:
        raise ValueError(message)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--framework', required=True, help='framework-dex-build.py output')
    p.add_argument('--java-build', required=True, help='source-built boot class jars')
    p.add_argument('--java', required=True, help='JDK java executable (javac from the same directory)')
    p.add_argument('--output', required=True)
    a = p.parse_args()
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    report = {'built': False, 'package': 'com.androdos.webview', 'commands': []}

    def save():
        (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')

    def run(command, label):
        command = list(map(str, command))
        result = subprocess.run(command, capture_output=True, text=True, timeout=600)
        (out / (label + '.log')).write_text(result.stdout + result.stderr)
        report['commands'].append({'command': command, 'exit': result.returncode})
        save()
        require(result.returncode == 0, label + ' failed: ' + (result.stdout + result.stderr)[-4000:])
        return result.stdout + result.stderr

    save()
    spec = importlib.util.spec_from_file_location('original_java_build', ROOT / 'scripts/art-vm-java.py')
    helpers = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(helpers)
    framework = Path(a.framework).resolve()
    manifest = json.loads((framework / 'report.json').read_text())
    require(manifest['status'] == 'built' and manifest['framework_dex_built'] and not manifest['runtime_test_runner'], 'Audited Framework conversion required')
    class_jar = framework / 'framework.classes.jar'
    require(sha(class_jar) == manifest['class_jar_sha256'], 'Changed Framework class jar')
    java_build = Path(a.java_build).resolve()
    boot = json.loads((java_build / 'java-build-report.json').read_text())
    require(boot['status'] == 'passed' and not boot['runtime_api_stubs'], 'Source-built boot jars required')
    library_jars = []
    for row in boot['libraries']:
        jar = java_build / (row['name'] + '.classes.jar')
        require(jar.is_file() and sha(jar) == row['class_jar_sha256'], 'Changed original boot class jar')
        library_jars.append(jar)
    sdk = Path(os.environ.get('ANDROID_HOME', '/usr/local/lib/android/sdk'))
    tools = sorted((sdk / 'build-tools').glob('*/aapt2'))
    require(tools, 'Official Android build tools required')
    tools = tools[-1].parent
    android = sdk / 'platforms/android-35/android.jar'
    require(android.is_file(), 'Official Android 35 compile-time API required (aapt2 -I)')
    sources = sorted((SOURCE / 'java').rglob('*.java'))
    resources = sorted((SOURCE / 'res').rglob('*'))
    report.update(framework_build_report_sha256=sha(framework / 'report.json'), builder_sha256=sha(Path(__file__)),
                  sources=[{'file': f.relative_to(ROOT).as_posix(), 'sha256': sha(f)} for f in sources + [SOURCE / 'AndroidManifest.xml'] + [r for r in resources if r.is_file()]],
                  versions={'aapt2': run([tools / 'aapt2', 'version'], 'version-aapt2').strip(), 'apksigner': run([tools / 'apksigner', 'version'], 'version-apksigner').strip()})
    compiled = out / 'compiled-res.zip'
    generated = out / 'generated'
    generated.mkdir()
    unsigned = out / 'unsigned.apk'
    run([tools / 'aapt2', 'compile', '--dir', SOURCE / 'res', '-o', compiled], 'compile-resources')
    # A shared library's resource table (package id assigned when an app's
    # AssetManager adds it), as Android's WebView APK has.
    run([tools / 'aapt2', 'link', '-I', android, '--manifest', SOURCE / 'AndroidManifest.xml', '--shared-lib',
         '--min-sdk-version', '26', '--target-sdk-version', '35', '--java', generated, '-o', unsigned, compiled], 'link-resources')
    javac = Path(a.java).absolute().parent / 'javac'
    classes = out / 'classes'
    classes.mkdir()
    classpath = ':'.join(str(j) for j in library_jars + [class_jar])
    run([javac, '-source', '8', '-target', '8', '-encoding', 'UTF-8', '-Xlint:all,-options,-classfile,-deprecation', '-implicit:none',
         '-bootclasspath', classpath, '-d', classes] + sources + sorted(generated.rglob('*.java')), 'javac')
    compiled_classes = sorted(classes.rglob('*.class'))
    require(compiled_classes and all(c.relative_to(classes).as_posix().startswith(PACKAGES) for c in compiled_classes),
            'Provider classes outside its own packages')
    jar = out / 'provider.classes.jar'
    helpers.deterministic_jar(jar, [(c.relative_to(classes).as_posix(), c.read_bytes()) for c in compiled_classes])
    tools_lock = json.loads((ROOT / 'art/vm/java-inputs.lock.json').read_text())
    d8 = next(r for r in tools_lock['files'] if r['id'] == 'd8')
    d8_path = java_build / 'tools' / d8['filename']
    require(d8_path.stat().st_size == d8['bytes'] and sha(d8_path) == d8['sha256'], 'Changed original D8 compiler')
    dex = out / 'dex'
    dex.mkdir()
    command = [Path(a.java).absolute(), '-Xmx2g', '-cp', d8_path, 'com.android.tools.r8.D8', '--release', '--min-api', '31']
    for library in library_jars + [class_jar]:
        command += ['--lib', library]
    run(command + ['--output', dex, jar], 'd8')
    require([f.name for f in dex.glob('*.dex')] == ['classes.dex'], 'Unexpected provider DEX layout')
    data = (dex / 'classes.dex').read_bytes()
    descriptors = helpers.dex_classes(data)
    require(all(d[1:].startswith(PACKAGES) for d in descriptors), 'DEX classes outside the provider packages')
    require('Lcom/android/webview/chromium/WebViewChromiumFactoryProviderForT;' in descriptors, 'Missing the factory class WebViewFactory loads')
    with zipfile.ZipFile(unsigned, 'a', zipfile.ZIP_DEFLATED) as archive:
        archive.writestr('classes.dex', data)
    with zipfile.ZipFile(unsigned) as archive:
        require(all(n in archive.namelist() for n in ['AndroidManifest.xml', 'classes.dex', 'resources.arsc']), 'Incomplete provider APK')
    aligned = out / 'aligned.apk'
    run([tools / 'zipalign', '-f', '-p', '4', unsigned, aligned], 'zipalign')
    key = out / 'temporary-provider-key.p12'
    atexit.register(key.unlink, missing_ok=True)
    run(['keytool', '-genkeypair', '-keystore', key, '-storetype', 'PKCS12', '-alias', 'provider', '-storepass', 'androdos-provider-build',
         '-keypass', 'androdos-provider-build', '-keyalg', 'RSA', '-keysize', '2048', '-validity', '3650',
         '-dname', 'CN=AndroDos WebView Provider Build'], 'keytool')
    runtime = out / 'runtime/system/app/AndroDosWebView'
    runtime.mkdir(parents=True)
    apk = runtime / 'AndroDosWebView.apk'
    run([tools / 'apksigner', 'sign', '--ks', key, '--ks-key-alias', 'provider', '--ks-pass', 'pass:androdos-provider-build',
         '--key-pass', 'pass:androdos-provider-build', '--v1-signing-enabled', 'false', '--v2-signing-enabled', 'true',
         '--v3-signing-enabled', 'false', '--v4-signing-enabled', 'false', '--out', apk, aligned], 'sign')
    key.unlink()
    verification = run([tools / 'apksigner', 'verify', '--verbose', '--print-certs', apk], 'verify')
    require('Verified using v2 scheme (APK Signature Scheme v2): true' in verification, 'Official APK v2 verification required')
    certs = {v.replace(':', '').lower() for v in re.findall(r'certificate\s+SHA-256\s+digest:\s*([0-9a-fA-F:]{64,95})', verification, re.I)}
    require(len(certs) == 1, 'Unambiguous provider signer required')
    badging = run([tools / 'aapt2', 'dump', 'xmltree', '--file', 'AndroidManifest.xml', apk], 'manifest')
    require('com.android.webview.WebViewLibrary' in badging and 'AndroDosWebView2.dll' in badging, 'Provider meta-data missing')
    for temporary in [unsigned, aligned, compiled]:
        temporary.unlink()
    report.update(built=True, official_apk_v2_verified=True, certificate_sha256=next(iter(certs)), classes=sorted(descriptors),
                  dex_sha256=hashlib.sha256(data).hexdigest(),
                  output={'file': 'runtime/system/app/AndroDosWebView/AndroDosWebView.apk', 'bytes': apk.stat().st_size, 'sha256': sha(apk)})
    save()
    print(json.dumps(report['output']))


if __name__ == '__main__':
    main()
