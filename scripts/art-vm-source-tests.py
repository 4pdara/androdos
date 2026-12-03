"""Offline adversarial ART VM source-import tests; no VM execution claim."""
from contextlib import contextmanager, redirect_stdout
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import sys
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


@contextmanager
def replace(obj, name, value):
    old = getattr(obj, name)
    setattr(obj, name, value)
    try:
        yield
    finally:
        setattr(obj, name, old)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def archive(entries):
    """Tiny archive plus an independently specified canonical tree lock."""
    result, rows = io.BytesIO(), []
    with tarfile.open(fileobj=result, mode='w:gz', format=tarfile.PAX_FORMAT) as output:
        for entry in entries:
            info = tarfile.TarInfo(entry['name'])
            info.pax_headers = entry.get('pax', {})
            if 'link' in entry:
                info.type, info.linkname = tarfile.SYMTYPE, entry['link']
                output.addfile(info)
                rows.append([entry['name'], 'symlink', entry['link']])
            else:
                data = entry.get('data', b'')
                info.mode, info.size = 0o644, len(data)
                output.addfile(info, io.BytesIO(data))
                rows.append([entry['name'], 'file', 0o644, len(data), digest(data)])
    tree = digest(json.dumps(sorted(rows), separators=(',', ':')).encode())
    return result.getvalue(), tree


def main():
    java = load('audit_java_sources', ROOT / 'scripts/art-vm-java.py')
    native = load('audit_native_sources', ROOT / 'scripts/art-vm-sources.py')
    cases = []

    def reject(label, action, reason):
        try:
            action()
        except ValueError as error:
            require(reason.lower() in str(error).lower(), label + ': wrong reason: ' + str(error))
            cases.append({'case': label, 'rejected': True, 'reason': str(error)[:250]})
            return
        raise RuntimeError(label + ': malformed source accepted')

    def offline(*args, **kwargs):
        raise RuntimeError('Tests must never access the network')

    with tempfile.TemporaryDirectory(prefix='androdos-source-audit-') as temporary:
        base = Path(temporary)
        good, good_tree = archive([{'name': 'ok.txt', 'data': b'original source\n'}])
        extracted = base / 'java-valid'
        valid = java.extract_archive({'id': 'test', 'tree_sha256': good_tree}, good, extracted)
        require((extracted / 'ok.txt').read_bytes() == b'original source\n' and
                valid['files'][0]['sha256'] == digest(b'original source\n'), 'Java valid baseline')
        cases.append({'case': 'java-valid-baseline', 'accepted': True})
        outside = base / 'outside'
        outside.write_bytes(b'canary')

        def java_negative(label, entries, reason, pinned_tree=None):
            data, tree = archive(entries)
            destination = base / label
            reject(label, lambda: java.extract_archive(
                {'id': label, 'tree_sha256': pinned_tree or tree}, data, destination), reason)
            require(outside.read_bytes() == b'canary', label + ': outside file changed')
            require(not destination.exists(), label + ': preverification failure left output')

        java_negative('java-parent-traversal', [{'name': '../outside', 'data': b'bad'}], 'unsafe')
        java_negative('java-normalized-alias', [
            {'name': 'a//b', 'data': b'one'}, {'name': 'a/b', 'data': b'two'}], 'noncanonical')
        java_negative('java-duplicate', [
            {'name': 'same', 'data': b'one'}, {'name': 'same', 'data': b'two'}], 'duplicate')
        java_negative('java-pax-long-path', [{'name': 'x' * 4097, 'data': b'bad'}], 'path length')
        java_negative('java-changed-locked-file', [{'name': 'ok.txt', 'data': b'changed'}],
                      'tree hash mismatch', good_tree)
        with replace(java, 'MAX_EXPANDED', 2048):
            # PAX comment bytes are metadata, not regular-file payload.
            java_negative('java-pax-expansion', [
                {'name': 'ok.txt', 'data': b'x', 'pax': {'comment': 'x' * 4096}}],
                'actual source archive expansion')
        links = [{'name': 'payload', 'data': b'x' * 4096}]
        links += [{'name': 'copy' + str(i), 'link': 'payload'} for i in range(4)]
        data, tree = archive(links)
        linked = base / 'java-link-fanout'
        with replace(java, 'MAX_EXPANDED', 15 * 1024):
            reject('java-materialized-link-budget', lambda: java.extract_archive(
                {'id': 'links', 'tree_sha256': tree}, data, linked), 'materialized source bytes')
        require(sum(p.stat().st_size for p in linked.rglob('*') if p.is_file()) <= 15 * 1024,
                'Java wrote beyond its materialized-byte budget')
        require(not any(p.is_symlink() for p in linked.rglob('*')), 'Java created a filesystem link')

        # Test-only repository/cache; never edit the real lock or helper files.
        repo = base / 'test-repo'
        (repo / 'art/vm').mkdir(parents=True)
        cache = base / 'cache'
        cache.mkdir()
        spec = {'id': 'test', 'project': 'platform/test', 'commit': 'a' * 40,
                'subdirectory': '', 'destination': 'test', 'archive': 'test.tar.gz',
                'url': 'https://android.googlesource.com/platform/test/+archive/' + 'a' * 40 + '.tar.gz',
                'tree_sha256': good_tree, 'max_archive_bytes': 128 * 1024}

        def native_run(label, data, tree):
            (cache / 'test.tar.gz').write_bytes(data)
            (repo / 'art/vm/source-inputs.lock.json').write_text(json.dumps([dict(spec, tree_sha256=tree)]))
            output = base / label
            with redirect_stdout(io.StringIO()):
                native.snapshot(output, cache)
            return output

        with replace(native, '__file__', str(repo / 'scripts/art-vm-sources.py')), \
                replace(native.urllib.request, 'urlopen', offline):
            accepted = native_run('native-valid', good, good_tree)
            require((accepted / 'source/test/ok.txt').read_bytes() == b'original source\n', 'Native baseline')
            require(json.loads((accepted / 'snapshot-report.json').read_text())['status'] == 'verified',
                    'Native valid status')
            cases.append({'case': 'native-valid-baseline', 'accepted': True})

            def native_negative(label, entries, reason, pinned_tree=None):
                data, tree = archive(entries)
                reject(label, lambda: native_run(label, data, pinned_tree or tree), reason)
                require(not (base / label).exists(), label + ': failed snapshot not removed')
                require(outside.read_bytes() == b'canary', label + ': outside file changed')

            native_negative('native-parent-traversal', [{'name': '../../outside', 'data': b'bad'}], 'unsafe')
            native_negative('native-normalized-duplicate', [
                {'name': 'a//b', 'data': b'one'}, {'name': 'a/b', 'data': b'two'}], 'duplicate')
            native_negative('native-pax-long-path', [{'name': 'x' * 4097, 'data': b'bad'}], 'unsafe')
            native_negative('native-changed-locked-file', [{'name': 'ok.txt', 'data': b'changed'}],
                            'tree hash mismatch', good_tree)
            real_reader = native.BoundedReader
            with replace(native, 'BoundedReader', lambda stream, limit: real_reader(stream, 2048)):
                native_negative('native-pax-expansion', [
                    {'name': 'ok.txt', 'data': b'x', 'pax': {'comment': 'x' * 4096}}],
                    'uncompressed tar stream limit')
            preserved = base / 'native-existing-output'
            preserved.mkdir()
            (preserved / 'sentinel').write_bytes(b'keep')
            reject('native-existing-output-preserved', lambda: native.snapshot(preserved, cache),
                   'output must not exist')
            require((preserved / 'sentinel').read_bytes() == b'keep', 'Existing output was deleted')

            # Exercise publication after a real cache miss, then reuse offline.
            cache_file = cache / 'test.tar.gz'
            cache_file.unlink()
            lock_file = repo / 'art/vm/source-inputs.lock.json'
            lock_file.write_text(json.dumps([spec]))
            with replace(native.urllib.request, 'urlopen', lambda *a, **kw: io.BytesIO(good)), \
                    redirect_stdout(io.StringIO()):
                native.snapshot(base / 'native-cache-publish', cache)
            require(cache_file.read_bytes() == good, 'Verified archive was not cached exactly')
            require(list(cache.iterdir()) == [cache_file], 'Cache publication left temporary files')
            with redirect_stdout(io.StringIO()):
                native.snapshot(base / 'native-cache-reuse', cache)
            cases.append({'case': 'native-verified-cache-publication-and-offline-reuse', 'accepted': True})
            cache_file.unlink()
            changed, _ = archive([{'name': 'ok.txt', 'data': b'changed'}])
            with replace(native.urllib.request, 'urlopen', lambda *a, **kw: io.BytesIO(changed)):
                reject('native-rejected-tree-not-cached',
                       lambda: native.snapshot(base / 'native-cache-bad-tree', cache), 'tree hash mismatch')
            require(not list(cache.iterdir()), 'Rejected download entered the archive cache')
            require(not (base / 'native-cache-bad-tree').exists(), 'Rejected cache miss retained output')

        # Java intentionally retains diagnostics after failure, but must never
        # publish success or a usable bootclasspath. Exercise its actual main().
        bad, _ = archive([{'name': 'ok.txt', 'data': b'changed'}])
        (cache / 'test.tar.gz').write_bytes(bad)
        (repo / 'art/vm/java-inputs.lock.json').write_text(json.dumps(
            {'art_commit': 'a' * 40, 'archives': [spec], 'files': []}))
        (repo / 'art/vm/java-source-profile.json').write_text('{}')
        blocked = base / 'java-blocked-build'
        with replace(java, 'ROOT', repo), replace(java.urllib.request, 'urlopen', offline), \
                replace(sys, 'argv', ['art-vm-java.py', '--output', str(blocked),
                                     '--archive-cache', str(cache), '--jobs', '1']):
            reject('java-main-failclosed', java.main, 'tree hash mismatch')
        report = json.loads((blocked / 'java-build-report.json').read_text())
        require(report['status'] == 'blocked' and report['java_executed'] is False and
                report['vm_created'] is False and not (blocked / 'bootclasspath').exists(),
                'Java failure published runtime or success evidence')

    print(json.dumps({'kind': 'ART VM source importer adversarial tests', 'passed': True,
                      'cases': cases, 'count': len(cases), 'network_used': False,
                      'scope': 'Tiny archives and scaled expansion budgets; no VM/Java execution'}))


if __name__ == '__main__':
    main()
