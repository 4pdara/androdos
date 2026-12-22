#!/usr/bin/env python3
"""THIRD-PARTY-NOTICES.txt: the open source components that AndroDos ships, with their licences.

packaging/third-party-notices.lock.json is the inventory: every component (name, version, source,
SPDX licence, notes) and where each licence text comes from (URL at the pinned revision, SHA-256).
packaging/THIRD-PARTY-NOTICES.txt is generated from it; both are committed.

  (no option)               Checks the committed text, offline: it must be exactly what the inventory
                            gives, every licence text must have its pinned SHA-256, and every source
                            that a lock file or a project of the product names must be covered.
  --fetch --cache DIR       Downloads the licence texts into DIR and checks their SHA-256.
  --build --cache DIR       Writes the text again, only from DIR (no network).
  --pin --cache DIR         Records the SHA-256 of texts that have none yet (after adding a component).
  --install-manifest FILE   Also: every file of an engine install manifest belongs to a component or to AndroDos.
  --published DIR           Also: every library of the published manager (its *.deps.json) is covered, and
                            THIRD-PARTY-NOTICES.txt is there, unchanged.
"""
import argparse, base64, fnmatch, hashlib, html.parser, io, json, re, subprocess, sys, tarfile, time, urllib.error, urllib.parse, urllib.request, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOCK = ROOT / 'packaging/third-party-notices.lock.json'
TEXT = ROOT / 'packaging/THIRD-PARTY-NOTICES.txt'
COMPONENT = '=== COMPONENT '
LICENCE = '=== LICENCE TEXT '
COPYRIGHT_LINES = 30
# Copyright lines of the licence documents themselves and of their "how to apply" examples.
LICENCE_OWN_LINES = r'\[yyyy\]|\{yyyy\}|<year>|\[dates of|year name of author|(?:1989, 1991|1991, 1999|2007|2009) Free Software Foundation, Inc'
PRODUCTS = {'engine': 'AndroDos Engine', 'manager': 'AndroDos (the manager)', 'setup': 'the AndroDos installers'}


def require(condition, message):
    if not condition: raise SystemExit('third-party-notices: ' + message)


def digest(data): return hashlib.sha256(data).hexdigest()


class PlainText(html.parser.HTMLParser):
    """The text of an HTML page, a line per block (for licences that are only published as a page)."""
    BLOCKS = {'p', 'div', 'h1', 'h2', 'h3', 'h4', 'h5', 'h6', 'li', 'br', 'tr', 'table', 'ul', 'ol'}

    def __init__(self): super().__init__(); self.parts = []; self.skip = 0

    def handle_starttag(self, tag, attrs):
        if tag in ('script', 'style', 'head'): self.skip += 1
        elif tag in self.BLOCKS: self.parts.append('\n')

    def handle_endtag(self, tag):
        if tag in ('script', 'style', 'head'): self.skip -= 1
        elif tag in self.BLOCKS: self.parts.append('\n')

    def handle_data(self, data):
        if not self.skip: self.parts.append(re.sub(r'\s+', ' ', data))


def plain(entry, data):
    """The text as it is printed: UTF-8, LF, without trailing spaces or empty lines around it."""
    if entry.get('format') == 'html':
        page = PlainText(); page.feed(data.decode(entry.get('charset', 'utf-8')))
        text = re.sub(r'\n[ \n]*\n', '\n\n', re.sub(r' *\n *', '\n', re.sub(r' +', ' ', ''.join(page.parts))))
    else:
        try: text = data.decode('utf-8-sig')
        except UnicodeDecodeError: text = data.decode('iso-8859-1')
    text = text.replace('\r\n', '\n').replace('\r', '\n').replace('\f', '\n')
    text = '\n'.join(line.rstrip() for line in text.split('\n'))
    if 'from' in entry: require(text.count(entry['from']) >= 1, entry['id'] + ': the start mark is not in the text'); text = text[text.index(entry['from']):]
    if 'to' in entry: require(entry['to'] in text, entry['id'] + ': the end mark is not in the text'); text = text[:text.index(entry['to']) + len(entry['to'])]
    return text.strip('\n') + '\n'


# ---------------------------------------------------------------- Inputs

def download(url):
    for attempt in range(6):
        try:
            with urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'third-party-notices'}), timeout=120) as reply: return reply.read()
        except urllib.error.HTTPError as error:
            if error.code in (403, 404) or attempt == 5: raise SystemExit('third-party-notices: %s: HTTP %d' % (url, error.code))
        except OSError as error:
            if attempt == 5: raise SystemExit('third-party-notices: %s: %s' % (url, error))
        time.sleep(3 * (attempt + 1))


def cached(cache, url, fetch):
    path = cache / digest(url.encode())
    if not path.is_file():
        require(fetch, 'Not in the cache (run --fetch first): ' + url)
        data = download(url); path.write_bytes(data)
    return path.read_bytes()


def read_input(cache, entry, fetch=False, pin=False):
    """One licence text from the cache; its pinned hashes are checked, or recorded with pin."""
    data = cached(cache, entry['url'], fetch)
    if entry.get('encoding') == 'base64': data = base64.b64decode(data)
    if 'member' in entry:
        if pin and 'archive_sha256' not in entry: entry['archive_sha256'] = digest(data)
        require(digest(data) == entry['archive_sha256'], 'Another archive: ' + entry['url'])
        if zipfile.is_zipfile(io.BytesIO(data)): data = zipfile.ZipFile(io.BytesIO(data)).read(entry['member'])
        else:
            with tarfile.open(fileobj=io.BytesIO(data)) as archive: data = archive.extractfile(entry['member']).read()
    text = plain(entry, data); own = digest(text.encode())
    if entry.get('format') != 'html':  # A page's markup may change; its text is what is pinned.
        if pin and 'sha256' not in entry: entry['sha256'] = digest(data)
        require(digest(data) == entry['sha256'], 'Another file: %s (%s)' % (entry['id'], entry['url']))
    if pin and 'text_sha256' not in entry: entry['text_sha256'] = own
    require(own == entry['text_sha256'], 'Another text: ' + entry['id'])
    return text


# ---------------------------------------------------------------- The text

def copyright_lines(component, bodies):
    """The component's copyright lines: those given in the inventory, then those of its own licence texts."""
    lines = list(component.get('copyright', []))
    if component.get('copyright_from_texts', True):
        for text_id in component['texts']:
            for line in bodies[text_id].split('\n'):
                line = re.sub(r'\s+', ' ', line.strip(' \t*/#;%-"')).strip()
                line = re.sub(r'(?i)^copyright: (?=copyright)', '', line)
                if re.search(r'(?i)\bcopyright\s*:?\s*(\(c\)|©|\d{4})|\(c\)\s*(copyright\s*)?\d{4}|©\s*(copyright\s*)?\d{4}', line) and not re.search(LICENCE_OWN_LINES, line) and len(line) < 240:
                    if line not in lines: lines.append(line)
    if len(lines) > COPYRIGHT_LINES: lines = lines[:COPYRIGHT_LINES] + ['(and the further copyright lines in the licence text)']
    return lines


def wrap(text, width=100, indent=''):
    out = []
    for paragraph in text.split('\n'):
        line = ''
        for word in paragraph.split(' '):
            if line and len(line) + 1 + len(word) > width - len(indent): out.append(indent + line); line = word
            else: line = line + ' ' + word if line else word
        out.append((indent + line).rstrip())
    return out


def render(lock, bodies):
    """The whole notices text. bodies: licence text by its id in the inventory."""
    numbers = {}; order = []  # Identical texts are printed once.
    for component in lock['components']:
        for text_id in component['texts']:
            own = lock_text(lock, text_id)['text_sha256']
            if own not in numbers: numbers[own] = 'T%03d' % (len(numbers) + 1); order.append(text_id)
    number = lambda text_id: numbers[lock_text(lock, text_id)['text_sha256']]
    out = list(lock['introduction']) + ['']
    out += ['Components', '----------']
    for component in lock['components']:
        out.append('- %s %s: %s' % (component['name'], component['version'], component['spdx']))
    out.append('')
    for component in lock['components']:
        out += [COMPONENT + component['id'] + ' | ' + component['name'] + ' ===', '']
        out.append('Name:      ' + component['name'])
        out.append('Version:   ' + component['version'])
        out.append('Licence:   ' + component['spdx'] + ' (SPDX)')
        out.append('Part of:   ' + ', '.join(PRODUCTS[p] for p in component['products']) + ('; ' + component['since'] if 'since' in component else ''))
        if component.get('where'): out += [('Where:     ' if i == 0 else '           ') + line for i, line in enumerate(wrap(component['where'], 88))]
        out += [('Source:    ' if i == 0 else '           ') + source for i, source in enumerate(component['source'])]
        lines = copyright_lines(component, bodies)
        if lines: out += ['', 'Copyright lines:'] + ['  ' + line for line in lines]
        for note in component.get('notes', []): out += [''] + wrap(note)
        titles = {}
        for text_id in component['texts']: titles.setdefault(number(text_id), []).append(lock_text(lock, text_id)['title'])
        out += ['', 'Licence texts:' + ('' if titles else ' none')]
        for label, names in titles.items(): out += [('  %s  ' % label if i == 0 else ' ' * 8) + line for i, line in enumerate(wrap('; '.join(names), 92))]
        out.append('')
    for text_id in order:
        body = bodies[text_id]
        require(not re.search(r'^(%s|%s)' % (re.escape(COMPONENT), re.escape(LICENCE)), body, re.M), text_id + ' has a line of the notices format')
        out += [LICENCE + number(text_id) + ' ===', '', body]
    return '\n'.join(out).rstrip('\n') + '\n'


def lock_text(lock, text_id): return lock['by_id'][text_id]


def load():
    lock = json.loads(LOCK.read_text('utf-8')); ids = [t['id'] for t in lock['texts']]
    require(len(set(ids)) == len(ids), 'A text id is there twice')
    names = [c['id'] for c in lock['components']]; require(len(set(names)) == len(names), 'A component id is there twice')
    lock['by_id'] = {t['id']: t for t in lock['texts']}
    used = {text_id for c in lock['components'] for text_id in c['texts']}
    require(used == set(ids), 'Texts without a component, or missing: %s' % sorted(used ^ set(ids)))
    for c in lock['components']:
        for key in ('id', 'name', 'version', 'spdx', 'products', 'source', 'texts'): require(c.get(key) or key == 'texts' and c.get('notes'), '%s has no %s' % (c['id'], key))
        require(set(c['products']) <= set(PRODUCTS) and '|' not in c['id'] + c['name'], 'Bad component: ' + c['id'])
    return lock


# ---------------------------------------------------------------- Checks

def committed_bodies(lock, text):
    """The licence texts out of the committed notices, by inventory id; each has its pinned hash."""
    parts = re.split(r'^%s(T\d+) ===\n\n' % re.escape(LICENCE), text, flags=re.M); found = {}
    for body in parts[2::2]: body = body.strip('\n') + '\n'; found[digest(body.encode())] = body
    missing = [t['id'] for t in lock['texts'] if t.get('text_sha256') not in found]
    require(not missing, 'THIRD-PARTY-NOTICES.txt lacks these texts, or they were changed: ' + ', '.join(missing))
    return {t['id']: found[t['text_sha256']] for t in lock['texts']}


def source_of(url):
    """What a URL names: the repository or the package, and its revision if the URL has one."""
    url = urllib.parse.unquote(url.rstrip('/.,;'))
    m = re.match(r'https://((?:android|chromium)\.googlesource\.com/[^+?]+?)(?:\.git)?(?:/\+(?:archive|log|show)?/([0-9a-f]{40}).*)?$', url)
    if m: return m[1].rstrip('/'), m[2]
    m = re.match(r'https://(?:github\.com|raw\.githubusercontent\.com|codeload\.github\.com)/([^/]+/[^/]+?)(?:\.git)?(?:/(?:raw/|blob/|tree/|archive/)?([^/]+).*)?$', url)
    if m: return 'github.com/' + m[1], m[2]
    m = re.match(r'https://api\.nuget\.org/v3-flatcontainer/([^/]+)/([^/]+)/', url)
    if m: return 'nuget.org/' + m[1].lower(), m[2]
    m = re.match(r'https://repo\.maven\.apache\.org/maven2/(.+)/([^/]+)/[^/]+$', url)
    if m: return 'maven/' + m[1], m[2]
    return re.sub(r'^https?://([^/]+).*', r'\1', url), None


def lock_sources(value):
    """Every (source, revision) that a lock file names: project and commit pairs, and URLs."""
    if isinstance(value, dict):
        commit = value.get('commit'); project = value.get('project') or value.get('repository')
        if isinstance(commit, str) and isinstance(project or value.get('url'), str):
            if project and not project.startswith('https://'):
                project = 'github.com/' + project if project == 'apache/commons-cli' else 'android.googlesource.com/' + project
            yield (project if project and not project.startswith('https://') else source_of(project or value['url'])[0]), commit
        elif isinstance(commit, str) and isinstance(value.get('name'), str) and 'files' in value:  # engine/aosp-sources.lock.json
            yield 'android.googlesource.com/platform/' + value['name'], commit
        for item in value.values(): yield from lock_sources(item)
    elif isinstance(value, list):
        for item in value: yield from lock_sources(item)
    elif isinstance(value, str):
        for url in re.findall(r'https?://[^\s"\')]+', value): yield source_of(url)


def repository_files(*patterns):
    listed = subprocess.run(['git', '-C', str(ROOT), 'ls-files', '--cached', '--others', '--exclude-standard', *patterns], capture_output=True, text=True)
    require(listed.returncode == 0, 'git ls-files failed: ' + listed.stderr)
    return sorted(p for p in listed.stdout.splitlines() if p and (ROOT / p).is_file())


def uncovered(lock, files):
    """Sources that the given lock files name and that neither a component nor not_shipped covers."""
    known = {}
    for row in [cover for c in lock['components'] for cover in c.get('covers', [])] + lock['not_shipped']:
        known.setdefault(row['source'], set()).add(row.get('revision'))
    problems = set(); skipped = {row['file'] for row in lock['test_only_locks']}
    for name, content in files:
        if name in skipped: continue
        for source, revision in lock_sources(content):
            if source not in known: problems.add('%s names %s, which the notices do not cover' % (name, source))
            elif revision and None not in known[source] and revision not in known[source]:
                problems.add('%s pins %s at %s; the notices have %s' % (name, source, revision, ', '.join(sorted(known[source]))))
    return sorted(problems)


def check_coverage(lock):
    locks = [p for p in repository_files('*.lock.json') if p != LOCK.relative_to(ROOT).as_posix()]
    require(len(locks) >= 30, 'Only %d lock files were found' % len(locks))
    gone = [row['file'] for row in lock['test_only_locks'] if row['file'] not in locks]
    require(not gone, 'test_only_locks names files that are gone: ' + ', '.join(gone))
    problems = uncovered(lock, [(p, json.loads((ROOT / p).read_text('utf-8'))) for p in locks])
    # NuGet packages of the manager's projects (src/; the test projects are not shipped).
    packages = {name.lower() for c in lock['components'] for name in c.get('nuget', [])}
    projects = repository_files('src/*.csproj', 'Directory.Build.props', 'Directory.Packages.props')
    for project in projects:
        for package in re.findall(r'<PackageReference\s+Include="([^"]+)"', (ROOT / project).read_text('utf-8-sig')):
            if package.lower() not in packages: problems.append('%s uses the package %s, which the notices do not cover' % (project, package))
    # A licence that the build pins itself must be the text that is printed here.
    pins = {}
    def collect(value):
        if isinstance(value, dict):
            if isinstance(value.get('url'), str) and isinstance(value.get('sha256'), str): pins[value['url']] = value['sha256']
            for item in value.values(): collect(item)
        elif isinstance(value, list):
            for item in value: collect(item)
    for p in locks: collect(json.loads((ROOT / p).read_text('utf-8')))
    for text in lock['texts']:
        own = text.get('archive_sha256' if 'member' in text else 'sha256')
        if text['url'] in pins and pins[text['url']] != own: problems.append('%s is pinned with another SHA-256 in the build' % text['url'])
    require(not problems, '\n  '.join(['the notices are not complete:'] + problems))
    return len(locks), len(projects)


def check_install_manifest(lock, path):
    """Every file of the engine's installation is AndroDos' own or belongs to a component."""
    rows = [row['file'].replace('\\', '/') for row in json.loads(Path(path).read_text('utf-8-sig'))['files']]
    globs = [(glob, c['id']) for c in lock['components'] for glob in c.get('files', [])] + [(row['glob'], None) for row in lock['own_files']]
    unknown = [name for name in rows if not any(fnmatch.fnmatchcase(name, glob) for glob, _ in globs)]
    require(rows and not unknown, 'No component for these installed files: ' + ', '.join(unknown[:20]))
    unused = sorted({owner for glob, owner in globs if owner and not any(fnmatch.fnmatchcase(name, glob) for name in rows)})
    return len(rows), unused


def check_published(lock, folder):
    """The published manager: its notices file, and the libraries that its deps.json names."""
    folder = Path(folder); shipped = folder / TEXT.name
    require(shipped.is_file() and shipped.read_bytes() == TEXT.read_bytes(), '%s is missing or changed in %s' % (TEXT.name, folder))
    lists = sorted(folder.glob('*.deps.json')); require(lists, 'No *.deps.json in %s' % folder)
    packages = {name.lower(): c['version'] for c in lock['components'] for name in c.get('nuget', [])}; names = set()
    for deps in lists:
        for library, row in json.loads(deps.read_text('utf-8-sig'))['libraries'].items():
            if row.get('type') == 'project': continue
            name, version = library.split('/'); name = name.lower().removeprefix('runtimepack.'); names.add(name)
            # The SDK takes .NET's newest patch: a warning, so that a patch of Microsoft's does not stop a release.
            if packages.get(name, version) != version: print('WARNING: the manager has %s %s, the notices say %s; update them' % (name, version, packages[name]))
    require(not names - set(packages), 'No component for these libraries of the manager: ' + ', '.join(sorted(names - set(packages))))
    return sorted(names)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--cache', type=Path); parser.add_argument('--fetch', action='store_true'); parser.add_argument('--build', action='store_true')
    parser.add_argument('--pin', action='store_true'); parser.add_argument('--install-manifest', type=Path); parser.add_argument('--published', type=Path)
    a = parser.parse_args(); lock = load()
    if a.fetch or a.build or a.pin:
        require(a.cache, '--cache is required'); a.cache.mkdir(parents=True, exist_ok=True)
        bodies = {t['id']: read_input(a.cache, t, a.fetch or a.pin, a.pin) for t in lock['texts']}
        print('%d licence texts, hashes checked' % len(bodies))
        if a.pin:
            stored = {k: v for k, v in lock.items() if k != 'by_id'}
            LOCK.write_text(json.dumps(stored, indent=1, ensure_ascii=False) + '\n', 'utf-8', newline='\n')
        if a.build or a.pin: TEXT.write_text(render(lock, bodies), 'utf-8', newline='\n')
        if not (a.build or a.pin): return
    require(all('text_sha256' in t for t in lock['texts']), 'Texts without a hash; run --pin')
    raw = TEXT.read_bytes(); require(b'\r' not in raw, 'THIRD-PARTY-NOTICES.txt has CR line ends')
    text = raw.decode('utf-8'); require(render(lock, committed_bodies(lock, text)) == text, 'THIRD-PARTY-NOTICES.txt is not what the inventory gives; run --build')
    locks, projects = check_coverage(lock)
    print('%s: %d components, %d licence texts, %d bytes; %d lock files and %d projects covered' % (
        TEXT.name, len(lock['components']), len({t['text_sha256'] for t in lock['texts']}), len(raw), locks, projects))
    if a.install_manifest:
        count, unused = check_install_manifest(lock, a.install_manifest)
        print('%d installed engine files covered%s' % (count, '; not in this engine: ' + ', '.join(unused) if unused else ''))
    if a.published: print('Published manager covered: ' + ', '.join(check_published(lock, a.published)))


if __name__ == '__main__': main()
