#!/usr/bin/env python3
"""Real native Windows acceptance for the original ART memory map component."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import time
p = argparse.ArgumentParser()
p.add_argument('--probe', required=True)
p.add_argument('--output', required=True)
a = p.parse_args()
probe = Path(a.probe).resolve()
out = Path(a.output).resolve()
out.mkdir(parents=True, exist_ok=False)
build = json.loads((probe.parent / 'report.json').read_text())
if not build['passed'] or build['art_vm'] or build['java_executed']:
    raise ValueError('Invalid native component build report')
for item in build['outputs']:
    path = probe.parent / item['file']
    if hashlib.sha256(path.read_bytes()).hexdigest() != item['sha256']:
        raise ValueError('Changed Windows component: ' + item['file'])
report = {'passed': False, 'art_vm': False, 'java_executed': False, 'cases': []}
def save():
    (out / 'report.json').write_text(json.dumps(report, indent=2))
def run(label, arguments, expected):
    start = time.monotonic()
    result = subprocess.run([str(probe), *map(str, arguments)], capture_output=True,
                            text=True, encoding='utf-8', errors='replace', timeout=30)
    code = result.returncode & 0xffffffff
    item = {'case': label, 'exit': code, 'seconds': time.monotonic() - start,
            'stdout': result.stdout, 'stderr': result.stderr}
    report['cases'].append(item)
    save()
    if code != expected:
        raise RuntimeError(json.dumps(item))
    return result
save()
normal = json.loads(run('original-MemMap-native-Windows', [], 0).stdout)
if not (normal['passed'] and normal['original_art_memmap'] and normal['anonymous_maps'] >= 261
        and normal['checks'] > 4000 and normal['worker_rounds'] == 256
        and normal['reservation_splits'] == 1 and normal['live_regions'] == normal['live_pages'] == 0
        and 65536 < normal['low_highest_end'] < 0x100000000):
    raise ValueError('Missing native anonymous-map evidence')
files = json.loads(run('original-MemMap-private-file-and-64bit-offset', ['--files', out / 'private-fixture.bin'], 0).stdout)
if not files['passed'] or files['file_maps'] != 202 or files['live_regions'] or files['live_pages']:
    raise ValueError('Missing real file-map evidence')
if (out / 'private-fixture.bin').exists():
    raise ValueError('Private file fixture was not removed')
run('read-only-write-OS-denied', ['--fault-readonly'], 0xc0000005)
run('freed-memory-write-OS-denied', ['--fault-freed'], 0xc0000005)
run('original-CHECK-is-fatal', ['--fatal-check'], 3)
run('unknown-option-rejected', ['--unknown'], 2)
report['native_proof'] = normal
report['file_proof'] = files
report['passed'] = True
save()
print(json.dumps(report, indent=2))
