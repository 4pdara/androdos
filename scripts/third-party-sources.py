#!/usr/bin/env python3
"""The source archive that is offered beside a release: the shipped components whose licences ask for source.

packaging/third-party-sources.lock.json says which components (ids of third-party-notices.lock.json) and
why, the pinned source trees and files with their SHA-256, our patches to them, and every file of AndroDos
that goes in, with the reason. Nothing else of AndroDos can get in: --check refuses it.

  --build --cache DIR --output FILE   Makes the archive (.tar.gz) and checks it. What is not in DIR yet is
                                      downloaded from the pinned addresses. Same input, same bytes (with
                                      the same zlib: another one may compress the same .tar differently).
  --check                             Offline, without an archive: every shipped component under such a licence
                                      is in the lock or has a reason there, at the revisions that the notices
                                      and the build's own lock files have.
  --check FILE                        Also: the archive has all of it, unchanged, and nothing else.
  --engine DIR                        The checkout of the commit that the shipped engine was built from (default:
                                      this repository). Our own files are read from its commit, not its folder.
"""
import argparse, difflib, gzip, hashlib, importlib.util, io, json, re, subprocess, sys, tarfile
from pathlib import Path, PurePosixPath

ROOT = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location('notices', ROOT / 'scripts/third-party-notices.py')
notices = importlib.util.module_from_spec(spec); spec.loader.exec_module(notices)

LOCK = ROOT / 'packaging/third-party-sources.lock.json'
SUMS = 'SHA256SUMS'
README = 'README.txt'
MAX_ARCHIVE, MAX_TREE = 64 << 20, 512 << 20
MTIME = 315532800  # 1 January 1980, for every file of the archive.
HEBREW = ('הקובץ הזה הוא קוד המקור של רכיבי הקוד הפתוח ב־AndroDos שהרישיונות שלהם דורשים להעמיד אותו לרשות המשתמשים.',
          'כל רכיב נשאר תחת הרישיון שלו. נוסחי הרישיונות נמצאים בקובץ THIRD-PARTY-NOTICES.txt שמגיע עם התוכנה.')


def require(condition, message):
    if not condition: raise SystemExit('third-party-sources: ' + message)


def digest(data): return hashlib.sha256(data).hexdigest()


def safe(name):
    path = PurePosixPath(name)
    require(name and not path.is_absolute() and '..' not in path.parts and '\\' not in name and path.as_posix() == name, 'Unsafe path: ' + repr(name))
    return name


# ---------------------------------------------------------------- The lock against the notices and the build

def load():
    lock = json.loads(LOCK.read_text('utf-8')); ids = [c['id'] for c in lock['components']]
    require(len(set(ids)) == len(ids), 'A component is there twice')
    for c in lock['components']:
        for key in ('why', 'trees', 'changes', 'build'): require(c.get(key), '%s has no %s' % (c['id'], key))
        for row in c['trees'] + c.get('files', []): safe(row['path'])
    for row in lock['own_files']:
        safe(row['file']); require(row['component'] in ids and row['why'] and row['basis'] in ('required', 'cautious'), 'Bad own file: ' + row['file'])
    for row in lock['patches']: require(set(row['components']) <= set(ids) and row['why'], 'Bad patch: ' + row['file'])
    return lock


def needing_source(lock, inventory):
    """The ids of the shipped components under a licence that asks for source. A licence in no list is refused."""
    rules = lock['licences']; known = set(rules['source']) | set(rules['no_source']) | set(rules['exceptions']) | {'AND', 'OR', 'WITH'}; needed = []
    for c in inventory['components']:
        terms = set(re.findall(r'[A-Za-z0-9.+-]+', c['spdx']))
        require(terms <= known, '%s has a licence that no list of third-party-sources.lock.json has: %s; read it and decide' % (c['id'], ', '.join(sorted(terms - known))))
        if terms & set(rules['source']): needed.append(c['id'])
    return needed


def check_lock(lock, inventory):
    needed = needing_source(lock, inventory); shipped = {c['id']: c for c in inventory['components']}
    present = {c['id'] for c in lock['components']}; excused = {row['id']: row['reason'] for row in lock['not_required']}
    missing = [i for i in needed if i not in present and not excused.get(i)]
    require(not missing, 'These components need source and have none: ' + ', '.join(missing))
    unknown = sorted((present | set(excused)) - set(shipped)); require(not unknown, 'Not in the notices: ' + ', '.join(unknown))
    for c in lock['components']:
        own = {(row['source'], row['revision']) for row in shipped[c['id']]['covers']}
        for source, revision in own:
            require(any((source, revision) == (repository(row)) for row in c['trees'] + c.get('files', [])), '%s is shipped from %s at %s, which is not the source here' % (c['id'], source, revision))
    return needed


def repository(row):
    """(source, revision) of a tree or a file, as third-party-notices.lock.json writes them."""
    return ('android.googlesource.com/' + row['project'], row['commit']) if 'project' in row else notices.source_of(row['url'])


def git(folder, *command):
    done = subprocess.run(['git', '-C', str(folder), *command], capture_output=True)
    require(done.returncode == 0, 'git %s failed in %s: %s' % (command[0], folder, done.stderr.decode(errors='replace').strip()))
    return done.stdout


def committed(folder, name):
    """A file as the engine's commit has it, or None."""
    listed = git(folder, 'ls-tree', '--name-only', 'HEAD', '--', name).decode().strip()
    return git(folder, 'show', 'HEAD:' + name) if listed == name else None


def rows_of(value):
    if isinstance(value, dict):
        yield value
        for item in value.values(): yield from rows_of(item)
    elif isinstance(value, list):
        for item in value: yield from rows_of(item)


def check_engine(lock, engine):
    """The engine's own lock files pin the same revisions and the same trees."""
    def read(name):
        data = committed(engine, name); require(data is not None, 'The engine has no ' + name); return json.loads(data)
    for c in lock['components']:
        for tree in c['trees']:
            if 'pinned_in' not in tree: continue
            pins = [row for row in rows_of(read(tree['pinned_in'])) if row.get('project') == tree['project'] and 'commit' in row]
            require(pins and all(row['commit'] == tree['commit'] for row in pins), '%s has another revision of %s' % (tree['pinned_in'], tree['project']))
            same = [row for row in pins if 'tree_sha256' in row and row['subdirectory'] == tree['subdirectory']]
            require(all(row['tree_sha256'] == tree['tree_sha256'] for row in same), '%s has another tree of %s' % (tree['pinned_in'], tree['project']))
        if 'inside' in c:  # Shipped inside a prebuilt file: this source was compared with that very file.
            require(read(c['inside']['file'])['artifact']['sha256'] == c['inside']['sha256'], '%s comes from another file now; compare its source again' % c['id'])


# ---------------------------------------------------------------- Our patches

def split_patch(text):
    """A git patch as {file: its part}."""
    parts = re.split(r'^(?=diff --git )', text, flags=re.M); found = {}
    require(not parts[0].strip(), 'Text before the first file of a patch')
    for part in parts[1:]:
        m = re.match(r'diff --git a/(\S+) b/\1\n--- a/\1\n\+\+\+ b/\1\n@@', part)
        require(m and m[1] not in found, 'Unknown patch format: ' + part[:80]); found[safe(m[1])] = part
    return found


def patched(name, original, part):
    """The file after its part of a patch, which must apply exactly where it says."""
    lines = original.decode('utf-8').split('\n'); out = []; at = 0
    for hunk in re.split(r'^(?=@@ )', part, flags=re.M)[1:]:
        body = hunk.split('\n'); m = re.match(r'@@ -(\d+)(?:,\d+)? \+\d+(?:,\d+)? @@', body[0])
        require(m and '\\ No newline' not in hunk, name + ': unknown hunk'); start = int(m[1]) - 1
        require(start >= at, name + ': hunks out of order'); out += lines[at:start]; at = start
        for line in body[1:-1] if not body[-1] else body[1:]:
            mark, text = line[:1], line[1:]
            if mark != '+': require(at < len(lines) and lines[at] == text, '%s: the patch does not apply at line %d' % (name, at + 1)); at += 1
            if mark != '-': out.append(text)
            require(mark in ('+', '-', ' '), name + ': unknown patch line')
    return '\n'.join(out + lines[at:]).encode('utf-8')


def java_changes(profile, sources):
    """The edits of java-source-profile.json as a patch; their pinned hashes are checked."""
    parts = {}
    for row in profile['host_patches']:
        name = safe(row['file']); require(name in sources, 'A patched file is not in the sources: ' + name); old = sources[name]
        require(digest(old) == row['original_sha256'], 'Another original: ' + name); new = old
        for edit in row['edits']:
            require(new.count(edit['old'].encode()) == 1, name + ': an edit does not fit'); new = new.replace(edit['old'].encode(), edit['new'].encode())
        require(digest(new) == row['patched_sha256'], 'Another result: ' + name)
        lines = lambda data: data.decode('utf-8').splitlines(keepends=True)
        parts[name] = 'diff --git a/%s b/%s\n' % (name, name) + ''.join(difflib.unified_diff(lines(old), lines(new), 'a/' + name, 'b/' + name))
        require(patched(name, old, parts[name]) == new, name + ': the patch made from the edits is not the edits')
    return parts


def check_changes(lock, engine):
    """Every file that any patch of the engine changes under every_change_under is in a patch of the lock."""
    listed = git(engine, 'grep', '-E', r'^\+\+\+ b/', 'HEAD', '--', '*.patch').decode('utf-8'); taken = {(row['from'], name) for row in lock['patches'] for name in row.get('members', [])}
    missing = [(file, name) for file, name in re.findall(r'^HEAD:([^:]+):\+\+\+ b/(\S+)', listed, re.M) if name.startswith(tuple(lock['every_change_under'])) and (file, name) not in taken]
    require(not missing, 'Changes to these sources are not in the lock: ' + ', '.join('%s (%s)' % (name, file) for file, name in missing))


def make_patches(lock, engine, sources, stamp):
    """{name in the archive: bytes}. Every part applies to the pinned sources, in the order of the lock."""
    result = {}; current = dict(sources); check_changes(lock, engine)
    for row in lock['patches']:
        data = committed(engine, row['from']); require(data is not None, 'The engine has no ' + row['from'])
        if row['from'].endswith('.json'): parts = java_changes(json.loads(data), sources)
        else:
            every = split_patch(data.decode('utf-8')); gone = sorted(set(row['members']) - set(every)); require(not gone, '%s does not change %s' % (row['from'], ', '.join(gone)))
            parts = {name: every[name] for name in row['members']}
        for name, part in parts.items():
            require(name in current, 'A patched file is not in the sources: ' + name); current[name] = patched(name, current[name], part)
        head = ['%s. The files named here are changed by AndroDos; first change %s, as shipped %s.' % (row['why'].split(';')[0], lock['changed_since'], stamp),
                'Each file stays under its own licence, which is at its top. Apply with: patch -p1 -d sources -i ../patches/' + row['file'], '']
        result['patches/' + row['file']] = ('\n'.join(head) + '\n' + ''.join(parts.values())).encode('utf-8')
    return result


# ---------------------------------------------------------------- Inputs

def url_of(tree):
    return 'https://android.googlesource.com/%s/+archive/%s%s.tar.gz' % (tree['project'], tree['commit'], '/' + tree['subdirectory'] if tree['subdirectory'] else '')


def tree_digest(files):
    """The tree hash of scripts/art-source-snapshot.py: {name: (mode, bytes)}."""
    rows = [[name, 'file', mode, len(data), digest(data)] for name, (mode, data) in files.items()]
    return digest(json.dumps(sorted(rows), separators=(',', ':')).encode())


def read_tar(data, limit=MAX_TREE):
    """{name: (mode, bytes)} of a .tar.gz that holds only files and folders."""
    with gzip.GzipFile(fileobj=io.BytesIO(data)) as packed: raw = packed.read(limit + 1)
    require(len(raw) <= limit, 'An archive is too large'); files = {}
    with tarfile.open(fileobj=io.BytesIO(raw), mode='r:') as archive:
        for member in archive:
            if member.isdir(): continue
            require(member.isfile(), 'Not a plain file: ' + member.name)
            require(safe(member.name) not in files, 'Twice in an archive: ' + member.name)
            files[member.name] = (member.mode & 0o777, archive.extractfile(member).read())
    return files


def read_tree(cache, tree):
    url = url_of(tree); data = notices.cached(cache, url, True); require(len(data) <= MAX_ARCHIVE, 'Too large: ' + url)
    files = read_tar(data); require(tree_digest(files) == tree['tree_sha256'], 'Another tree: %s (in the cache: %s)' % (url, digest(url.encode())))
    return files


def read_file(cache, row):
    data = notices.cached(cache, row['url'], True)
    require(len(data) == row['bytes'] and digest(data) == row['sha256'], 'Another file: %s (in the cache: %s)' % (row['url'], digest(row['url'].encode())))
    return data


def own_files(lock, engine):
    """Our own files, from the engine's commit: {name in the archive: bytes}, and the rows that apply to it."""
    result = {}; rows = []
    for row in lock['own_files']:
        data = committed(engine, row['file'])
        if data is None and 'only_if_named_in' in row:
            script = committed(engine, row['only_if_named_in'])
            if script is not None and PurePosixPath(row['file']).name.encode() not in script: continue  # An engine from before this file.
        require(data is not None, 'The engine has no ' + row['file']); require(b'\r' not in data, row['file'] + ' has CR line ends')
        result['androdos/' + row['file']] = data; rows.append(row)
    return result, rows


# ---------------------------------------------------------------- The archive

def render(lock, inventory, version, commit, stamp, rows):
    shipped = {c['id']: c for c in inventory['components']}
    out = ['AndroDos %s: source code of third-party components' % version, '', *HEBREW, '']
    out += notices.wrap('AndroDos contains the components below. Their licences ask whoever gives them out to offer their source code too, and this archive is that source: the exact revisions that are in this version, our changes to them, and what is needed to build them. '
                        'Each component stays under its own licence; the texts are in the sources and in THIRD-PARTY-NOTICES.txt, which comes with AndroDos and also lists the components that are not here, with the address of their source.')
    out += ['', 'Engine: built from commit %s (%s) of AndroDos.' % (commit, stamp), '',
            'sources/   the original source, unchanged', 'patches/   our changes to it (patch -p1 -d sources -i ../patches/NAME)',
            'androdos/  the files of AndroDos that belong to these sources: build scripts, and files inside the same libraries', SUMS + ' SHA-256 of every file here', '']
    for c in lock['components']:
        entry = shipped[c['id']]
        out += ['=== %s ===' % entry['name'], '', 'Version:   ' + entry['version'], 'Licence:   ' + entry['spdx'] + ' (SPDX)', 'Shipped:   ' + entry['where'], '']
        for tree in c['trees']: out += ['sources/' + tree['path'], '  from ' + url_of(tree)]
        for row in c.get('files', []): out += ['sources/' + row['path'], '  from ' + row['url']]
        for title, key in (('Why it is here', 'why'), ('Our changes', 'changes'), ('How to build', 'build')):
            out += ['', title + ':']
            for line in c[key]: out += [line] if line.startswith('  ') else notices.wrap(line)
        out.append('')
    out += ['=== Files of AndroDos in this archive ===', '']
    for row in rows: out += ['androdos/' + row['file'], '  ' + row['why']]
    out += ['', '=== Shipped components under such licences that need no source here ===', '']
    for row in lock['not_required']: out += notices.wrap(shipped[row['id']]['name'] + ': ' + row['reason'])
    return ('\n'.join(out) + '\n').encode('utf-8')


def content(lock, inventory, cache, engine, version):
    """Every file of the archive: {name: (mode, bytes)}."""
    check_lock(lock, inventory); check_engine(lock, engine)
    commit, stamp = git(engine, 'show', '-s', '--format=%H %cs', 'HEAD').decode().split(); files = {}; sources = {}
    def add(name, data, mode=0o644): require(safe(name) not in files, 'Twice: ' + name); files[name] = (mode, data)
    for c in lock['components']:
        for tree in c['trees']:
            for name, (mode, data) in read_tree(cache, tree).items(): add('sources/%s/%s' % (tree['path'], name), data, mode); sources[tree['path'] + '/' + name] = data
        for row in c.get('files', []): add('sources/' + row['path'], read_file(cache, row))
    for name, data in make_patches(lock, engine, sources, stamp).items(): add(name, data)
    own, rows = own_files(lock, engine)
    for name, data in own.items(): add(name, data)
    add(README, render(lock, inventory, version, commit, stamp, rows))
    files[SUMS] = (0o644, sums(files))
    return files


def sums(files): return ''.join('%s  %s\n' % (digest(data), name) for name, (_, data) in sorted(files.items()) if name != SUMS).encode('utf-8')


def pack(top, files):
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode='w', format=tarfile.GNU_FORMAT) as archive:
        for name in sorted(files):
            member = tarfile.TarInfo(top + '/' + name); member.mode, data = files[name]; member.size = len(data); member.mtime = MTIME
            archive.addfile(member, io.BytesIO(data))
    packed = io.BytesIO()
    with gzip.GzipFile(filename='', fileobj=packed, mode='wb', compresslevel=9, mtime=0) as out: out.write(raw.getvalue())
    return packed.getvalue()


def check_archive(lock, inventory, data, engine=None):
    """The archive has every tree, file, patch and own file of the lock, unchanged, and nothing else."""
    check_lock(lock, inventory); every = read_tar(data, 2 * MAX_TREE); tops = {name.split('/')[0] for name in every}
    require(len(tops) == 1, 'The archive has more than one folder: ' + ', '.join(sorted(tops)[:5])); top = tops.pop()
    files = {name[len(top) + 1:]: value for name, value in every.items()}; left = set(files)
    require(SUMS in files and files[SUMS][1] == sums(files), SUMS + ' is missing, or a file is not the one in it')
    require(README in files, README + ' is missing'); readme = files[README][1].decode('utf-8'); left -= {SUMS, README}
    names = {c['id']: c['name'] for c in inventory['components']}
    for c in lock['components']:
        require('=== %s ===' % names[c['id']] in readme, '%s does not name %s' % (README, c['id']))
        for tree in c['trees']:
            start = 'sources/%s/' % tree['path']; own = {name[len(start):]: value for name, value in files.items() if name.startswith(start)}
            require(own, '%s: its source is missing: %s' % (c['id'], start)); left -= {start + name for name in own}
            require(tree_digest(own) == tree['tree_sha256'], '%s: not the pinned source: %s' % (c['id'], start))
        for row in c.get('files', []):
            name = 'sources/' + row['path']; require(name in files and digest(files[name][1]) == row['sha256'], '%s: its source is missing or changed: %s' % (c['id'], name)); left.discard(name)
    sources = {name[len('sources/'):]: value for name, (_, value) in files.items() if name.startswith('sources/')}
    for row in lock['patches']:
        name = 'patches/' + row['file']; require(name in files, 'Missing: ' + name); left.discard(name)
        text = files[name][1].decode('utf-8'); parts = split_patch(text[text.index('diff --git '):])
        require('members' not in row or set(parts) == set(row['members']), name + ' has other files than the lock')
        for file, part in parts.items(): require(file in sources, name + ' changes a file that is not here: ' + file); sources[file] = patched(file, sources[file], part)
    for row in lock['own_files']:
        name = 'androdos/' + row['file']; require(name in files or 'only_if_named_in' in row, 'Missing: ' + name); left.discard(name)
        require(name not in files or name + '\n' in readme, '%s does not name %s' % (README, name))
    require(not left, 'Files that the lock does not name: ' + ', '.join(sorted(left)[:10]))
    if engine:
        check_engine(lock, engine); own, _ = own_files(lock, engine)
        require({name: value for name, (_, value) in files.items() if name.startswith('androdos/')} == own, 'The files of AndroDos are not those of the engine\'s commit')
        require(git(engine, 'show', '-s', '--format=%H', 'HEAD').decode().strip() in readme, README + ' names another commit of the engine')
    return top, files


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build', action='store_true'); parser.add_argument('--cache', type=Path); parser.add_argument('--output', type=Path)
    parser.add_argument('--check', nargs='?', const='', metavar='FILE'); parser.add_argument('--engine', type=Path)
    parser.add_argument('--version', help='The release (default: AndroDosVersionName of Directory.Build.props)')
    a = parser.parse_args(); require(a.build or a.check is not None, 'Use --build or --check'); lock = load(); inventory = notices.load()
    version = a.version or re.search(r'<AndroDosVersionName>([^<]+)<', (ROOT / 'Directory.Build.props').read_text('utf-8-sig')).group(1)
    needed = check_lock(lock, inventory); check_engine(lock, a.engine or ROOT)
    print('%d shipped components under licences that ask for source: %s' % (len(needed), ', '.join(i + (' (needs none)' if any(row['id'] == i for row in lock['not_required']) else '') for i in needed)))
    done = []
    if a.build:
        require(a.cache and a.output, '--build needs --cache and --output'); a.cache.mkdir(parents=True, exist_ok=True)
        files = content(lock, inventory, a.cache, a.engine or ROOT, version)
        data = pack('AndroDos-%s-third-party-sources' % version, files); check_archive(lock, inventory, data, a.engine or ROOT)
        a.output.parent.mkdir(parents=True, exist_ok=True); a.output.write_bytes(data); done.append((a.output, data))
    if a.check:
        data = Path(a.check).read_bytes(); check_archive(lock, inventory, data, a.engine); done.append((a.check, data))
    for path, data in done:
        _, files = check_archive(lock, inventory, data)
        for folder in ('sources', 'patches', 'androdos'):
            own = {name: value for name, value in files.items() if name.startswith(folder + '/')}; print('  %-9s %5d files %10d bytes' % (folder, len(own), sum(len(d) for _, d in own.values())))
        print('%s  %s: %d files, %d bytes' % (digest(data), Path(path).name, len(files), len(data)))


if __name__ == '__main__': main()
