"""M4 (docs/GOOGLE-SERVICES.md): fetch the licensed Google packages the owner
delivers privately, and accept each only if it matches art/google/gms-inputs.lock.json.

The source is never in the repository: GMS_SOURCE_URL (a private base URL,
for example a private release or storage folder) and, if it needs one,
GMS_SOURCE_TOKEN (sent as a Bearer token) come from the environment, in CI from
repository secrets. Every file must match its pinned size and SHA-256, verify
with the Android SDK's apksigner using a v2, v3 or v3.1 signature (JAR-only is
refused), and be signed only by the pinned certificates; a configuration file
(*.xml) by its size and SHA-256 alone. Files are written
only to --output, which must lie outside the repository, so a licensed
package can never be committed by accident. Nothing is uploaded or shipped.

With an empty lock (packages not delivered yet) the report says so with
passed: null and the exit code is 0; any mismatch is passed: false and exit 1.
"""
import argparse, hashlib, json, os, re, subprocess, sys, time, urllib.error, urllib.parse, urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOCK = ROOT / 'art/google/gms-inputs.lock.json'
FIELDS = ('file', 'package', 'version_code', 'bytes', 'sha256', 'signer_sha256', 'directory', 'user', 'persistent')
CONFIGURATION_FIELDS = ('file', 'path', 'bytes', 'sha256')


def sha(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def check_lock(lock):
    """The lock's own shape: every entry complete, names plain and unique."""
    problems = []
    names = set()
    for i, p in enumerate(lock.get('packages', [])):
        missing = [k for k in FIELDS if k not in p]
        if missing:
            problems.append('entry %d lacks %s' % (i, ', '.join(missing)))
            continue
        if not re.fullmatch(r'[A-Za-z0-9._-]+\.apk', p['file']) or p['file'] in names:
            problems.append('entry %d: file name must be a plain, unique *.apk name' % i)
        names.add(p['file'])
        if not re.fullmatch(r'[0-9a-f]{64}', p['sha256']):
            problems.append('entry %d: sha256 must be 64 lower-case hex digits' % i)
        if not p['signer_sha256'] or not all(re.fullmatch(r'[0-9a-f]{64}', d) for d in p['signer_sha256']):
            problems.append('entry %d: signer_sha256 must list 64-hex certificate digests' % i)
        if not re.fullmatch(r'(priv-app|app)/[A-Za-z0-9_-][A-Za-z0-9._-]*', p['directory']):
            problems.append('entry %d: directory must be priv-app/NAME or app/NAME' % i)
        if not re.fullmatch(r'[A-Za-z0-9_.]{1,48}', p['user']) or not isinstance(p['persistent'], bool):
            problems.append('entry %d: user must be a package-like name, persistent true or false' % i)
    for i, c in enumerate(lock.get('configuration', [])):
        missing = [k for k in CONFIGURATION_FIELDS if k not in c]
        if missing:
            problems.append('configuration %d lacks %s' % (i, ', '.join(missing)))
            continue
        if not re.fullmatch(r'[A-Za-z0-9._-]+\.xml', c['file']) or c['file'] in names:
            problems.append('configuration %d: file name must be a plain, unique *.xml name' % i)
        names.add(c['file'])
        if not re.fullmatch(r'etc/(permissions|sysconfig|default-permissions)/[A-Za-z0-9_-][A-Za-z0-9._-]*\.xml', c['path']):
            problems.append('configuration %d: path must be under etc/permissions, etc/sysconfig or etc/default-permissions' % i)
        if not re.fullmatch(r'[0-9a-f]{64}', c['sha256']):
            problems.append('configuration %d: sha256 must be 64 lower-case hex digits' % i)
    return problems


def outside_repo(path):
    resolved = path.resolve()
    return resolved != ROOT and ROOT not in resolved.parents


def download(url, target, token, attempts=4):
    last = None
    for attempt in range(attempts):
        try:
            headers = {'User-Agent': 'androdos-ci'}
            if token:
                headers['Authorization'] = 'Bearer ' + token
            with urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=600) as r, open(target, 'wb') as out:
                for block in iter(lambda: r.read(1 << 20), b''):
                    out.write(block)
            return None
        except urllib.error.HTTPError as error:
            last = 'HTTP %d' % error.code
            if error.code not in (429, 500, 502, 503, 504):
                return last
        except Exception as error:
            last = type(error).__name__
        time.sleep(15 * (attempt + 1))
    return last


def apksigner():
    sdk = Path(os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT') or '')
    found = sorted((sdk / 'build-tools').glob('*/apksigner')) if str(sdk) else []
    if not found:
        raise RuntimeError('The Android SDK build-tools apksigner is required (ANDROID_HOME)')
    return found[-1]


def verify_signature(tool, apk):
    proc = subprocess.run([str(tool), 'verify', '--verbose', '--print-certs', str(apk)], capture_output=True, text=True, timeout=600)
    text = proc.stdout + proc.stderr
    schemes = {s: bool(re.search(r'Verified using %s scheme \(.*\): true' % re.escape(s), text)) for s in ('v1', 'v2', 'v3', 'v3.1')}
    return {'verifies': proc.returncode == 0, 'schemes': schemes,
            # The certificate of a source stamp (which store passed the file on) signs nothing here.
            'certificates_sha256': sorted(set(re.findall(r'^(?!.*Source Stamp).*certificate SHA-256 digest: ([0-9a-f]{64})', text, re.M)))}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--output', required=True, type=Path, help='folder outside the repository for the verified files')
    ap.add_argument('--report', required=True, type=Path)
    a = ap.parse_args()
    lock = json.loads(LOCK.read_text())
    report = {'lock': str(LOCK.relative_to(ROOT)), 'android': lock.get('android'), 'abi': lock.get('abi'), 'packages': []}

    def finish(passed, **extra):
        report.update(extra, passed=passed)
        a.report.parent.mkdir(parents=True, exist_ok=True)
        a.report.write_text(json.dumps(report, indent=2) + '\n')
        print(json.dumps({k: report[k] for k in ('passed',) + tuple(extra)}))
        return 0 if passed is not False else 1

    problems = check_lock(lock)
    if problems:
        return finish(False, error='the lock is malformed', problems=problems)
    if not outside_repo(a.output):
        return finish(False, error='--output must be outside the repository, so licensed files are never committed')
    if not lock.get('packages'):
        return finish(None, status='not delivered yet: the lock pins no package')
    base = os.environ.get('GMS_SOURCE_URL', '')
    if not base:
        return finish(False, error='GMS_SOURCE_URL is not set (a repository secret)')
    token = os.environ.get('GMS_SOURCE_TOKEN', '')
    tool = apksigner()
    a.output.mkdir(parents=True, exist_ok=True)
    ok = True
    for p in lock['packages']:
        row = {'file': p['file'], 'package': p['package'], 'version_code': p['version_code']}
        target = a.output / p['file']
        error = download(base.rstrip('/') + '/' + urllib.parse.quote(p['file']), target, token)
        if error:
            row.update(verified=False, error='not fetched: ' + error)
        elif target.stat().st_size != p['bytes'] or sha(target) != p['sha256']:
            row.update(verified=False, error='pinned size or SHA-256 mismatch')
        else:
            sig = verify_signature(tool, target)
            modern = any(sig['schemes'].get(s) for s in ('v2', 'v3', 'v3.1'))
            signer_ok = bool(sig['certificates_sha256']) and set(sig['certificates_sha256']) <= set(p['signer_sha256'])
            row.update(signature=sig, signer_match=signer_ok, verified=bool(sig['verifies'] and modern and signer_ok))
            if not row['verified']:
                row['error'] = 'signature or signer check failed'
        if not row['verified'] and target.exists():
            target.unlink()
        ok = ok and row['verified']
        report['packages'].append(row)
    report['configuration'] = []
    for c in lock.get('configuration', []):
        target = a.output / c['file']
        error = download(base.rstrip('/') + '/' + urllib.parse.quote(c['file']), target, token)
        verified = not error and target.stat().st_size == c['bytes'] and sha(target) == c['sha256']
        if not verified and target.exists():
            target.unlink()
        ok = ok and verified
        report['configuration'].append({'file': c['file'], 'verified': verified, **({} if verified else {'error': error or 'pinned size or SHA-256 mismatch'})})
    rows = report['packages'] + report['configuration']
    return finish(ok, verified=sum(1 for r in rows if r['verified']), pinned=len(rows))


if __name__ == '__main__':
    sys.exit(main())
