# SPDX-License-Identifier: Apache-2.0
"""Build Android's org.apache.http.legacy library (external/apache-http).

Android adds this shared library to apps for API 27 and older and to apps whose
manifest names it (<uses-library>); art/framework/SPLIT-APK.md. The original
sources, pinned by apache-http-inputs.lock.json, are compiled unchanged against
the source-built boot jars and the audited Framework class jar, and converted
by the pinned D8. The jar is not on the boot class path: the engine stages it
at /system/framework and the app's class loader gets it as a device's does.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
NAME = 'org.apache.http.legacy.jar'
REQUIRED = ('Lorg/apache/http/impl/client/DefaultHttpClient;', 'Lorg/apache/http/client/methods/HttpGet;',
            'Landroid/net/http/AndroidHttpClient;', 'Lorg/apache/commons/logging/LogFactory;')


def require(ok, message):
    if not ok:
        raise ValueError(message)


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def read(path):
    return json.loads(Path(path).read_text())


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--sources', required=True, help='framework-native-sources.py --profile apachehttp output')
    p.add_argument('--framework', required=True, help='framework-dex-build.py output')
    p.add_argument('--java-build', required=True, help='source-built boot class jars')
    p.add_argument('--java', required=True, help='JDK java executable (javac is taken from the same bin directory)')
    p.add_argument('--output', required=True)
    a = p.parse_args()
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    report = {'status': 'blocked', 'java_executed': False, 'commands': []}

    def save():
        (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')

    def run(cmd, label):
        result = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
        (out / (label + '.log')).write_text(result.stdout + result.stderr)
        report['commands'].append({'command': cmd, 'exit': result.returncode})
        save()
        require(result.returncode == 0, label + ' failed; see its log: ' + (result.stdout + result.stderr)[-2000:])
    save()
    try:
        spec = importlib.util.spec_from_file_location('original_java_build', ROOT / 'scripts/art-vm-java.py')
        helpers = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(helpers)
        sources = Path(a.sources).resolve()
        lock = ROOT / 'art/framework/apache-http-inputs.lock.json'
        verified = read(sources / 'report.json')
        require(verified['verified'] and verified['lock_sha256'] == sha(lock), 'Verified original apache-http sources required')
        for row in read(sources / 'source-manifest.json'):
            require(sha(sources / row['file']) == row['sha256'], 'Changed original source: ' + row['file'])
        tree = sources / 'source/external/apache-http'
        # Android.bp: org.apache.http.legacy is src/**/*.java and android/src/**/*.java.
        blueprint = (tree / 'Android.bp').read_text()
        require('name: "org.apache.http.legacy",\n    srcs: [\n        ":org.apache.http.legacy.sources",\n        ":org.apache.http.legacy.android.sources",\n    ],' in blueprint
                and 'srcs: ["src/**/*.java"]' in blueprint and 'srcs: ["android/src/**/*.java"]' in blueprint, 'Original library selection changed')
        java = sorted((tree / 'src').rglob('*.java')) + sorted((tree / 'android/src').rglob('*.java'))
        framework = Path(a.framework).resolve()
        manifest = read(framework / 'report.json')
        require(manifest['status'] == 'built' and manifest['framework_dex_built'] and not manifest['runtime_test_runner'], 'Audited Framework conversion required')
        class_jar = framework / 'framework.classes.jar'
        require(sha(class_jar) == manifest['class_jar_sha256'], 'Changed Framework class jar')
        java_build = Path(a.java_build).resolve()
        boot = read(java_build / 'java-build-report.json')
        require(boot['status'] == 'passed' and not boot['runtime_api_stubs'], 'Source-built boot jars required')
        libraries = []
        for row in boot['libraries']:
            jar = java_build / (row['name'] + '.classes.jar')
            require(jar.is_file() and sha(jar) == row['class_jar_sha256'], 'Changed original boot class jar')
            libraries.append(jar)
        libraries.append(class_jar)
        report.update(lock_sha256=sha(lock), builder_sha256=sha(Path(__file__)), java_files=len(java), framework_build_report_sha256=sha(framework / 'report.json'))
        classes = out / 'classes'
        classes.mkdir()
        run([str(Path(a.java).absolute().parent / 'javac'), '-source', '8', '-target', '8', '-encoding', 'UTF-8', '-nowarn', '-implicit:none',
             '-bootclasspath', ':'.join(map(str, libraries)), '-d', str(classes)] + [str(f) for f in java], 'javac')
        compiled = sorted(classes.rglob('*.class'))
        class_out = out / 'org.apache.http.legacy.classes.jar'
        helpers.deterministic_jar(class_out, [(c.relative_to(classes).as_posix(), c.read_bytes()) for c in compiled])
        d8 = next(r for r in read(ROOT / 'art/vm/java-inputs.lock.json')['files'] if r['id'] == 'd8')
        d8_path = java_build / 'tools' / d8['filename']
        require(d8_path.stat().st_size == d8['bytes'] and sha(d8_path) == d8['sha256'], 'Changed original D8 compiler')
        dex = out / 'dex'
        dex.mkdir()
        cmd = [str(Path(a.java).absolute()), '-Xmx2g', '-cp', str(d8_path), 'com.android.tools.r8.D8', '--release', '--min-api', '31']
        for jar in libraries:
            cmd += ['--lib', str(jar)]
        run(cmd + ['--output', str(dex), str(class_out)], 'd8')
        files = sorted(dex.glob('*.dex'))
        require([f.name for f in files] == ['classes.dex'], 'Unexpected DEX layout')
        data = files[0].read_bytes()
        descriptors = set(helpers.dex_classes(data))
        require(descriptors == {'L' + c.relative_to(classes).as_posix()[:-len('.class')] + ';' for c in compiled}, 'DEX classes differ from the compiled ones')
        require(all(name in descriptors for name in REQUIRED), 'A class of the library is missing')
        runtime = out / 'runtime'
        runtime.mkdir()
        jar = runtime / NAME
        helpers.deterministic_jar(jar, [('classes.dex', data)])
        report.update(status='built', classes=len(descriptors), output={'file': 'runtime/' + NAME, 'bytes': jar.stat().st_size, 'sha256': sha(jar)})
    except BaseException as e:
        report['error'] = str(e)
        raise
    finally:
        save()
    print(json.dumps({'status': report['status'], 'classes': report['classes'], 'output': report['output']}))


if __name__ == '__main__':
    main()
