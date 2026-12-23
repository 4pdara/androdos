#!/usr/bin/env python3
"""Tests of scripts/third-party-sources.py: the lock covers what is shipped, and what must fail fails."""
import copy, importlib.util, io, json, subprocess, sys, tarfile, tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location('sources', HERE / 'third-party-sources.py')
sources = importlib.util.module_from_spec(spec); spec.loader.exec_module(sources)


def refused(run, words):
    try: run()
    except SystemExit as error: assert words in str(error), (words, str(error)); return
    raise AssertionError('Not refused: ' + words)


def changed(value, change):
    other = copy.deepcopy(value); change(other); return other


lock = sources.load(); inventory = sources.notices.load(); part = lambda x, i: next(c for c in x['components'] if c['id'] == i)
needed = sources.check_lock(lock, inventory); sources.check_engine(lock, sources.ROOT); sources.check_changes(lock, sources.ROOT)
assert {'fdk-aac', 'openjdk', 'art', 'hyphenation-patterns', 'guava', 'gcc-runtime'} <= set(needed), needed
print('PASS the lock covers the shipped components: ' + ', '.join(needed))
for name in ('fdk-aac', 'openjdk', 'hyphenation-patterns'):
    refused(lambda: sources.check_lock(changed(lock, lambda x: x.update(components=[c for c in x['components'] if c['id'] != name])), inventory), 'need source and have none: ' + name)
refused(lambda: sources.check_lock(changed(lock, lambda x: x.update(not_required=[])), inventory), 'gcc-runtime')
refused(lambda: sources.check_lock(lock, changed(inventory, lambda x: part(x, 'zlib').update(spdx='Zlib AND LGPL-2.1-only'))), 'have none: zlib')
refused(lambda: sources.check_lock(lock, changed(inventory, lambda x: part(x, 'zlib').update(spdx='EUPL-1.2'))), 'EUPL-1.2')
print('PASS a component without its source, and a licence that nobody read, are refused')
refused(lambda: sources.check_lock(lock, changed(inventory, lambda x: part(x, 'fdk-aac')['covers'][0].update(revision='0' * 40))), 'which is not the source here')
refused(lambda: sources.check_engine(changed(lock, lambda x: part(x, 'openjdk')['trees'][0].update(commit='0' * 40)), sources.ROOT), 'another revision of platform/libcore')
refused(lambda: sources.check_engine(changed(lock, lambda x: part(x, 'openjdk')['trees'][0].update(tree_sha256='0' * 64)), sources.ROOT), 'another tree of platform/libcore')
refused(lambda: sources.check_engine(changed(lock, lambda x: part(x, 'guava')['inside'].update(sha256='0' * 64)), sources.ROOT), 'compare its source again')
print('PASS another revision than the shipped one is refused')
native = lambda x: next(row for row in x['patches'] if row['file'] == 'openjdk-native.patch')
refused(lambda: sources.check_changes(changed(lock, lambda x: native(x)['members'].remove('libcore/ojluni/src/main/native/System.c')), sources.ROOT), 'System.c (art/windows/java/native-bootstrap.patch)')
print('PASS a change to these sources that the lock leaves out is refused')

diff = 'diff --git a/x/a.c b/x/a.c\n--- a/x/a.c\n+++ b/x/a.c\n@@ -1,3 +1,3 @@\n one\n-two\n+TWO\n three\n@@ -5 +5,2 @@\n five\n+six\n'
parts = sources.split_patch(diff + diff.replace('a.c', 'b.c')); assert list(parts) == ['x/a.c', 'x/b.c']
assert sources.patched('x/a.c', b'one\ntwo\nthree\nfour\nfive\n', parts['x/a.c']) == b'one\nTWO\nthree\nfour\nfive\nsix\n'
refused(lambda: sources.patched('x/a.c', b'one\n2\nthree\nfour\nfive\n', parts['x/a.c']), 'does not apply at line 2')
refused(lambda: sources.split_patch(diff.replace('a/x/a.c', 'a/../a.c').replace('b/x/a.c', 'b/../a.c')), 'Unsafe path')
print('PASS a patch applies exactly where it says or is refused')


def tar(files):
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode='w:gz') as archive:
        for name, data in files.items(): member = tarfile.TarInfo(name); member.size = len(data); archive.addfile(member, io.BytesIO(data))
    return out.getvalue()


with tempfile.TemporaryDirectory() as folder:
    folder = Path(folder); cache = folder / 'cache'; engine = folder / 'engine'; cache.mkdir(); engine.mkdir()
    original = {'a.c': b'one\ntwo\nthree\nfour\nfive\n', 'COPYING': b'The licence\n'}; data = tar(original)
    tree = {'path': 'x', 'project': 'platform/x', 'commit': '1' * 40, 'subdirectory': '', 'pinned_in': 'x.lock.json', 'tree_sha256': sources.tree_digest(sources.read_tar(data))}
    small = {'licences': {'source': ['GPL-2.0-only'], 'no_source': ['MIT'], 'exceptions': []}, 'not_required': [], 'changed_since': '1 January 2026', 'every_change_under': ['x/'],
             'components': [{'id': 'x', 'why': ['GPL'], 'changes': ['x.patch'], 'build': ['  make'], 'trees': [tree]}],
             'patches': [{'file': 'x.patch', 'components': ['x'], 'from': 'all.patch', 'why': 'Ours', 'members': ['x/a.c']}],
             'own_files': [{'file': 'build.py', 'component': 'x', 'basis': 'required', 'why': 'The build script'},
                           {'file': 'new.inc', 'component': 'x', 'basis': 'cautious', 'why': 'Read by build.py', 'only_if_named_in': 'build.py'}]}
    shipped = {'components': [{'id': i, 'name': 'Component ' + i, 'version': '1', 'spdx': s, 'where': 'lib' + i, 'covers': [{'source': 'android.googlesource.com/platform/' + i, 'revision': '1' * 40}]}
                              for i, s in (('x', 'GPL-2.0-only'), ('y', 'MIT'))]}
    (cache / sources.digest(sources.url_of(tree).encode())).write_bytes(data)
    run = lambda *command: subprocess.run(['git', '-C', str(engine), '-c', 'user.name=t', '-c', 'user.email=t@example.org', '-c', 'core.autocrlf=false', '-c', 'commit.gpgsign=false', *command], check=True, capture_output=True)

    def commit(**files):
        for name, text in files.items(): (engine / name.replace('_', '.')).write_bytes(text.encode())
        run('add', '-A'); run('commit', '-q', '-m', 'x')
    run('init', '-q'); pins = json.dumps({'archives': [tree]})
    commit(build_py='print(1)\n', secret_cpp='ours\n', all_patch=diff + diff.replace('x/a.c', 'secret/b.c'), **{'x.lock_json': pins})
    build = lambda: sources.pack('AndroDos-1-third-party-sources', sources.content(small, shipped, cache, engine, '1'))
    archive = build(); assert archive == build(); top, files = sources.check_archive(small, shipped, archive, engine)
    assert sorted(files) == ['README.txt', 'SHA256SUMS', 'androdos/build.py', 'patches/x.patch', 'sources/x/COPYING', 'sources/x/a.c'] and b'secret' not in b''.join(d for _, d in files.values())
    assert files['sources/x/a.c'][1] == original['a.c'], 'The original source stays unchanged'
    print('PASS the same input gives the same bytes, and only the named files of ours are in')

    def tampered(change):
        other = dict(files); change(other); other['SHA256SUMS'] = (0o644, sources.sums(other)); return sources.pack(top, other)
    refused(lambda: sources.check_archive(small, shipped, tampered(lambda f: [f.pop(n) for n in list(f) if n.startswith('sources/')])), 'x: its source is missing')
    refused(lambda: sources.check_archive(small, shipped, tampered(lambda f: f.pop('sources/x/COPYING'))), 'not the pinned source')
    refused(lambda: sources.check_archive(small, shipped, tampered(lambda f: f.pop('patches/x.patch'))), 'Missing: patches/x.patch')
    refused(lambda: sources.check_archive(small, shipped, tampered(lambda f: f.pop('androdos/build.py'))), 'Missing: androdos/build.py')
    refused(lambda: sources.check_archive(small, shipped, tampered(lambda f: f.update({'androdos/secret.cpp': (0o644, b'ours\n')}))), 'the lock does not name: androdos/secret.cpp')
    refused(lambda: sources.check_archive(small, shipped, tampered(lambda f: f.update({'androdos/build.py': (0o644, b'other\n')})), engine), "not those of the engine's commit")
    refused(lambda: sources.check_archive(small, shipped, sources.pack(top, dict(files, **{'sources/x/a.c': (0o644, b'other\n')}))), 'SHA256SUMS')
    print('PASS an archive with something missing, changed or added is refused')
    commit(build_py='include("new.inc")\n'); refused(build, 'The engine has no new.inc')
    commit(new_inc='1\n'); assert 'androdos/new.inc' in sources.check_archive(small, shipped, build(), engine)[1]
    (cache / sources.digest(sources.url_of(tree).encode())).write_bytes(tar(dict(original, more=b'?'))); refused(build, 'Another tree: https://android.googlesource.com/platform/x/')
    print('PASS a file that the build script needs, and another download, are noticed')
