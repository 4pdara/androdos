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


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--tag', required=True)
    p.add_argument('--key', default=str(Path.home() / 'androdos-update-signing-key.pem'))
    p.add_argument('--token-file', default=str(Path.home() / 'androdos-report-admin-token.txt'))
    p.add_argument('--wrangler', default=r'C:\dev\tools\wrangler\node_modules\.bin\wrangler.cmd')
    a = p.parse_args()
    require(re.fullmatch(r'v\d+\.\d+\.\d+(-beta\.\d+)?', a.tag), 'the tag looks like v0.2.0-beta.12')
    version = a.tag[1:]
    name = 'AndroDos-Setup-%s-x64.exe' % version
    workflow = (ROOT / '.github/workflows/release-alpha.yml').read_text(encoding='utf-8')
    pin = re.search(r'DESKTOP_SETUP_SHA256: ([0-9a-f]{64})', workflow)
    require(re.search(r'TAG: %s\s' % re.escape(a.tag), workflow) and 'DESKTOP_SETUP: ' + name in workflow and pin,
            'release-alpha.yml does not pin %s; update this checkout of main first' % a.tag)
    accepted = re.search(r'ProductKeys = \[([^\]]*)\]', (ROOT / 'src/AndroDos.Core/Updates.cs').read_text(encoding='utf-8')).group(1)
    require('"%s"' % public_key(a.key) in accepted, 'this is not the key the manager accepts')
    notes, english, french = ((ROOT / 'docs/update-notes' / ('%s.%s.txt' % (version, language))).read_text(encoding='utf-8').strip()
                              for language in ('he', 'en', 'fr'))
    require(max(map(len, (notes, english, french))) <= 4000, 'the notes are longer than the manager accepts')
    token = Path(a.token_file).read_text(encoding='utf-8-sig').strip()
    with tempfile.TemporaryDirectory() as folder:
        subprocess.run(['gh', 'release', 'download', a.tag, '--repo', '4pdara/androdos', '--pattern', name, '--dir', folder], check=True)
        setup = Path(folder) / name
        digest = hashlib.sha256(setup.read_bytes()).hexdigest()
        require(digest == pin.group(1), 'the published Setup is not the pinned one: ' + digest)
        print('Setup matches its pin:', digest)
        subprocess.run([a.wrangler, 'r2', 'object', 'put', '%s/updates/files/%s' % (BUCKET, name), '--file', str(setup),
                        '--content-type', 'application/octet-stream', '--remote'], check=True,
                       env={**os.environ, 'CI': '1', 'WRANGLER_SEND_METRICS': 'false', 'WRANGLER_HIDE_BANNER': 'true'})
        envelope = sign(build(version, datetime.date.today().isoformat(), notes, setup, english, french), a.key)
    agent = {'User-Agent': 'AndroDos/publish-update'}
    with urllib.request.urlopen(urllib.request.Request(RELAY + '/v1/update/file/' + name, headers=agent), timeout=600) as r:
        h = hashlib.sha256()
        for chunk in iter(lambda: r.read(1 << 20), b''):
            h.update(chunk)
    require(h.hexdigest() == digest, 'the relay serves another file')
    print('The relay serves the same file')
    request = urllib.request.Request(RELAY + '/v1/update', data=envelope.encode(), method='PUT',
                                     headers={**agent, 'Authorization': 'Bearer ' + token, 'Content-Type': 'application/json'})
    with urllib.request.urlopen(request, timeout=60) as r:
        print('Manifest stored:', r.read().decode())
    with urllib.request.urlopen(urllib.request.Request(RELAY + '/v1/update?after-publish', headers=agent), timeout=60) as r:
        require(r.read().decode() == envelope, 'the relay still serves another manifest (try again in five minutes)')
    print('DONE: managers will offer', version)


if __name__ == '__main__':
    main()
