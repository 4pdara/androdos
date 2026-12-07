#!/usr/bin/env python3
"""Fetch the pinned boot image profiles and preloaded-class lists (A6 M-b).

Each file of art/windows/boot-image/inputs.lock.json is downloaded from its pinned
AOSP commit (googlesource serves it base64-encoded), checked against its pinned size
and SHA-256 and written to the output directory with a report. The Windows boot
image build (art-boot-image-windows.py) checks them again before use.
"""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import time
import urllib.request

REPO = Path(__file__).resolve().parents[1]
LOCK = REPO / 'art/windows/boot-image/inputs.lock.json'


def fetch(url):
    last = None
    for attempt in range(4):
        try:
            with urllib.request.urlopen(url, timeout=60) as response:
                return base64.b64decode(response.read(), validate=False)
        except Exception as error:  # Network hiccups: retry, then fail with the last error.
            last = error
            time.sleep(5 * (attempt + 1))
    raise last


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', required=True)
    args = parser.parse_args()
    lock = json.loads(LOCK.read_text())
    out = Path(args.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    rows = []
    for row in lock['files']:
        expected = 'https://android.googlesource.com/' + row['project'] + '/+/' + row['commit'] + '/' + row['path'] + '?format=TEXT'
        if row['url'] != expected or '/' in row['name'] or '..' in row['name']:
            raise ValueError('Unexpected boot image input entry: ' + row['name'])
        data = fetch(row['url'])
        if len(data) != row['bytes'] or hashlib.sha256(data).hexdigest() != row['sha256']:
            raise ValueError('Pinned boot image input mismatch: ' + row['name'])
        (out / row['name']).write_bytes(data)
        rows.append({'name': row['name'], 'bytes': len(data), 'sha256': row['sha256']})
    report = {'lock_sha256': hashlib.sha256(LOCK.read_bytes()).hexdigest(), 'files': rows}
    (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report))


if __name__ == '__main__':
    main()
