#!/usr/bin/env python3
"""Tests of scripts/third-party-notices.py: the committed notices are complete, and what must fail fails."""
import copy, importlib.util, json, sys, tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location('notices', HERE / 'third-party-notices.py')
notices = importlib.util.module_from_spec(spec); spec.loader.exec_module(notices)


def refused(run, words):
    try: run()
    except SystemExit as error: assert words in str(error), (words, str(error)); return
    raise AssertionError('Not refused: ' + words)


lock = notices.load(); text = notices.TEXT.read_bytes().decode('utf-8')
bodies = notices.committed_bodies(lock, text)
assert notices.render(lock, bodies) == text, 'THIRD-PARTY-NOTICES.txt is not what the inventory gives'
print('PASS committed text: %d components' % len(lock['components']))
assert notices.check_coverage(lock)[0] >= 30
print('PASS every lock file of the build is covered')

# One changed letter in a licence, and a licence that is gone.
refused(lambda: notices.committed_bodies(lock, text.replace('Am Wolfsmantel 33', 'Am Wolfsmantel 34')), 'aac:NOTICE')
print('PASS a changed licence text is refused')
fdk = next(c for c in lock['components'] if c['id'] == 'fdk-aac')
source, revision = fdk['covers'][0]['source'], fdk['covers'][0]['revision']


def without(change):
    other = copy.deepcopy(lock); change(other); return other


codecs = 'art/framework/media-codec-inputs.lock.json'; content = json.loads((notices.ROOT / codecs).read_text('utf-8'))
assert notices.uncovered(lock, [(codecs, content)]) == []
problems = notices.uncovered(without(lambda x: x.update(components=[c for c in x['components'] if c['id'] != 'fdk-aac'])), [(codecs, content)])
assert problems == ['%s names %s, which the notices do not cover' % (codecs, source)], problems
moved = json.loads(json.dumps(content).replace(revision, '0' * 40))
problems = notices.uncovered(lock, [(codecs, moved)])
assert len(problems) == 1 and 'pins %s at %s' % (source, '0' * 40) in problems[0], problems
print('PASS a lock file with a new source or another revision is refused')
new = {'a': [{'url': u} for u in ('https://github.com/someone/library/archive/v1.tar.gz', 'https://api.nuget.org/v3-flatcontainer/some.package/1.0.0/some.package.1.0.0.nupkg',
                                  'https://repo.maven.apache.org/maven2/org/example/thing/1.0/thing-1.0.jar', 'https://example.org/thing.zip')]}
assert [p.split(' names ')[1].split(',')[0] for p in notices.uncovered(lock, [('new.lock.json', new)])] == ['example.org', 'github.com/someone/library', 'maven/org/example/thing', 'nuget.org/some.package']
print('PASS sources are named from GitHub, NuGet, Maven and other URLs')

with tempfile.TemporaryDirectory() as folder:
    folder = Path(folder); manifest = folder / 'install-manifest.json'
    write = lambda *names: manifest.write_text(json.dumps({'files': [{'file': n} for n in names]}), 'utf-8')
    write('LICENSE.txt', 'runtime/libmedia_jni.so', 'runtime\\system\\fonts\\Roboto.ttf'); assert notices.check_install_manifest(lock, manifest)[0] == 3
    write('runtime/libnew.so'); refused(lambda: notices.check_install_manifest(lock, manifest), 'runtime/libnew.so')
    print('PASS an installed file without a component is refused')
    published = folder / 'published'; published.mkdir()
    deps = lambda *names: (published / 'AndroDos.deps.json').write_text(json.dumps({'libraries': {n: {'type': 'package'} for n in names}}), 'utf-8')
    deps('runtimepack.Microsoft.NETCore.App.Runtime.win-x64/10.0.16'); refused(lambda: notices.check_published(lock, published), 'is missing or changed')
    (published / notices.TEXT.name).write_bytes(notices.TEXT.read_bytes()); assert notices.check_published(lock, published) == ['microsoft.netcore.app.runtime.win-x64']
    deps('Some.Package/1.0.0'); refused(lambda: notices.check_published(lock, published), 'some.package')
    print('PASS a manager library without a component is refused')
