"""Build unmodified upstream xsdc and generate the actual APEX C++ parser."""
from pathlib import Path, PurePosixPath
import argparse
import base64
import concurrent.futures
import hashlib
import json
import shutil
import subprocess
import time
import urllib.request


def verify(data, spec):
    blob = b'blob ' + str(len(data)).encode('ascii') + b'\0' + data
    if len(data) != spec['bytes'] or hashlib.sha1(blob).hexdigest() != spec['git_blob_sha1']:
        raise ValueError('Upstream content mismatch: ' + spec['path'])
    if 'sha256' in spec and hashlib.sha256(data).hexdigest() != spec['sha256']:
        raise ValueError('Upstream SHA-256 mismatch: ' + spec['path'])


def fetch(item):
    group, spec, snapshot = item
    relative = PurePosixPath(spec['path'])
    if relative.is_absolute() or '..' in relative.parts or '\\' in spec['path']:
        raise ValueError('Invalid locked path: ' + spec['path'])
    dest = snapshot / 'source' / group['destination'] / relative
    if dest.is_file():
        data = dest.read_bytes()
        verify(data, spec)
    else:
        url = group['base_url'] + spec['path']
        if group['format'] == 'gitiles-base64':
            url += '?format=TEXT'
        for attempt in range(3):
            try:
                with urllib.request.urlopen(url, timeout=45) as response:
                    data = response.read(4 * 1024 * 1024 + 1)
                if len(data) > 4 * 1024 * 1024:
                    raise ValueError('Input too large: ' + url)
                if group['format'] == 'gitiles-base64':
                    data = base64.b64decode(b''.join(data.split()), validate=True)
                verify(data, spec)
                break
            except OSError:
                if attempt == 2:
                    raise
                time.sleep(attempt + 1)
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)
    return {'file': dest.relative_to(snapshot).as_posix(), 'bytes': len(data),
            'sha256': hashlib.sha256(data).hexdigest(), 'git_blob_sha1': spec['git_blob_sha1'],
            'project': group['project'], 'commit': group['commit']}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--snapshot', required=True)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    snapshot = Path(args.snapshot).resolve()
    out = snapshot / 'generated-apex'
    out.mkdir(parents=True, exist_ok=True)
    # A clean output directory is required: a stale header must never pass a failed generator.
    generated = out / 'cpp'
    if generated.exists():
        raise ValueError('APEX output already exists; use a fresh source snapshot')
    lock = json.loads((root / 'art/apex-inputs.lock.json').read_text(encoding='utf-8'))
    steps = []
    report = {'kind': 'Original xsdc APEX parser generation', 'inputs_lock': lock,
              'steps': steps, 'files': [], 'inputs_verified': False,
              'art_built': False, 'java_executed': False, 'apk_executed': False,
              'status': 'blocked'}

    def run(command, name):
        result = subprocess.run(command, capture_output=True, text=True, timeout=120,
                                encoding='utf-8', errors='replace')
        (out / (name + '.log')).write_text(result.stdout + result.stderr, encoding='utf-8')
        steps.append({'command': command, 'exit': result.returncode, 'log': name + '.log'})
        result.check_returncode()
        return result.stdout + result.stderr

    try:
        with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
            inputs = list(pool.map(fetch, [(group, spec, snapshot) for group in lock['inputs']
                                          for spec in group['files']]))
        report['inputs'] = inputs
        report['inputs_verified'] = True
        java, javac = shutil.which('java'), shutil.which('javac')
        if not java or not javac:
            raise RuntimeError('A real JDK with java and javac is required to build upstream xsdc')
        report['java_version'] = run([java, '-version'], 'java-version')
        report['javac_version'] = run([javac, '-version'], 'javac-version')
        classes = out / 'classes'
        classes.mkdir(exist_ok=True)
        java_files = [snapshot / spec['file'] for spec in inputs if spec['file'].endswith('.java')]
        argfile = out / 'javac-sources.txt'
        argfile.write_text('\n'.join('"' + str(f).replace('\\', '/') + '"' for f in java_files) + '\n', encoding='utf-8')
        run([javac, '--release', '8', '-encoding', 'UTF-8', '-d', str(classes), '@' + str(argfile)], 'xsdc-javac')
        schema = snapshot / 'source/system/apex/apexd/ApexInfoList.xsd'
        # Match apex-info-list-tinyxml's package, writer, tinyxml and root in upstream Android.bp.
        run([java, '-cp', str(classes), 'com.android.xsdc.Main', str(schema),
             '-p', 'com.android.apex', '-o', str(generated), '-c', '-w', '-t',
             '-r', 'apex-info-list'], 'xsdc-generate')
        expected = ['include/com_android_apex.h', 'include/com_android_apex_enums.h',
                    'com_android_apex.cpp', 'com_android_apex_enums.cpp']
        for name in expected:
            file = generated / name
            if not file.is_file() or file.stat().st_size == 0:
                raise ValueError('Original xsdc did not produce ' + name)
        report['files'] = [{'file': f.relative_to(snapshot).as_posix(), 'bytes': f.stat().st_size,
                            'sha256': hashlib.sha256(f.read_bytes()).hexdigest()}
                           for f in sorted(generated.rglob('*')) if f.is_file()]
        # Include original generator support headers in the snapshot's verified source inventory.
        manifest_path = snapshot / 'source-manifest.json'
        manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
        by_path = {spec['file']: spec for spec in manifest}
        for spec in inputs:
            if spec['file'] in by_path and by_path[spec['file']]['sha256'] != spec['sha256']:
                raise ValueError('Conflicting source inventory: ' + spec['file'])
            by_path[spec['file']] = spec
        manifest_path.write_text(json.dumps(sorted(by_path.values(), key=lambda s: s['file']), indent=2) + '\n', encoding='utf-8')
        snapshot_report_path = snapshot / 'snapshot-report.json'
        snapshot_report = json.loads(snapshot_report_path.read_text(encoding='utf-8'))
        snapshot_report['files_before_apex_inputs'] = len(manifest)
        snapshot_report['files'] = len(by_path)
        snapshot_report['bytes'] = sum(spec['bytes'] for spec in by_path.values())
        snapshot_report['apex_supplemental_files_verified'] = len(inputs)
        snapshot_report_path.write_text(json.dumps(snapshot_report, indent=2) + '\n', encoding='utf-8')
        report['status'] = 'generated-not-runtime'
    except Exception as error:
        report['error'] = str(error)
        raise
    finally:
        (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
        print('ART_APEX_GENERATION_JSON_BEGIN')
        print(json.dumps(report, separators=(',', ':')))
        print('ART_APEX_GENERATION_JSON_END')


if __name__ == '__main__':
    main()
