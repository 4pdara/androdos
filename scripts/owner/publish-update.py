"""Offer a published AndroDos version to installed managers (services/report-relay,
"Updates"). The owner runs it on their own PC after the release was published:

    python scripts/owner/publish-update.py --tag v0.2.0-beta.12

It needs, on that PC only: `gh` signed in (the repository may be private),
wrangler signed in, OpenSSL 3 (Git for Windows has it), the update signing key
(%USERPROFILE%\\androdos-update-signing-key.pem) and the relay's admin token
(%USERPROFILE%\\androdos-report-admin-token.txt). Neither secret is printed.

Steps: download the release's Setup and SHA256SUMS.txt; require the digest to
be the one release-alpha.yml pins; require the key to be the one the manager
accepts (UpdateManifest.ProductKeys); store the Setup in R2; sign and store
the manifest; read both back through the relay as a manager does.

    python scripts/owner/publish-update.py --github

does the same in release-alpha.yml after a release, for the version pinned
there and without the owner's PC. The job runs in the GitHub environment
"update-signing", which only main may use, and gets from it
UPDATE_SIGNING_KEY (the same key), R2_ACCESS_KEY_ID and R2_SECRET_ACCESS_KEY
(an R2 token for this bucket alone) and R2_ACCOUNT_ID. It stores both objects
in R2 itself, so it needs neither wrangler nor the relay's admin token, and
checks the signature with the key the manager accepts before it stores it. Then
it removes older Setups from R2, all but the one before.

build() and sign() are also used by scripts/update-windows-tests.py, with a
key of the test's own.
"""
import argparse, base64, datetime, hashlib, json, os, re, shutil, subprocess, sys, tempfile, urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RELAY = 'https://androdos-report-relay.androdos.workers.dev'
BUCKET = 'androdos-reports'


def require(ok, message):
    if not ok:
        raise SystemExit('STOPPED: ' + message)


def openssl():
    found = shutil.which('openssl')
    for path in (r'C:\Program Files\Git\mingw64\bin\openssl.exe', r'C:\Program Files\Git\usr\bin\openssl.exe'):
        if not found and Path(path).is_file():
            found = path
    require(found, 'OpenSSL was not found (Git for Windows has it)')
    return found


def public_key(key):
    """The key's raw public half, base64, as the manager and the relay state it."""
    der = subprocess.run([openssl(), 'pkey', '-in', str(key), '-pubout', '-outform', 'DER'], capture_output=True, check=True).stdout
    require(len(der) == 44, 'not an Ed25519 key')
    return base64.b64encode(der[-32:]).decode()


def build(version, published, notes, setup, notes_en=None, notes_fr=None):
    """The payload's exact bytes for one Setup file. "notes" is Hebrew, as managers up to beta 11 expect it; they
    ignore the other two, which later managers show when their language is English or French."""
    setup = Path(setup)
    translated = {name: text for name, text in (('notes_en', notes_en), ('notes_fr', notes_fr)) if text}
    return json.dumps({'product': 'AndroDos', 'version': version, 'published': published, 'notes': notes, **translated,
                       'file': {'name': 'AndroDos-Setup-%s-x64.exe' % version, 'bytes': setup.stat().st_size,
                                'sha256': hashlib.sha256(setup.read_bytes()).hexdigest()}}, ensure_ascii=False).encode('utf-8')


def sign(payload, key):
    with tempfile.TemporaryDirectory() as folder:
        source, target = Path(folder) / 'payload', Path(folder) / 'signature'
        source.write_bytes(payload)
        subprocess.run([openssl(), 'pkeyutl', '-sign', '-inkey', str(key), '-rawin', '-in', str(source), '-out', str(target)],
                       capture_output=True, check=True)
        signature = target.read_bytes()
    require(len(signature) == 64, 'unexpected signature length')
    return json.dumps({'schema': 'androdos-update/1', 'payload': base64.b64encode(payload).decode(),
                       'signature': base64.b64encode(signature).decode()})


def verify(envelope, accepted):
    """The signature holds with the key in the manager's source: what the relay checks when it is given a manifest."""
    d = json.loads(envelope)
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        (folder / 'payload').write_bytes(base64.b64decode(d['payload']))
        (folder / 'signature').write_bytes(base64.b64decode(d['signature']))
        # An Ed25519 SubjectPublicKeyInfo is this prefix and the raw key.
        (folder / 'key').write_bytes(bytes.fromhex('302a300506032b6570032100') + base64.b64decode(accepted))
        done = subprocess.run([openssl(), 'pkeyutl', '-verify', '-pubin', '-keyform', 'DER', '-inkey', str(folder / 'key'), '-rawin',
                               '-in', str(folder / 'payload'), '-sigfile', str(folder / 'signature')], capture_output=True)
    return done.returncode == 0


def r2(path, *options, endpoint=None):
    """One request to the bucket (R2's S3 interface). curl reads the credentials from its standard input: they are in no command line."""
    account, user, secret = (os.environ[k].strip() for k in ('R2_ACCOUNT_ID', 'R2_ACCESS_KEY_ID', 'R2_SECRET_ACCESS_KEY'))
    require(re.fullmatch('[0-9a-f]{32}', account) and re.fullmatch('[0-9A-Za-z]+', user) and re.fullmatch('[0-9A-Za-z]+', secret),
            'an R2 secret does not look like one (R2_ACCOUNT_ID, R2_ACCESS_KEY_ID, R2_SECRET_ACCESS_KEY)')
    url = '%s/%s%s' % (endpoint or 'https://%s.r2.cloudflarestorage.com' % account, BUCKET, path)
    done = subprocess.run(['curl', '--config', '-', '--silent', '--show-error', '--fail-with-body', '--retry', '3', '--max-time', '900',
                           '--aws-sigv4', 'aws:amz:auto:s3', *options, url],
                          input='user = "%s:%s"\n' % (user, secret), text=True, capture_output=True)
    require(done.returncode == 0, 'R2 refused %s: %s %s' % (path, done.stderr.strip(), done.stdout.strip()[:500]))
    return done.stdout


def put(name, source, kind, endpoint=None):
    r2('/' + name, '--upload-file', str(source), '--header', 'Content-Type: ' + kind,
       '--header', 'x-amz-content-sha256: ' + hashlib.sha256(Path(source).read_bytes()).hexdigest(), endpoint=endpoint)


def order(name):
    """A Setup's version as numbers; a final version comes after its betas. None for anything else."""
    m = re.fullmatch(r'updates/files/AndroDos-Setup-(\d+)\.(\d+)\.(\d+)(?:-beta\.(\d+))?-x64\.exe', name)
    return m and tuple(int(x) if x else 1 << 30 for x in m.groups())


def superfluous(names, offered):
    """Setups to remove from R2: all but the offered one and the newest before it, for whoever is downloading that one.
    Newer ones than the offered are not touched."""
    older = sorted((n for n in names if order(n) and order(n) < order(offered)), key=order)
    return older[:-1]


def clean(offered, endpoint=None):
    """Older Setups stay on the releases page; the relay needs none of them (owner's decision, 23 December 2026)."""
    listed = r2('?list-type=2&prefix=updates%2Ffiles%2F', endpoint=endpoint)
    names = re.findall('<Key>([^<]*)</Key>', listed)
    require(offered in names, 'the offered Setup is not in the list')
    for name in superfluous(names, offered):
        r2('/' + name, '--request', 'DELETE', endpoint=endpoint)
        print('Removed from the update server:', name)


def github_key(folder):
    """The key from the environment's secret, as a file only this user reads. A paste that lost its line breaks or its
    BEGIN and END lines is the same key. What is wrong with another one is told by its shape, never its text."""
    text = os.environ['UPDATE_SIGNING_KEY']
    body = re.sub(r'[\s\ufeff\u200b-\u200f\u202a-\u202e]', '', re.sub(r'-+\s*(BEGIN|END)[A-Z ]*-+', '', text).strip().strip('"\''))
    require(re.fullmatch('MC4CAQAwBQYDK2VwBCIEI[0-9A-Za-z+/]{43}', body),
            'UPDATE_SIGNING_KEY is not the private key as in the file: %d lines, BEGIN line %s, END line %s, %d characters between them (64 expected)%s'
            % (len(text.strip().splitlines()), 'BEGIN' in text, 'END' in text, len(body),
               ', it is the public key' if 'PUBLIC' in text or body.startswith('MCowBQYDK2Vw') else ', it looks like the path of the file' if '.pem' in text else ''))
    key = Path(folder) / 'key.pem'
    key.touch(mode=0o600)
    key.write_text('-----BEGIN PRIVATE KEY-----\n%s\n-----END PRIVATE KEY-----\n' % body, encoding='ascii')
    return key


def product_keys():
    return re.search(r'ProductKeys = \[([^\]]*)\]', (ROOT / 'src/AndroDos.Core/Updates.cs').read_text(encoding='utf-8')).group(1)


def check(endpoint=None):
    """The secrets of the environment update-signing: each is there and does its work. Offers nothing and prints no value."""
    problems = ['%s is missing' % n for n in ('UPDATE_SIGNING_KEY', 'R2_ACCOUNT_ID', 'R2_ACCESS_KEY_ID', 'R2_SECRET_ACCESS_KEY')
                if not os.environ.get(n, '').strip()]
    with tempfile.TemporaryDirectory() as folder:
        if os.environ.get('UPDATE_SIGNING_KEY', '').strip():
            try:
                key = github_key(folder)
                public = public_key(key)
                require('"%s"' % public in product_keys(), 'UPDATE_SIGNING_KEY is a key, but not the one the manager accepts')
                require(verify(sign(b'a check, not an update', key), public), 'the signature does not hold')
                print('UPDATE_SIGNING_KEY: the key the manager accepts, and it signs')
            except (subprocess.CalledProcessError, UnicodeEncodeError):
                problems.append('UPDATE_SIGNING_KEY is not a private key as in the file (with its BEGIN and END lines)')
            except SystemExit as problem:
                problems.append(str(problem))
        if not any('R2_' in p for p in problems):
            name, text = 'updates/signing-check.txt', Path(folder) / 'check.txt'
            text.write_text('written and removed by the check of the secrets', encoding='utf-8')
            try:
                put(name, text, 'text/plain', endpoint)
                listed = '<Key>%s</Key>' % name in r2('?list-type=2&prefix=updates%2F', endpoint=endpoint)
                r2('/' + name, '--request', 'DELETE', endpoint=endpoint)
                require(listed and '<Key>%s</Key>' % name not in r2('?list-type=2&prefix=updates%2F', endpoint=endpoint), 'R2 does not list or remove a file')
                print('R2: a small file was stored, listed and removed')
            except SystemExit as problem:
                problems.append(str(problem))
    for problem in problems:
        print('::error::' + problem)
    require(not problems, '%d problem(s)' % len(problems))
    print('ALL FOUR SECRETS WORK')


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--tag')
    p.add_argument('--github', action='store_true', help='in release-alpha.yml: secrets from the environment, the pinned tag')
    p.add_argument('--key', default=str(Path.home() / 'androdos-update-signing-key.pem'))
    p.add_argument('--token-file', default=str(Path.home() / 'androdos-report-admin-token.txt'))
    p.add_argument('--wrangler', default=r'C:\dev\tools\wrangler\node_modules\.bin\wrangler.cmd')
    p.add_argument('--check', action='store_true', help='only check the secrets of the GitHub environment')
    a = p.parse_args()
    if a.check:
        return check()
    workflow = (ROOT / '.github/workflows/release-alpha.yml').read_text(encoding='utf-8')
    if a.github:
        if not os.environ.get('UPDATE_SIGNING_KEY', '').strip():
            print('::warning::The release is out, but the program does not offer it: UPDATE_SIGNING_KEY is not set in the environment update-signing')
            return
        a.tag = a.tag or re.search(r'TAG: (\S+)', workflow).group(1)
    require(a.tag, '--tag is missing')
    require(re.fullmatch(r'v\d+\.\d+\.\d+(-beta\.\d+)?', a.tag), 'the tag looks like v0.2.0-beta.12')
    version = a.tag[1:]
    name = 'AndroDos-Setup-%s-x64.exe' % version
    pin = re.search(r'DESKTOP_SETUP_SHA256: ([0-9a-f]{64})', workflow)
    require(re.search(r'TAG: %s\s' % re.escape(a.tag), workflow) and 'DESKTOP_SETUP: ' + name in workflow and pin,
            'release-alpha.yml does not pin %s; update this checkout of main first' % a.tag)
    accepted = product_keys()
    notes, english, french = ((ROOT / 'docs/update-notes' / ('%s.%s.txt' % (version, language))).read_text(encoding='utf-8').strip()
                              for language in ('he', 'en', 'fr'))
    require(max(map(len, (notes, english, french))) <= 4000, 'the notes are longer than the manager accepts')
    with tempfile.TemporaryDirectory() as folder:
        if a.github:
            a.key = github_key(folder)
        else:
            token = Path(a.token_file).read_text(encoding='utf-8-sig').strip()
        key = public_key(a.key)
        require('"%s"' % key in accepted, 'this is not the key the manager accepts')
        subprocess.run(['gh', 'release', 'download', a.tag, '--repo', '4pdara/androdos', '--pattern', name, '--dir', folder], check=True)
        setup = Path(folder) / name
        digest = hashlib.sha256(setup.read_bytes()).hexdigest()
        require(digest == pin.group(1), 'the published Setup is not the pinned one: ' + digest)
        print('Setup matches its pin:', digest)
        if a.github:
            put('updates/files/' + name, setup, 'application/octet-stream')
        else:
            subprocess.run([a.wrangler, 'r2', 'object', 'put', '%s/updates/files/%s' % (BUCKET, name), '--file', str(setup),
                            '--content-type', 'application/octet-stream', '--remote'], check=True,
                           env={**os.environ, 'CI': '1', 'WRANGLER_SEND_METRICS': 'false', 'WRANGLER_HIDE_BANNER': 'true'})
        envelope = sign(build(version, datetime.date.today().isoformat(), notes, setup, english, french), a.key)
        require(verify(envelope, key), 'the signature does not hold')
    agent = {'User-Agent': 'AndroDos/publish-update'}
    with urllib.request.urlopen(urllib.request.Request(RELAY + '/v1/update/file/' + name, headers=agent), timeout=600) as r:
        h = hashlib.sha256()
        for chunk in iter(lambda: r.read(1 << 20), b''):
            h.update(chunk)
    require(h.hexdigest() == digest, 'the relay serves another file')
    print('The relay serves the same file')
    if a.github:
        with tempfile.TemporaryDirectory() as folder:
            manifest = Path(folder) / 'manifest.json'
            manifest.write_text(envelope, encoding='utf-8')
            put('updates/manifest.json', manifest, 'application/json')
        print('Manifest stored')
    else:
        request = urllib.request.Request(RELAY + '/v1/update', data=envelope.encode(), method='PUT',
                                         headers={**agent, 'Authorization': 'Bearer ' + token, 'Content-Type': 'application/json'})
        with urllib.request.urlopen(request, timeout=60) as r:
            print('Manifest stored:', r.read().decode())
    with urllib.request.urlopen(urllib.request.Request(RELAY + '/v1/update?after-publish', headers=agent), timeout=60) as r:
        require(r.read().decode() == envelope, 'the relay still serves another manifest (try again in five minutes)')
    print('DONE: managers will offer', version)
    if a.github:
        try:
            clean('updates/files/' + name)
        except SystemExit as problem:  # the update is out; an old file that stays harms nobody
            print('::warning::Old Setups were not removed from the update server:', problem)


if __name__ == '__main__':
    main()
