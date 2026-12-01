"""Verify the pinned AOSP source-review baseline; does not build Android."""
import argparse
import base64
import concurrent.futures
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import time
import urllib.error
import urllib.request

root = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser()
p.add_argument('--output', required=True)
p.add_argument('--offline-dir', type=Path)
p.add_argument('--checkout-dir', type=Path)
a = p.parse_args()
lock = json.loads((root / 'engine/aosp-sources.lock.json').read_text())


def verify(item):
    project, commit, spec = item
    path = PurePosixPath(spec['path'])
    assert project in {'bionic', 'art'} and re.fullmatch(r'[0-9a-f]{40}', commit)
    assert not path.is_absolute() and '..' not in path.parts
    assert re.fullmatch(r'[0-9a-f]{64}', spec['sha256'])
    url = f'https://android.googlesource.com/platform/{project}/+/{commit}/{path}?format=TEXT'
    if a.offline_dir:
        data = (a.offline_dir / project / path).read_bytes()
    else:
        for attempt in range(3):
            try:
                with urllib.request.urlopen(url, timeout=25) as response:
                    encoded = response.read(4 * 1024 * 1024)
                data = base64.b64decode(encoded, validate=True)
                break
            except (OSError, urllib.error.URLError):
                if attempt == 2:
                    raise
                time.sleep(attempt + 1)
    actual = hashlib.sha256(data).hexdigest()
    if actual != spec['sha256'] or len(data) != spec['bytes']:
        raise RuntimeError(f'AOSP source mismatch: {project}/{path}')
    if a.checkout_dir:
        destination = a.checkout_dir / project / path
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_bytes(data)
    return {'project': project, 'commit': commit, 'path': str(path), 'url': url,
            'bytes': len(data), 'sha256': actual, 'matched': True}


items = [(project['name'], project['commit'], spec)
         for project in lock['projects'] for spec in project['files']]
with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
    records = list(pool.map(verify, items))
report = {'baseline_tag': lock['baseline_tag'], 'passed': True, 'files': records,
          'verification': 'local cached bytes' if a.offline_dir else 'fresh download from pinned Gitiles commits',
          'built_art': False, 'built_bionic': False, 'android_apk_supported': False}
output = Path(a.output)
output.parent.mkdir(parents=True, exist_ok=True)
output.write_text(json.dumps(report, indent=2) + '\n')
print(f'Pinned AOSP source hashes verified: {len(records)}; ART/bionic not built')
