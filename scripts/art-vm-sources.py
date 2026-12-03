"""Fetch the additional, tree-locked original sources for the Linux ART VM probe."""
if not __debug__:
    raise RuntimeError('Run without -O: source verification is mandatory')
import argparse
import gzip
import hashlib
import io
import json
from pathlib import Path, PurePosixPath
import shutil
import tarfile
import tempfile
import time
import urllib.request


class BoundedReader:
    def __init__(self, stream, limit):
        self.stream, self.remaining = stream, limit

    def read(self, size=-1):
        # Includes tar headers, long names, PAX records, and payload, not only files.
        request = self.remaining + 1 if size < 0 else min(size, self.remaining + 1)
        data = self.stream.read(request)
        self.remaining -= len(data)
        if self.remaining < 0:
            raise ValueError('Uncompressed tar stream limit exceeded')
        return data


def safe_path(value):
    p = PurePosixPath(value)
    if not value or len(value) > 4096 or p.is_absolute() or '..' in p.parts or '\\' in value or '\x00' in value:
        raise ValueError('Unsafe archive path: ' + repr(value))
    return p


def snapshot(output, cache):
    repo = Path(__file__).resolve().parents[1]
    lock = json.loads((repo / 'art/vm/source-inputs.lock.json').read_text())
    output = Path(output).resolve()
    if output.exists():
        raise ValueError('Output must not exist; refusing stale or mixed source files')
    output.mkdir(parents=True)
    manifest, links, verified = [], [], []
    try:
        for spec in lock:
            destination = safe_path(spec['destination'])
            archive_name = safe_path(spec['archive'])
            if len(archive_name.parts) != 1:
                raise ValueError('Archive cache filename must be a basename')
            cap = spec['max_archive_bytes']
            cached = Path(cache) / archive_name if cache else None
            if cached and cached.exists():
                if cached.stat().st_size > cap:
                    raise ValueError('Oversized cached archive')
                data = cached.read_bytes()
            else:
                expected = ('https://android.googlesource.com/' + spec['project'] + '/+archive/'
                            + spec['commit'] + ('/' + spec['subdirectory'] if spec['subdirectory'] else '')
                            + '.tar.gz')
                if spec['url'] != expected:
                    raise ValueError('Unexpected download origin')
                for attempt in range(3):
                    try:
                        with urllib.request.urlopen(expected, timeout=50) as response:
                            data = response.read(cap + 1)
                        break
                    except OSError:
                        if attempt == 2:
                            raise
                        time.sleep(attempt + 1)
            if len(data) > cap:
                raise ValueError('Archive exceeds compressed size limit')
            rows, files, skipped, seen, total = [], [], [], set(), 0
            with tempfile.TemporaryDirectory(prefix='verified-', dir=output) as stage:
                stage = Path(stage)
                with gzip.GzipFile(fileobj=io.BytesIO(data)) as gzip_stream, tarfile.open(
                    fileobj=BoundedReader(gzip_stream, 800 * 1024 * 1024), mode='r|') as archive:
                    for index, member in enumerate(archive):
                        if index >= 100000:
                            raise ValueError('Archive entry limit exceeded')
                        path = safe_path(member.name)
                        normalized = path.as_posix()
                        if normalized in seen:
                            raise ValueError('Duplicate archive entry: ' + normalized)
                        seen.add(normalized)
                        if member.isfile():
                            total += member.size
                            if member.size > 64 * 1024 * 1024 or total > 768 * 1024 * 1024:
                                raise ValueError('Archive expansion limit exceeded')
                            content = archive.extractfile(member).read()
                            if len(content) != member.size:
                                raise ValueError('Truncated member')
                            digest = hashlib.sha256(content).hexdigest()
                            rows.append([member.name, 'file', member.mode & 0o777, member.size, digest])
                            if path.parts[0] in spec.get('exclude_prefixes', []):
                                continue
                            target = stage.joinpath(*path.parts)
                            target.parent.mkdir(parents=True, exist_ok=True)
                            target.write_bytes(content)
                            files.append({'file': ('source' / destination / path).as_posix(),
                                          'bytes': len(content), 'sha256': digest})
                        elif member.issym() or member.islnk():
                            rows.append([member.name, 'symlink' if member.issym() else 'hardlink', member.linkname])
                            skipped.append({'file': (destination / path).as_posix(),
                                            'target': member.linkname, 'materialized': False})
                        elif not member.isdir():
                            raise ValueError('Unsupported archive member')
                tree = hashlib.sha256(json.dumps(sorted(rows), separators=(',', ':')).encode()).hexdigest()
                if tree != spec['tree_sha256']:
                    raise ValueError('Original source tree hash mismatch: ' + str(destination))
                if cached and not cached.exists():
                    # Admit only a verified tree, then publish the compressed
                    # archive atomically for later cloud/CI builds.
                    cached.parent.mkdir(parents=True, exist_ok=True)
                    with tempfile.TemporaryDirectory(prefix='verified-cache-', dir=cached.parent) as cache_stage:
                        admitted = Path(cache_stage) / 'archive'
                        admitted.write_bytes(data)
                        admitted.replace(cached)
                dest = output / 'source' / destination
                if dest.exists():
                    raise ValueError('Overlapping source destinations')
                dest.parent.mkdir(parents=True, exist_ok=True)
                shutil.move(str(stage), dest)
                # TemporaryDirectory cleanup tolerates the moved staging directory.
                manifest.extend(files)
                links.extend(skipped)
                verified.append({'destination': str(destination), 'tree_sha256': tree,
                                 'received_archive_sha256': hashlib.sha256(data).hexdigest()})
        (output / 'source-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
        (output / 'snapshot-report.json').write_text(json.dumps({
            'status': 'verified', 'archives': verified, 'files': len(manifest),
            'links': links, 'complete_android_checkout': False}, indent=2) + '\n')
    except BaseException:
        shutil.rmtree(output)
        raise
    print('Verified', len(verified), 'additional source trees and', len(manifest), 'files')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--output', required=True)
    parser.add_argument('--archive-cache')
    args = parser.parse_args()
    snapshot(args.output, args.archive_cache)
