"""Build the AndroDos host services jar (A1, art/framework/ACTIVITY-HOST.md).

Compiles art/framework/host/java against the source-built boot class jars and
the audited Framework class jar, converts it with the pinned D8, and writes
runtime/androdos-host.jar. Every DEX class must be in com.androdos.host; the
jar may not define or override any core or Framework class. Build evidence
only: execution is qualified on Windows by framework-windows-tests.py.
"""
from __future__ import annotations
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SOURCES = ROOT / 'art/framework/host/java'
PACKAGE = 'com/androdos/host/'


def require(ok, message):
    if not ok:
        raise ValueError(message)


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def read(path):
    return json.loads(Path(path).read_text())


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--framework', required=True, help='framework-dex-build.py output')
    p.add_argument('--java-build', required=True, help='source-built boot class jars')
    p.add_argument('--java', required=True, help='JDK java executable (javac is taken from the same bin directory)')
    p.add_argument('--output', required=True)
    a = p.parse_args()
    out = Path(a.output).resolve(); out.mkdir(parents=True, exist_ok=False)
    report = {'status': 'blocked', 'host_jar_built': False, 'activity_created': False, 'ui_verified': False, 'commands': []}
    def save(): (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    save()
    try:
        spec = importlib.util.spec_from_file_location('original_java_build', ROOT / 'scripts/art-vm-java.py')
        helpers = importlib.util.module_from_spec(spec); spec.loader.exec_module(helpers)
        framework = Path(a.framework).resolve(); manifest = read(framework / 'report.json')
        require(manifest['status'] == 'built' and manifest['framework_dex_built'] and not manifest['runtime_test_runner'],
                'Audited Framework conversion required')
        class_jar = framework / 'framework.classes.jar'
        require(sha(class_jar) == manifest['class_jar_sha256'], 'Changed Framework class jar')
        java_build = Path(a.java_build).resolve(); boot = read(java_build / 'java-build-report.json')
        require(boot['status'] == 'passed' and not boot['runtime_api_stubs'], 'Source-built boot jars required')
        library_jars = []
        for row in boot['libraries']:
            jar = java_build / (row['name'] + '.classes.jar')
            require(jar.is_file() and sha(jar) == row['class_jar_sha256'], 'Changed original boot class jar')
            library_jars.append(jar)
        sources = sorted(SOURCES.rglob('*.java'))
        require(sources and all(s.relative_to(SOURCES).as_posix().startswith(PACKAGE) for s in sources),
                'Host sources must be in com.androdos.host')
        report.update(framework_build_report_sha256=sha(framework / 'report.json'), builder_sha256=sha(Path(__file__)),
                      sources=[{'file': s.relative_to(ROOT).as_posix(), 'sha256': sha(s)} for s in sources])
        javac = Path(a.java).absolute().parent / 'javac'
        classes = out / 'classes'; classes.mkdir()
        # Java 8 language level: javac accepts -bootclasspath only for release 8,
        # which keeps the JDK's own platform classes out of the compilation.
        classpath = ':'.join(str(j) for j in library_jars + [class_jar])
        cmd = [str(javac), '-source', '8', '-target', '8', '-encoding', 'UTF-8', '-Xlint:all,-options,-classfile',
               '-implicit:none', '-bootclasspath', classpath, '-d', str(classes)] + [str(s) for s in sources]
        result = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
        (out / 'javac.log').write_text(result.stdout + result.stderr)
        report['commands'].append({'command': cmd, 'exit': result.returncode}); save()
        require(result.returncode == 0, 'Host services javac failed; see javac.log')
        compiled = sorted(classes.rglob('*.class'))
        require(compiled and all(c.relative_to(classes).as_posix().startswith(PACKAGE) for c in compiled),
                'Host compilation produced classes outside com.androdos.host')
        host_classes = out / 'androdos-host.classes.jar'
        helpers.deterministic_jar(host_classes, [(c.relative_to(classes).as_posix(), c.read_bytes()) for c in compiled])
        tools = read(ROOT / 'art/vm/java-inputs.lock.json'); d8 = next(r for r in tools['files'] if r['id'] == 'd8')
        d8_path = java_build / 'tools' / d8['filename']
        require(d8_path.stat().st_size == d8['bytes'] and sha(d8_path) == d8['sha256'], 'Changed original D8 compiler')
        dex = out / 'dex'; dex.mkdir()
        cmd = [str(Path(a.java).absolute()), '-Xmx2g', '-cp', str(d8_path), 'com.android.tools.r8.D8',
               '--release', '--min-api', '31']
        for jar in library_jars + [class_jar]:
            cmd += ['--lib', str(jar)]
        cmd += ['--output', str(dex), str(host_classes)]
        result = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
        (out / 'd8.log').write_text(result.stdout + result.stderr)
        report['commands'].append({'command': cmd, 'exit': result.returncode}); save()
        require(result.returncode == 0, 'Host services D8 conversion failed; see d8.log')
        files = sorted(dex.glob('*.dex'))
        require([f.name for f in files] == ['classes.dex'], 'Unexpected host DEX layout')
        data = files[0].read_bytes(); descriptors = helpers.dex_classes(data)
        expected = {'L' + c.relative_to(classes).as_posix()[:-len('.class')] + ';' for c in compiled}
        require(set(descriptors) == expected, 'Host DEX classes differ from compiled classes')
        runtime = out / 'runtime'; runtime.mkdir()
        jar = runtime / 'androdos-host.jar'; helpers.deterministic_jar(jar, [('classes.dex', data)])
        report.update(status='built', host_jar_built=True, classes=sorted(descriptors),
                      classes_jar_sha256=sha(host_classes), dex_sha256=hashlib.sha256(data).hexdigest(),
                      output={'file': 'runtime/androdos-host.jar', 'bytes': jar.stat().st_size, 'sha256': sha(jar)})
    except BaseException as e:
        report['error'] = str(e); raise
    finally:
        save()


if __name__ == '__main__':
    main()
