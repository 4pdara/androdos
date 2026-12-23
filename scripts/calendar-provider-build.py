# SPDX-License-Identifier: Apache-2.0
"""Build Android's calendar provider (packages/providers/CalendarProvider) for the app's own process.

A calendar app reads and writes its events through it (art/framework/CALENDAR-HOST.md).
The original sources, pinned by calendar-inputs.lock.json, and AndroDos' small host class in
art/framework/calendar/java are compiled against the source-built boot jars and the audited
Framework class jar, and converted by the pinned D8. Left out: the provider's debug screens and
its upgrade receiver. Two lines are changed: a refused event is not written into the log.
The jar is not on the boot class path: the engine stages it at /system/framework, and
HostCalendar gives it a class loader of its own.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
NAME = 'CalendarProvider.jar'
REQUIRED = ('Lcom/android/providers/calendar/CalendarProvider2;', 'Lcom/android/providers/calendar/HostedCalendarProvider;',
            'Lcom/android/calendarcommon2/RecurrenceProcessor;', 'Lcom/android/common/content/SyncStateContentProviderHelper;')
OWN = ROOT / 'art/framework/calendar/java'
# Debug screens with resources, which this jar has none of, and the receiver of a device's own update.
LEFT_OUT = {'CalendarDebug.java', 'CalendarDebugActivity.java', 'CalendarDebugReceiver.java', 'CalendarUpgradeReceiver.java'}
# The original's two places that write what is in an event into the log, whatever the log's level.
LOG_LINES = {'Log.w(TAG, "Values: " + values);': 'dumpEventNoPII(values);',
             'Log.i(TAG, bob.toString());': 'Log.i(TAG, "An event is not complete: " + values.keySet());'}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def read(path):
    return json.loads(Path(path).read_text())


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--sources', required=True, help='framework-native-sources.py --profile calendar output')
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
        lock = ROOT / 'art/framework/calendar-inputs.lock.json'
        verified = read(sources / 'report.json')
        require(verified['verified'] and verified['lock_sha256'] == sha(lock), 'Verified original calendar provider sources required')
        for row in read(sources / 'source-manifest.json'):
            require(sha(sources / row['file']) == row['sha256'], 'Changed original source: ' + row['file'])
        provider = sources / 'source/packages/providers/CalendarProvider'
        blueprint = (provider / 'Android.bp').read_text()
        require('"guava",\n        "android-common",\n        "calendar-common",\n        "calendarprovider_flags_java_lib",' in blueprint
                and '"src/**/*.java"' in blueprint, 'Original provider selection changed')
        java = []
        for file in sorted((provider / 'src').rglob('*.java')):
            if file.name in LEFT_OUT:
                continue
            if file.name == 'CalendarProvider2.java':
                text = file.read_text(encoding='utf-8')
                for line, instead in LOG_LINES.items():
                    require(text.count(line) == 1, 'A line that logs an event changed: ' + line)
                    text = text.replace(line, instead)
                file = out / 'changed/com/android/providers/calendar/CalendarProvider2.java'
                file.parent.mkdir(parents=True)
                file.write_text(text, encoding='utf-8')
            java.append(file)
        java += sorted((sources / 'source/frameworks/opt/calendar/src').rglob('*.java')) + sorted((sources / 'source/frameworks/ex').rglob('*.java'))
        own = sorted(OWN.rglob('*.java'))
        java += own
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
        report.update(lock_sha256=sha(lock), builder_sha256=sha(Path(__file__)), java_files=len(java),
                      own_sources=[{'file': f.relative_to(ROOT).as_posix(), 'sha256': sha(f)} for f in own], framework_build_report_sha256=sha(framework / 'report.json'))
        classes = out / 'classes'
        classes.mkdir()
        run([str(Path(a.java).absolute().parent / 'javac'), '-source', '8', '-target', '8', '-encoding', 'UTF-8', '-nowarn', '-implicit:none',
             '-bootclasspath', ':'.join(map(str, libraries)), '-d', str(classes)] + [str(f) for f in java], 'javac')
        # Only a mark in the sources (its retention): Guava itself is not used.
        (classes / 'com/google/common/annotations/VisibleForTesting.class').unlink()
        compiled = sorted(classes.rglob('*.class'))
        class_out = out / 'CalendarProvider.classes.jar'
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
        expected = {'L' + c.relative_to(classes).as_posix()[:-len('.class')] + ';' for c in compiled}
        # The provider's lambdas: D8 makes a class beside the one that has them.
        added = [d for d in descriptors - expected if not ('$$ExternalSynthetic' in d and d.split('$$ExternalSynthetic')[0] + ';' in expected)]
        require(expected <= descriptors and not added, 'DEX classes differ from the compiled ones: ' + repr(added[:5]))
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
