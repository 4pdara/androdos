#!/usr/bin/env python3
"""Build the A6 compiled-code fixture jar (samples/art-compiled) with the pinned D8.

javac compiles the fixture for Java 8; the D8 that built the boot jars (pinned and
hash-checked by art-vm-java.py) converts it to classes.dex inside a jar. dex2oat.exe
compiles the jar on Windows; the engine runs it (scripts/art-compiler-windows-tests.py).
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import zipfile

REPO = Path(__file__).resolve().parents[1]
SOURCE = REPO / 'samples/art-compiled/CompiledFixture.java'


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--java-build', required=True, help='art-vm-java.py output (pinned D8)')
    parser.add_argument('--output', required=True)
    parser.add_argument('--javac', default='javac')
    parser.add_argument('--java', default='java')
    args = parser.parse_args()
    java_build = Path(args.java_build).resolve()
    out = Path(args.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    report = json.loads((java_build / 'java-build-report.json').read_text())
    d8 = java_build / 'tools/r8.jar'
    if digest(d8) != report['tools']['d8']['sha256']:
        raise ValueError('D8 differs from the pinned tool of the boot-jar build')
    classes = out / 'classes'
    classes.mkdir()
    (out / 'dex').mkdir()
    logs = {}
    for label in ('javac', 'd8'):
        # D8's inputs are the class files javac has just written.
        command = ([args.javac, '--release', '8', '-d', str(classes), str(SOURCE)] if label == 'javac' else
                   [args.java, '-cp', str(d8), 'com.android.tools.r8.D8', '--release', '--min-api', '31',
                    '--output', str(out / 'dex'), *sorted(str(path) for path in classes.rglob('*.class'))])
        completed = subprocess.run(command, capture_output=True, text=True, timeout=300)
        (out / (label + '.log')).write_text(completed.stdout + completed.stderr)
        logs[label] = {'command': command, 'exit': completed.returncode}
        if completed.returncode:
            raise RuntimeError(label + ' failed: ' + completed.stderr[-4000:])
    # A deterministic jar around D8's classes.dex (fixed timestamp, stored).
    with zipfile.ZipFile(out / 'compiled-fixture.jar', 'w', zipfile.ZIP_STORED) as jar:
        info = zipfile.ZipInfo('classes.dex', date_time=(2026, 1, 1, 0, 0, 0))
        jar.writestr(info, (out / 'dex/classes.dex').read_bytes())
    with zipfile.ZipFile(out / 'compiled-fixture.jar') as jar:
        names = jar.namelist()
        if names != ['classes.dex']:
            raise ValueError('Unexpected fixture jar contents: ' + ', '.join(names))
        dex = jar.read('classes.dex')
    manifest = {'kind': 'A6 compiled-code fixture (javac + pinned D8); executed by the Windows engine',
                'source': {'file': 'samples/art-compiled/CompiledFixture.java', 'sha256': digest(SOURCE)},
                'd8_sha256': digest(d8), 'commands': logs,
                'jar': {'file': 'compiled-fixture.jar', 'bytes': (out / 'compiled-fixture.jar').stat().st_size,
                        'sha256': digest(out / 'compiled-fixture.jar')},
                'classes_dex_sha256': hashlib.sha256(dex).hexdigest()}
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(json.dumps(manifest['jar']))


if __name__ == '__main__':
    main()
