"""Pass the actual linked Android library to AndroDos.Engine on Windows, without loading it."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument('--engine', required=True)
parser.add_argument('--linked', required=True)
parser.add_argument('--arch', choices=['x64', 'arm64'], required=True)
parser.add_argument('--output', required=True)
args = parser.parse_args()
out = Path(args.output)
out.mkdir(parents=True, exist_ok=True)
linked = Path(args.linked)
origin = json.loads((linked / 'report.json').read_text(encoding='utf-8'))
report = {'kind': 'AndroDos Windows parser integration with original linked ART dependency',
          'workflow_commit': os.environ.get('GITHUB_SHA'), 'arch': args.arch,
          'library_workflow_commit': origin['workflow_commit'],
          'loaded': False, 'executed': False, 'java_executed': False, 'apk_executed': False,
          'status': 'blocked', 'scope': 'Existing inspect-elf command: ELF structure validation only'}
try:
    if origin['profile'] != 'android-palette' or origin['arch'] != args.arch:
        raise ValueError('Linked artifact profile or architecture mismatch')
    if origin['workflow_commit'] != os.environ.get('GITHUB_SHA'):
        raise ValueError('Library and engine must use the same workflow commit')
    if origin['status'] != 'android-palette-linked-not-executed':
        raise ValueError('The source library did not pass strict linking')
    spec = next(lib for lib in origin['libraries'] if lib['soname'] == ['libartpalette.so'])
    file = linked / spec['file']
    data = file.read_bytes()
    if len(data) != spec['bytes'] or hashlib.sha256(data).hexdigest() != spec['sha256']:
        raise ValueError('Linked binary content mismatch')
    result = subprocess.run([str(Path(args.engine).resolve()), 'inspect-elf', str(file.resolve())],
                            capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=30)
    report['command_exit'] = result.returncode
    report['stdout'], report['stderr'] = result.stdout, result.stderr
    if result.returncode:
        raise RuntimeError('AndroDos.Engine rejected the linked ELF')
    parsed = json.loads(result.stdout)
    if parsed.get('executed') is not False or parsed.get('elf64') is not True:
        raise ValueError('Unexpected inspect-elf response')
    expected_machine = 62 if args.arch == 'x64' else 183
    if parsed.get('machine') != expected_machine or parsed.get('segments', 0) < 1:
        raise ValueError('Wrong architecture or missing mapped segments')
    report.update({'status': 'format-inspection-passed', 'inspection': parsed,
                   'library_sha256': spec['sha256'], 'library': spec['file'],
                   'engine_sha256': hashlib.sha256(Path(args.engine).read_bytes()).hexdigest()})
except Exception as error:
    report['error'] = str(error)
(out / 'report.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
print('ART_WINDOWS_LINKED_INSPECTION_JSON_BEGIN')
print(json.dumps(report, separators=(',', ':')))
print('ART_WINDOWS_LINKED_INSPECTION_JSON_END')
raise SystemExit(0 if report['status'] == 'format-inspection-passed' else 1)
