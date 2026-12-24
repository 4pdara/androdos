"""Build ANGLE's libEGL/libGLESv2 (Direct3D 11) for Windows x64 from the pinned source.

Runs on a hosted Windows runner. Uses Chromium's own build (depot_tools, gclient,
GN, the pinned Chromium clang) at the commits in art/framework/angle-inputs.lock.json.
The report records the source and toolchain identity, every build-configuration
replacement and the hash of every output. Building ANGLE is not evidence that
it runs inside the AppContainer; that is a separate Windows check.
"""
import argparse, hashlib, json, os, re, shutil, subprocess, sys, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def require(value, message):
    if not value:
        raise RuntimeError(message)


def run(command, cwd, env, log, timeout=7200):
    started = time.time()
    print('+', command, flush=True)
    with open(log, 'a', encoding='utf-8', errors='replace') as out:
        out.write('\n+ ' + command + '\n')
        out.flush()
        proc = subprocess.run(command, cwd=cwd, env=env, shell=True, stdout=out, stderr=subprocess.STDOUT, timeout=timeout)
    print(f'  exit {proc.returncode} after {time.time() - started:.0f}s', flush=True)
    if proc.returncode:
        print(Path(log).read_text(encoding='utf-8', errors='replace')[-6000:])
    require(proc.returncode == 0, 'Command failed: ' + command)


def capture(command, cwd, env):
    return subprocess.run(command, cwd=cwd, env=env, shell=True, capture_output=True, text=True).stdout.strip()


def git_checkout(url, commit, directory, env, log):
    directory.mkdir(parents=True, exist_ok=True)
    run('git init -q', directory, env, log)
    run(f'git fetch -q --depth 1 {url} {commit}', directory, env, log, 1800)
    run('git checkout -q FETCH_HEAD', directory, env, log)
    head = capture('git rev-parse HEAD', directory, env)
    require(head == commit, f'Pinned commit mismatch: {head} != {commit}')


def newest_sdk():
    kits = Path(os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)')) / 'Windows Kits' / '10'
    versions = []
    for item in (kits / 'Include').iterdir():
        if re.fullmatch(r'10\.0\.\d+\.0', item.name) and (item / 'um' / 'dcomp.h').is_file() and (kits / 'Lib' / item.name / 'um' / 'x64').is_dir():
            versions.append((int(item.name.split('.')[2]), item.name))
    versions.sort()
    require(versions and versions[-1][0] >= 22621, 'Windows SDK 10.0.22621 or newer required')
    return kits, versions[-1][1]


def replace(path, old, new, patches):
    text = path.read_text(encoding='utf-8')
    require(text.count(old) >= 1, f'Expected text not found in {path}: {old}')
    before = hashlib.sha256(text.encode()).hexdigest()
    text = text.replace(old, new)
    path.write_text(text, encoding='utf-8', newline='\n')
    patches.append({'file': str(path.as_posix()), 'old': old, 'new': new, 'original_sha256': before, 'patched_sha256': sha(path)})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--lock', default=str(ROOT / 'art/framework/angle-inputs.lock.json'))
    parser.add_argument('--work', required=True)
    parser.add_argument('--output', required=True)
    args = parser.parse_args()
    require(sys.platform == 'win32', 'ANGLE for Windows is built on Windows')
    lock_path = Path(args.lock).resolve()
    lock = json.loads(lock_path.read_text())
    work = Path(args.work).resolve()
    out = Path(args.output).resolve()
    require(not out.exists(), 'Output directory must not exist')
    work.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True)
    log = out / 'build.log'
    report = {'built': False, 'lock_sha256': sha(lock_path), 'builder_sha256': sha(Path(__file__)), 'angle': lock['angle'],
              'depot_tools': lock['depot_tools'], 'gn_args': lock['gn_args'], 'build_config_patches': [], 'outputs': [], 'headers': []}

    def save():
        (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')

    save()
    try:
        env = dict(os.environ)
        depot = work / 'dt'
        angle = work / 'angle'
        env.update(DEPOT_TOOLS_WIN_TOOLCHAIN='0', DEPOT_TOOLS_UPDATE='0', DEPOT_TOOLS_METRICS='0', GCLIENT_SUPPRESS_GIT_VERSION_WARNING='1',
                   PATH=str(depot) + os.pathsep + env['PATH'])
        run('git config --global core.longpaths true', work, env, log)
        run('git config --global core.autocrlf false', work, env, log)
        run('git config --global core.eol lf', work, env, log)  # ANGLE's .gitattributes: * text=auto
        git_checkout(lock['depot_tools']['url'], lock['depot_tools']['commit'], depot, env, log)
        git_checkout(lock['angle']['url'], lock['angle']['commit'], angle, env, log)
        require(sha(angle / lock['license']['file']) == lock['license']['sha256'], 'ANGLE license changed')
        custom_deps = {name: None for name in lock['skipped_dependencies']}
        (angle / '.gclient').write_text('solutions = ' + repr([{'name': '.', 'url': lock['angle']['url'], 'deps_file': 'DEPS', 'managed': False,
                                                               'custom_deps': custom_deps, 'custom_vars': {}}]) + "\ntarget_os = ['win']\n")
        # depot_tools' gsutil lock races between parallel GCS downloads on
        # Windows (observed), so the sync is serial; a failed pass is retried.
        for attempt, jobs in enumerate([1, 1, 1]):
            try:
                run(f'gclient sync --no-history --shallow --jobs {jobs} --force', angle, env, log, 5400)
                break
            except RuntimeError:
                if attempt == 2:
                    raise
        report['gclient_sync_attempts'] = attempt + 1
        report['gclient_revinfo'] = capture('gclient revinfo', angle, env).splitlines()
        kits, sdk = newest_sdk()
        report['windows_sdk'] = sdk
        patches = report['build_config_patches']
        pinned_sdk = "SDK_VERSION = '10.0.28000.0'"
        for name in ['build/vs_toolchain.py', 'build/toolchain/win/setup_toolchain.py']:
            replace(angle / name, pinned_sdk, f"SDK_VERSION = '{sdk}'", patches)
        # //build defines NTDDI_VERSION=NTDDI_WIN11_BR, a name the older SDK
        # does not define (NTDDI_VERSION would then test as 0): use the newest
        # NTDDI_WIN* the installed SDK's sdkddkver.h defines.
        ddk = (kits / 'Include' / sdk / 'shared' / 'sdkddkver.h').read_text(errors='replace')
        names = re.findall(r'#define\s+(NTDDI_WIN\w+)\s+0x([0-9A-Fa-f]+)', ddk)
        require(names, 'No NTDDI version in the SDK')
        newest = max(names, key=lambda item: int(item[1], 16))[0]
        replace(angle / 'build/config/win/BUILD.gn', '"NTDDI_VERSION=NTDDI_WIN11_BR"', f'"NTDDI_VERSION={newest}"', patches)
        if not (kits / 'Debuggers' / 'x64' / 'dbghelp.dll').is_file():
            replace(angle / 'build/vs_toolchain.py', "('dbghelp.dll', False)", "('dbghelp.dll', True)", patches)
        for patch in lock['source_patches']['files']:
            require((angle / patch['file']).read_text(encoding='utf-8').count(patch['old']) == 1, 'ANGLE source changed: ' + patch['file'])
            replace(angle / patch['file'], patch['old'], patch['new'], patches)
        save()
        (angle / 'out/Release').mkdir(parents=True, exist_ok=True)
        (angle / 'out/Release/args.gn').write_text('\n'.join(lock['gn_args']) + '\n')
        # The pinned GN, ninja and Python from the sync, not depot_tools' wrappers.
        run(r'buildtools\win\gn.exe gen out/Release', angle, env, log, 1800)
        (out / 'args.gn').write_text((angle / 'out/Release/args.gn').read_text())
        run(r'third_party\ninja\ninja.exe -C out/Release ' + ' '.join(lock['targets']), angle, env, log, 7200)
        clang = angle / 'third_party/llvm-build/Release+Asserts/bin/clang-cl.exe'
        report['toolchain'] = {'clang_cl': capture(f'"{clang}" --version', angle, env).splitlines()[:1],
                               'clang_revision': capture(r'third_party\cpython3\host\bin\python3.exe tools/clang/scripts/update.py --print-revision', angle, env),
                               'visual_studio': capture('"%ProgramFiles(x86)%\\Microsoft Visual Studio\\Installer\\vswhere.exe" -latest -property catalog_productDisplayVersion', angle, env),
                               'runner_image': os.environ.get('ImageOS', '') + ' ' + os.environ.get('ImageVersion', '')}
        for name in lock['outputs']:
            source = angle / 'out/Release' / name
            require(source.is_file(), 'Missing ANGLE output: ' + name)
            shutil.copyfile(source, out / name)
            report['outputs'].append({'file': name, 'bytes': source.stat().st_size, 'sha256': sha(out / name)})
        for directory in lock['headers']:
            for file in sorted((angle / directory).rglob('*.h')):
                relative = file.relative_to(angle)
                target = out / relative
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(file, target)
                report['headers'].append({'file': relative.as_posix(), 'sha256': sha(target)})
        shutil.copyfile(angle / 'LICENSE', out / 'LICENSE')
        report['license'] = {'file': 'LICENSE', 'sha256': sha(out / 'LICENSE'), 'name': lock['license']['name']}
        report['built'] = True
    except BaseException as error:
        report['error'] = str(error)
        raise
    finally:
        save()
    print(json.dumps({'built': report['built'], 'outputs': report['outputs']}, indent=1))


if __name__ == '__main__':
    main()
