"""Build the ads fixture (samples/art-ads, docs/ADS.md): an app with Google's
published ad library and Google's own test ads, for the ads gate alone. It is
never published. Gradle is the pinned version, and every library is checked
against samples/art-ads/gradle/verification-metadata.xml."""
import argparse, hashlib, io, json, os, re, shutil, subprocess, urllib.request, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'samples/art-ads'
GRADLE = ('8.14.3', 'bd71102213493060956ec229d946beee57158dbd89d0e62b91bca0fa2c5f3531')
PACKAGE = 'com.androdos.adsfixture'


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def sources():
    """The fixture's own files, without what a build leaves beside them."""
    return [{'file': f.relative_to(SOURCE).as_posix(), 'sha256': sha(f)} for f in sorted(SOURCE.rglob('*'))
            if f.is_file() and not {'.gradle', 'build'} & set(f.relative_to(SOURCE).parts)]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', required=True)
    p.add_argument('--init-script', help='For a machine where Maven Central is reached through a mirror')
    a = p.parse_args()
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    sdk = Path(os.environ.get('ANDROID_HOME', '/usr/local/lib/android/sdk'))
    with urllib.request.urlopen('https://services.gradle.org/distributions/gradle-%s-bin.zip' % GRADLE[0], timeout=300) as response:
        data = response.read()
    if hashlib.sha256(data).hexdigest() != GRADLE[1]:
        raise ValueError('Not the pinned Gradle')
    work = out / 'work'
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        z.extractall(work)
    project = work / 'project'
    shutil.copytree(SOURCE, project, ignore=shutil.ignore_patterns('.gradle', 'build'))
    command = ['java', '-cp', str(next((work / ('gradle-' + GRADLE[0]) / 'lib').glob('gradle-gradle-cli-main-*.jar'))), 'org.gradle.launcher.GradleMain',
               '--no-daemon', '--console=plain', '--dependency-verification', 'strict'] + (['--init-script', str(Path(a.init_script).resolve())] if a.init_script else []) + ['assembleDebug']
    done = subprocess.run(command, cwd=project, capture_output=True, text=True, errors='replace', timeout=1500, env={**os.environ, 'ANDROID_HOME': str(sdk)})
    (out / 'gradle.log').write_text(done.stdout + done.stderr)
    if done.returncode:
        raise RuntimeError('The ads fixture was not built: ' + (done.stdout + done.stderr)[-4000:])
    apk = out / 'ads-fixture.apk'
    shutil.copyfile(project / 'build/outputs/apk/debug/art-ads-debug.apk', apk)
    shutil.rmtree(work)
    tools = sorted((sdk / 'build-tools').glob('*/apksigner'))[-1].parent
    verified = subprocess.run([str(tools / 'apksigner'), 'verify', '--verbose', str(apk)], capture_output=True, text=True, timeout=180)
    if verified.returncode or 'Verified using v2 scheme (APK Signature Scheme v2): true' not in verified.stdout:
        raise RuntimeError('Not signed as it should be: ' + verified.stdout + verified.stderr)
    badging = subprocess.run([str(tools / 'aapt2'), 'dump', 'badging', str(apk)], capture_output=True, text=True, timeout=180, check=True).stdout
    if not re.search(r"^package: name='%s'" % re.escape(PACKAGE), badging, re.M):
        raise ValueError('Another package')
    report = {'package': PACKAGE, 'file': apk.name, 'sha256': sha(apk), 'bytes': apk.stat().st_size, 'official_apk_v2_verified': True, 'gradle': GRADLE[0], 'sources': sources()}
    (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps({k: report[k] for k in ('file', 'sha256', 'bytes')}))


if __name__ == '__main__':
    main()
