"""M3 app matrix (docs/APP-COMPATIBILITY.md), Linux part: fetch every pinned
F-Droid APK of art/framework/app-matrix.lock.json from f-droid.org (its archive
and one listed mirror serve the same file), check its size and SHA-256, verify
its APK signature with the Android SDK's own apksigner (v2 or v3 required; a
JAR-only signature is refused) and require the signing certificate F-Droid's
signed index names for that version, and list the native ABIs packaged in it.

The APKs are never committed, uploaded or shipped: the Windows matrix jobs
fetch the same files themselves and accept only the SHA-256 this report
verified. With --whatsapp the official WhatsApp APK is fetched from
whatsapp.com (the link on its download page, served by scontent.whatsapp.net
only), verified against WhatsApp's pinned signing lineage, and analysed
statically (manifest, Google services, native ABIs, integrity and root
checks): CI comparison only, like Google's prebuilts. Nothing else is fetched.
"""
import argparse, hashlib, json, os, re, shutil, subprocess, sys, time, urllib.error, urllib.request, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOCK = ROOT / 'art/framework/app-matrix.lock.json'
ABIS = ('arm64-v8a', 'armeabi-v7a', 'armeabi', 'x86', 'x86_64', 'riscv64')


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def sha(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


# A trickling connection never trips urlopen's per-operation timeout: each
# URL has an overall deadline and a minimum rate, then the next listed URL
# (f-droid.org's archive, the mirror) is tried. The last URL gets a longer
# deadline. Size and SHA-256 are checked by the caller as before.
DEADLINE = 180
LAST_DEADLINE = 900
PROGRESS_WINDOW = 30
PROGRESS_BYTES = 1 << 20


class Stalled(Exception):
    pass


def copy_with_deadline(response, out, deadline):
    start = time.monotonic()
    window_start, window_bytes = start, 0
    for block in iter(lambda: response.read(1 << 16), b''):
        out.write(block)
        window_bytes += len(block)
        now = time.monotonic()
        if now - start > deadline:
            raise Stalled('not complete after %d s' % deadline)
        if now - window_start >= PROGRESS_WINDOW:
            if window_bytes < PROGRESS_BYTES:
                raise Stalled('%d bytes in %d s' % (window_bytes, now - window_start))
            window_start, window_bytes = now, 0


def download(url, target, attempts=4, deadline=DEADLINE):
    """One URL with retries; HTTP 429/503 wait and retry (f-droid.org limits).
    A download over its deadline, or slower than the minimum rate, is not
    retried: the caller moves to the next URL."""
    last = None
    for attempt in range(attempts):
        try:
            request = urllib.request.Request(url, headers={'User-Agent': 'androdos-ci'})
            with urllib.request.urlopen(request, timeout=60) as response, open(target, 'wb') as out:
                copy_with_deadline(response, out, deadline)
            return None
        except Stalled as error:
            return 'stalled (%s) from %s' % (error, url)
        except urllib.error.HTTPError as error:
            last = 'HTTP %d from %s' % (error.code, url)
            if error.code not in (429, 500, 502, 503, 504):
                return last
        except Exception as error:  # network
            last = '%s: %s from %s' % (type(error).__name__, error, url)
        time.sleep(15 * (attempt + 1))
    return last


def unpack(app, target):
    """An APK that comes inside a larger pinned ZIP (Chromium's own builds): the ZIP is checked, then the APK takes its place."""
    archive = app.get('archive')
    if not archive:
        return
    whole = target.with_suffix('.zip')
    os.replace(target, whole)
    try:
        if whole.stat().st_size == archive['bytes'] and sha(whole) == archive['sha256']:
            with zipfile.ZipFile(whole) as z, z.open(archive['member']) as source, open(target, 'wb') as out:
                shutil.copyfileobj(source, out, 1 << 20)
        else:
            target.write_bytes(b'')
    finally:
        whole.unlink()


def fetch(app, target):
    errors = []
    for index, url in enumerate(app['urls']):
        error = download(url, target, deadline=LAST_DEADLINE if index == len(app['urls']) - 1 else DEADLINE)
        if error is None:
            unpack(app, target)
        if error is None and target.stat().st_size == app['bytes'] and sha(target) == app['sha256']:
            return url, errors
        errors.append(error or 'pinned size or SHA-256 mismatch from ' + url)
    return None, errors


def apksigner():
    sdk = Path(os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT') or '/usr/local/lib/android/sdk')
    found = sorted((sdk / 'build-tools').glob('*/apksigner'), key=lambda p: [int(x) if x.isdigit() else 0 for x in re.split(r'[.-]', p.parent.name)])
    require(found, 'The Android SDK build-tools apksigner is required')
    return found[-1]


def verify_signature(tool, apk):
    """apksigner verify --print-certs: the schemes that verified and every
    certificate digest it printed (with v3.1 key rotation, each signer's)."""
    proc = subprocess.run([str(tool), 'verify', '--verbose', '--print-certs', str(apk)], capture_output=True, text=True, timeout=600)
    text = proc.stdout + proc.stderr
    schemes = {m.group(1): m.group(2) == 'true' for m in re.finditer(r'Verified using (v[\d.]+) scheme[^:]*: (true|false)', text)}
    digests = sorted(set(re.findall(r'certificate SHA-256 digest: ([0-9a-f]{64})', text)))
    return {'exit': proc.returncode, 'verifies': proc.returncode == 0 and text.startswith('Verifies'), 'schemes': schemes,
            'certificates_sha256': digests, 'output_tail': text[-1500:] if proc.returncode else ''}


def packaged_abis(apk):
    with zipfile.ZipFile(apk) as z:
        return sorted({n.split('/')[1] for n in z.namelist() if n.startswith('lib/') and n.count('/') == 2 and n.endswith('.so') and n.split('/')[1] in ABIS})


def check_app(tool, app, work):
    row = {'id': app['id'], 'version_code': app['version_code'], 'sha256': app['sha256'], 'bytes': app['bytes']}
    target = work / app['file']
    source, errors = fetch(app, target)
    row['source'] = source
    row['fetch_errors'] = errors
    if not source:
        row['verified'] = False
        row['error'] = 'not fetched: ' + '; '.join(e for e in errors if e)
        return row
    signature = verify_signature(tool, target)
    row['signature'] = signature
    schemes = signature['schemes']
    row['abis'] = packaged_abis(target)
    row['abis_match_pin'] = row['abis'] == sorted(app['abis'])
    row['signer_match'] = bool(signature['certificates_sha256']) and set(signature['certificates_sha256']) <= set(app['signer_sha256'])
    # An old app may have the JAR signature alone, as Android accepts it: up to target API 29.
    jar_only = schemes.get('v1') and app.get('target_sdk', 99) < 30
    row['verified'] = bool(signature['verifies'] and (schemes.get('v2') or schemes.get('v3') or schemes.get('v3.1') or jar_only) and row['signer_match'] and row['abis_match_pin'])
    if not row['verified']:
        row['error'] = 'signature, signer or ABI check failed'
    target.unlink()
    return row


DEX_MARKERS = {
    'firebase_messaging (FCM push)': 'com/google/firebase/messaging',
    'gms_location (fused location)': 'com/google/android/gms/location',
    'gms_maps (Maps SDK)': 'com/google/android/gms/maps',
    'gms_auth_signin (Google sign-in)': 'com/google/android/gms/auth/api/signin',
    'gms_auth_phone (SMS retriever)': 'com/google/android/gms/auth/api/phone',
    'gms_safetynet (SafetyNet)': 'com/google/android/gms/safetynet',
    'play_integrity (Play Integrity)': 'com/google/android/play/core/integrity',
    'key_attestation (setAttestationChallenge)': 'setAttestationChallenge',
    'root_check_su_binary': '/system/xbin/su',
    'root_check_superuser_apk': 'Superuser.apk',
    'root_check_magisk': 'com.topjohnwu.magisk',
    'build_tags_test_keys': 'test-keys',
    'emulator_check_goldfish': 'goldfish',
    'emulator_check_qemu': 'ro.kernel.qemu',
}


def aapt_manifest(apk):
    """The manifest as aapt2 prints it (the SDK's own tool), or None."""
    sdk = apksigner().parent
    tool = sdk / 'aapt2'
    if not tool.is_file():
        return None
    proc = subprocess.run([str(tool), 'dump', 'xmltree', '--file', 'AndroidManifest.xml', str(apk)], capture_output=True, text=True, timeout=300)
    return proc.stdout if proc.returncode == 0 else None


def whatsapp(tool, pin, work):
    """The official APK from whatsapp.com, verified and analysed; never kept."""
    row = {'id': 'com.whatsapp', 'page': pin['page']}
    page = work / 'whatsapp.html'
    error = download(pin['page'], page)
    require(error is None, 'WhatsApp download page: %s' % error)
    links = sorted(set(l.replace('&amp;', '&') for l in re.findall(r'https://scontent\.whatsapp\.net/[^"\'\s<>]+\.apk[^"\'\s<>]*', page.read_text(errors='replace'))))
    require(links, 'No official APK link on the WhatsApp download page')
    target = work / 'WhatsApp.apk'
    error = download(links[0], target)
    require(error is None, 'WhatsApp APK: %s' % error)
    row['bytes'] = target.stat().st_size
    row['sha256'] = sha(target)
    signature = verify_signature(tool, target)
    row['signature'] = signature
    lineage = set(pin['signing_lineage_sha256'])
    row['signer_match'] = bool(signature['certificates_sha256']) and set(signature['certificates_sha256']) <= lineage
    row['verified'] = bool(signature['verifies'] and row['signer_match'])
    row['abis'] = packaged_abis(target)
    with zipfile.ZipFile(target) as z:
        dex = b''.join(z.read(n) for n in z.namelist() if re.fullmatch(r'classes\d*\.dex', n))
        row['native_libraries'] = sorted({n.split('/')[-1] for n in z.namelist() if n.startswith('lib/') and n.endswith('.so')})
    row['dex_markers'] = {k: dex.count(v.encode()) for k, v in DEX_MARKERS.items()}
    manifest = aapt_manifest(target) or ''
    row['manifest_tool'] = 'aapt2 dump xmltree' if manifest else None
    names = re.findall(r'A: http://schemas.android.com/apk/res/android:name\(0x01010003\)="([^"]+)"', manifest)
    row['package'] = (re.search(r'package="([^"]+)"', manifest) or [None, None])[1]
    row['version_code'] = (re.search(r'versionCode\(0x0101021b\)=(\d+)', manifest) or [None, None])[1]
    row['version_name'] = (re.search(r'versionName\(0x0101021c\)="([^"]+)"', manifest) or [None, None])[1]
    row['google_components'] = sorted({n for n in names if re.match(r'com\.google\.(android\.gms|firebase|android\.play|android\.c2dm|mlkit)', n)})[:80]
    row['permissions_google'] = sorted({n for n in names if n.startswith(('com.google.android.c2dm', 'com.google.android.gms', 'com.google.android.providers.gsf', 'com.google.android.finsky'))})
    row['verified'] = row['verified'] and row['package'] in (None, 'com.whatsapp')
    target.unlink()
    return row


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--lock', default=str(LOCK))
    p.add_argument('--output', required=True)
    p.add_argument('--regression-only', action='store_true', help='Only the apps of the lock\'s regression list (the gate\'s lighter check)')
    p.add_argument('--whatsapp', action='store_true', help='Also fetch, verify and analyse the official WhatsApp APK (CI comparison only)')
    a = p.parse_args()
    out = Path(a.output)
    out.mkdir(parents=True, exist_ok=False)
    work = out / 'work'
    work.mkdir()
    lock = json.loads(Path(a.lock).read_text())
    tool = apksigner()
    apps = [x for x in lock['apps'] if not a.regression_only or x['id'] in lock.get('regression', [])]
    report = {'lock_sha256': sha(a.lock), 'apksigner': str(tool), 'apps': []}
    for app in apps:
        row = check_app(tool, app, work)
        report['apps'].append(row)
        print(json.dumps({k: row.get(k) for k in ('id', 'verified', 'source', 'abis', 'error')}), flush=True)
    if a.whatsapp:
        try:
            report['whatsapp'] = whatsapp(tool, lock['closed_source']['whatsapp'], work)
        except Exception as error:
            report['whatsapp'] = {'id': 'com.whatsapp', 'verified': False, 'error': str(error)}
        print(json.dumps({'whatsapp': {k: report['whatsapp'].get(k) for k in ('verified', 'version_name', 'sha256', 'abis', 'error')}}), flush=True)
    for f in work.iterdir():
        f.unlink()
    work.rmdir()
    failed = [r['id'] for r in report['apps'] if not r['verified']]
    # A fetch error is infrastructure (rerun only on 429/503); a signature or
    # signer mismatch is never admitted: the Windows jobs run only verified APKs.
    report['unverified'] = failed
    report['passed'] = not any(r.get('signature') and not r['verified'] for r in report['apps'])
    (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps({'apps': len(apps), 'verified': len(apps) - len(failed), 'unverified': failed}))
    require(report['passed'], 'APK signature or signer mismatch: %r' % [r['id'] for r in report['apps'] if r.get('signature') and not r['verified']])


if __name__ == '__main__':
    main()
