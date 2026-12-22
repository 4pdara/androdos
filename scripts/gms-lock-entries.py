"""M4 (docs/GOOGLE-SERVICES.md): print the entries of art/google/gms-inputs.lock.json
for a folder of files the owner delivered, to be read and confirmed with the owner
before they are committed. Reads the files only; the folder must lie outside the
repository, and nothing is copied, uploaded or written to the lock.

It decides nothing about who signed a package: it prints the certificates that
apksigner finds, and the owner compares them with what Google published to the
partner. A file that does not verify with a v2 or later signature is refused."""
import argparse, importlib.util, json, re, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('gms_fetch', ROOT / 'scripts/gms-fetch.py')
fetch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fetch)
ANDROID = 36
NAMES = {'com.google.android.gms': 'GmsCore', 'com.google.android.gsf': 'GoogleServicesFramework', 'com.android.vending': 'Phonesky'}
# android:sharedUserId, android:sharedUserMaxSdkVersion, android:persistent
SHARED_USER, SHARED_USER_MAX, PERSISTENT = '0x0101000b', '0x0101064d', '0x0101000d'


def manifest(aapt2, apk):
    out = subprocess.run([str(aapt2), 'dump', 'xmltree', '--file', 'AndroidManifest.xml', str(apk)], capture_output=True, text=True, timeout=300, check=True).stdout
    element = None
    facts = {'split': '', 'user': None, 'until': 0, 'persistent': False}
    for line in out.splitlines():
        match = re.match(r'\s*E: (\S+)', line)
        if match:
            element = match.group(1)
        value = re.search(r'\)?="?([^"]*)"?', line.split('A:', 1)[1]) if 'A:' in line else None
        value = value.group(1).split(' ')[0] if value else ''
        if element == 'manifest' and 'A:' in line:
            if re.search(r'A: package=', line):
                facts['package'] = value
            elif re.search(r'A: split=', line):
                facts['split'] = value
            elif 'versionCode(0x0101021b)' in line:
                facts['version'] = int(value, 0)
            elif 'versionCodeMajor(0x01010576)' in line:
                facts['major'] = int(value, 0)
            elif SHARED_USER in line:
                facts['user'] = value
            elif SHARED_USER_MAX in line:
                facts['until'] = int(value, 0)
        elif element == 'application' and 'A:' in line and PERSISTENT in line:
            facts['persistent'] = value in ('true', '0xffffffff', '-1')
    return facts


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('folder', type=Path, help='the delivered files, outside the repository')
    folder = ap.parse_args().folder
    if not fetch.outside_repo(folder):
        sys.exit('The folder must be outside the repository, so licensed files are never committed')
    signer = fetch.apksigner()
    packages, configuration, base = [], [], {}
    for apk in sorted(folder.glob('*.apk')):
        signature = fetch.verify_signature(signer, apk)
        if not signature['verifies'] or not any(signature['schemes'][s] for s in ('v2', 'v3', 'v3.1')):
            sys.exit('%s does not verify with a v2 or later signature' % apk.name)
        facts = manifest(signer.parent / 'aapt2', apk)
        shared = facts['user'] if facts['user'] and (facts['until'] == 0 or facts['until'] >= ANDROID) else None
        if not facts['split']:
            base[facts['package']] = {'user': shared or facts['package'], 'persistent': facts['persistent']}
        packages.append({'file': apk.name, 'package': facts['package'], 'version_code': facts.get('major', 0) << 32 | facts['version'],
                         'bytes': apk.stat().st_size, 'sha256': fetch.sha(apk), 'signer_sha256': signature['certificates_sha256'],
                         'directory': 'priv-app/' + NAMES.get(facts['package'], facts['package'])})
    for row in packages:
        if row['package'] not in base:
            sys.exit('%s: the base APK of %s is not there' % (row['file'], row['package']))
        row.update(base[row['package']])
    for xml in sorted(folder.glob('*.xml')):
        text = xml.read_text(encoding='utf-8', errors='replace')
        kind = 'permissions' if '<permissions' in text else 'default-permissions' if '<exceptions' in text else 'sysconfig'
        configuration.append({'file': xml.name, 'path': 'etc/%s/%s' % (kind, xml.name), 'bytes': xml.stat().st_size, 'sha256': fetch.sha(xml)})
    entries = {'packages': packages, 'configuration': configuration}
    problems = fetch.check_lock(entries)
    if problems:
        sys.exit('\n'.join(problems))
    print(json.dumps(entries, indent=2))


if __name__ == '__main__':
    main()
