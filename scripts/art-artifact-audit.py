#!/usr/bin/env python3
"""Audit/replay one pinned successful AndroDos Linux x64 CI artifact; never rebuild."""
import argparse
import base64
import hashlib
import importlib.util
import json
import os
from pathlib import Path, PurePosixPath
import platform
import re
import shutil
import stat
import struct
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile

sys.dont_write_bytecode = True
REPO = Path(__file__).resolve().parents[1]
REPOSITORY = '4pdara/androdos'
SOURCE_COMMIT = '9c6e89bfcbfc99a2aca3944d4235d3c19eb7e2c4'
RUN = 46855893612
ARTIFACT = 15593183034
ARTIFACT_NAME = 'art-vm-linux-x64-trusted-fixture'
ARCHIVE_SIZE = 42875038
ARCHIVE_SHA = 'e37accc33f1f38790bddab6077876e35696be505c74df452b11c2df727b9fff0'
ARCHIVE_LIMIT = 64 * 1024 * 1024
EXPANDED_LIMIT = 512 * 1024 * 1024
ORDER = ('core-oj', 'core-libart', 'okhttp', 'bouncycastle', 'apache-xml', 'core-icu4j', 'conscrypt')
RUNTIME = set(('androidio art artpalette-system icu icu_jni icui18n icuuc javacore nativebridge '
               'nativehelper nativeloader openjdk openjdkjvm sigchain unwindstack').split())
FOUNDATION = set('artbase artpalette artpalette-system base dexfile log profile ziparchive'.split())
API = 'https://api.github.com/repos/' + REPOSITORY


def need(ok, message):
    if not ok:
        raise ValueError(message)


def sha(path):
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(chunk)
    return h.hexdigest()


def safe(value):
    need(isinstance(value, str) and 0 < len(value) <= 4096, 'Invalid path length')
    need(not any(c in value for c in ('\\', '\0', ':')), 'Forbidden path character')
    p = PurePosixPath(value)
    need(not p.is_absolute() and p.as_posix() == value and
         all(x not in ('', '.', '..') for x in value.split('/')), 'Noncanonical path')
    return value


def regular(root, relative):
    p = root
    for part in safe(relative).split('/'):
        p = p / part
        need(not p.is_symlink(), 'Symlink input: ' + relative)
    need(p.is_file() and stat.S_ISREG(p.stat().st_mode), 'Missing regular file: ' + relative)
    return p


def pairs(items):
    result = {}
    for key, value in items:
        need(key not in result, 'Duplicate JSON key')
        result[key] = value
    return result


def parse(data):
    return json.loads(data, object_pairs_hook=pairs,
                      parse_constant=lambda value: (_ for _ in ()).throw(ValueError('Nonfinite JSON')))


def read_json(path):
    need(path.stat().st_size <= 32 * 1024 * 1024, 'Oversize JSON')
    return parse(path.read_bytes())


def check(root, row, relative=None):
    p = regular(root, relative or row['file'])
    need(type(row.get('bytes')) is int and 0 <= row['bytes'] <= EXPANDED_LIMIT, 'Invalid file size evidence')
    need(p.stat().st_size == row['bytes'] and sha(p) == row['sha256'], 'File hash/size mismatch: ' + str(p))
    return p


def check_hash(path, expected):
    need(isinstance(expected, str) and re.fullmatch('[0-9a-f]{64}', expected), 'Invalid SHA256 evidence')
    need(sha(path) == expected, 'SHA256 mismatch: ' + str(path))
    return path


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


OPENER = urllib.request.build_opener(NoRedirect())


def api(path):
    req = urllib.request.Request(API + path, headers={
        'Authorization': 'Bearer ' + os.environ['GITHUB_TOKEN'],
        'Accept': 'application/vnd.github+json', 'X-GitHub-Api-Version': '2022-11-28'})
    with OPENER.open(req, timeout=30) as response:
        need(response.status == 200, 'GitHub API did not return 200')
        data = response.read(4 * 1024 * 1024 + 1)
    need(len(data) <= 4 * 1024 * 1024, 'Oversize API response')
    return parse(data)


def download(destination):
    # Obtain only the server-provided signed redirect, without forwarding its API Authorization.
    req = urllib.request.Request(API + '/actions/artifacts/' + str(ARTIFACT) + '/zip',
        headers={'Authorization': 'Bearer ' + os.environ['GITHUB_TOKEN'],
                 'Accept': 'application/vnd.github+json', 'X-GitHub-Api-Version': '2022-11-28'})
    try:
        response = OPENER.open(req, timeout=30)
    except urllib.error.HTTPError as error:
        need(error.code in (301, 302, 303, 307, 308), 'Artifact API download failed')
        url = error.headers.get('Location', '')
        error.close()
    else:
        response.close()
        raise ValueError('Artifact API did not provide its expected signed redirect')
    for _ in range(5):
        parsed = urllib.parse.urlsplit(url)
        host = parsed.hostname or ''
        need(parsed.scheme == 'https' and not parsed.username and not parsed.password and
             parsed.port in (None, 443) and
             (host.endswith('.blob.core.windows.net') or host.endswith('.actions.githubusercontent.com') or
              host == 'objects.githubusercontent.com'), 'Unapproved artifact storage redirect')
        try:
            response = OPENER.open(urllib.request.Request(url, headers={'Accept': 'application/zip'}), timeout=60)
        except urllib.error.HTTPError as error:
            need(error.code in (301, 302, 303, 307, 308), 'Artifact storage download failed')
            url = urllib.parse.urljoin(url, error.headers.get('Location', ''))
            error.close()
            continue
        total = 0
        with response, destination.open('xb') as stream:
            need(response.status == 200, 'Artifact storage did not return 200')
            length = response.headers.get('Content-Length')
            if length is not None:
                need(int(length) == ARCHIVE_SIZE, 'Artifact download length changed')
            while True:
                block = response.read(1024 * 1024)
                if not block:
                    break
                total += len(block)
                need(total <= ARCHIVE_LIMIT and total <= ARCHIVE_SIZE, 'Artifact download size exceeded')
                stream.write(block)
        need(total == ARCHIVE_SIZE and sha(destination) == ARCHIVE_SHA, 'Pinned artifact archive mismatch')
        return
    raise ValueError('Too many artifact storage redirects')


def extract(archive, destination):
    destination.mkdir()
    with zipfile.ZipFile(archive) as z:
        members = z.infolist()
        need(0 < len(members) <= 20000, 'ZIP member count exceeded')
        seen, declared, kinds = set(), 0, {}
        for member in members:
            need(member.orig_filename == member.filename, 'ZIP filename decoding/truncation mismatch')
            raw = member.filename
            relative = safe(raw[:-1] if raw.endswith('/') else raw)
            folded = relative.casefold()
            need(folded not in seen, 'Duplicate/case-colliding ZIP member')
            seen.add(folded)
            mode = member.external_attr >> 16
            kind = stat.S_IFMT(mode)
            need(not member.flag_bits & 1 and kind in (0, stat.S_IFREG, stat.S_IFDIR),
                 'Encrypted/link/special ZIP member')
            need(not kind or (kind == stat.S_IFDIR) == member.is_dir(), 'ZIP type/name mismatch')
            need(member.compress_type in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED), 'Unexpected ZIP compression')
            need(0 <= member.file_size <= EXPANDED_LIMIT, 'Invalid ZIP member size')
            declared += member.file_size
            need(declared <= EXPANDED_LIMIT, 'ZIP expanded size exceeded')
            kinds[folded] = member.is_dir()
        for member in members:
            relative = member.filename.rstrip('/')
            for ancestor in PurePosixPath(relative).parents:
                if str(ancestor) != '.':
                    need(kinds.get(str(ancestor).casefold(), True), 'ZIP file/parent collision')
        actual = 0
        for member in members:
            target = destination / member.filename.rstrip('/')
            if member.is_dir():
                need(member.file_size == 0, 'Directory ZIP member contains bytes')
                target.mkdir(parents=True, exist_ok=True)
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            size = 0
            with z.open(member) as source, target.open('xb') as output:
                while True:
                    block = source.read(1024 * 1024)
                    if not block:
                        break
                    size += len(block)
                    actual += len(block)
                    need(size <= member.file_size and actual <= EXPANDED_LIMIT, 'Actual ZIP decompression exceeded')
                    output.write(block)
            need(size == member.file_size, 'ZIP actual size mismatch')
        return {'members': len(members), 'expanded_bytes': actual}


def load_helper(path, module_name):
    spec = importlib.util.spec_from_file_location(module_name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def elf_header(path, dso=True):
    with path.open('rb') as stream:
        data = stream.read(20)
    need(len(data) == 20 and data[:7] == b'\x7fELF\x02\x01\x01', 'Not ELF64 little-endian version 1')
    kind, machine = struct.unpack_from('<HH', data, 16)
    need(machine == 62 and kind in ((3,) if dso else (2, 3)), 'Unexpected ELF machine/type')


def stage(source, destination, executable=False):
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, destination)
    need(sha(source) == sha(destination), 'Relocation changed file bytes')
    destination.chmod(0o755 if executable else 0o644)
    return destination


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', required=True)
    parser.add_argument('--wait-seconds', type=int, default=0)
    args = parser.parse_args()
    requested = Path(args.output).absolute()
    need(not requested.exists() and not requested.is_symlink(), 'Output must be fresh')
    output = requested.resolve()
    need(not REPO.is_relative_to(output), 'Output may not contain the checkout')
    need(not any(c in str(output) for c in '\n\r:;"$'), 'Unsafe output path')
    output.mkdir(parents=True)
    audit = {'status': 'failed', 'vm_created': False, 'java_executed': False,
             'source_commit': SOURCE_COMMIT, 'source_run': RUN, 'source_artifact': ARTIFACT,
             'scope': 'Exact trusted Linux x64 artifact metadata verification and JNI fixture replay',
             'arbitrary_apk_supported': False, 'apk_executed': False, 'android_activity_started': False,
             'windows_runtime': False, 'appcontainer': False, 'public_beta_ready': False,
             'runtime_app_image_path_exercised': False, 'commands': []}
    try:
        need(platform.system() == 'Linux' and platform.machine().lower() == 'x86_64', 'Linux x64 required')
        need(0 <= args.wait_seconds <= 3600, 'Invalid completion wait budget')
        need(os.environ.get('GITHUB_TOKEN'), 'GITHUB_TOKEN with actions:read is required')
        deadline = time.monotonic() + args.wait_seconds
        while True:
            run = api('/actions/runs/' + str(RUN))
            need(run.get('id') == RUN and run.get('head_sha') == SOURCE_COMMIT and
                 run.get('head_branch') == 'codex/art-vm-bootstrap' and run.get('path') == '.github/workflows/art-vm.yml' and
                 run.get('repository', {}).get('full_name') == REPOSITORY and
                 run.get('head_repository', {}).get('full_name') == REPOSITORY, 'Source workflow binding mismatch')
            if run.get('status') == 'completed':
                need(run.get('conclusion') == 'success', 'Source workflow did not succeed')
                break
            need(time.monotonic() < deadline, 'Source workflow is not completed')
            time.sleep(min(10, max(0, deadline - time.monotonic())))
        (output / 'source-run.json').write_text(json.dumps(run, indent=2) + '\n')
        metadata = api('/actions/runs/' + str(RUN) + '/artifacts?per_page=100')
        matches = [x for x in metadata['artifacts'] if x.get('name') == ARTIFACT_NAME]
        need(len(matches) == 1, 'Missing/ambiguous source artifact')
        artifact = matches[0]
        need(artifact.get('id') == ARTIFACT and artifact.get('expired') is False and
             artifact.get('size_in_bytes') == ARCHIVE_SIZE <= ARCHIVE_LIMIT and
             artifact.get('digest') == 'sha256:' + ARCHIVE_SHA and
             artifact.get('workflow_run', {}).get('id') == RUN and
             artifact.get('workflow_run', {}).get('head_sha') == SOURCE_COMMIT, 'Artifact metadata binding mismatch')
        (output / 'source-artifact.json').write_text(json.dumps(artifact, indent=2) + '\n')
        download(output / 'upstream.zip')
        audit['archive'] = {'bytes': ARCHIVE_SIZE, 'sha256': sha(output / 'upstream.zip')}
        extracted = output / 'extracted'
        audit['zip'] = extract(output / 'upstream.zip', extracted)
        result = extracted / 'art-vm-result'
        source = read_json(regular(result, 'report.json'))
        audit['source_report_sha256'] = sha(result / 'report.json')
        need(source.get('status') == 'real-art-java-executed-and-negative-tested', 'Source runtime acceptance failed')
        for key in ('vm_created', 'java_executed', 'zero_init_verified', 'compiler_linked', 'elf_hardening_verified'):
            need(source.get(key) is True, 'Source evidence missing: ' + key)
        need(source.get('automatic_stack_initialization') == 'zero', 'Source zero-init contract missing')
        for key in ('apk_executed', 'android_activity_started', 'windows_runtime', 'appcontainer', 'arbitrary_apk_supported',
                    'runtime_app_image_path_exercised'):
            need(source.get(key) is False, 'Source scope mismatch: ' + key)
        # Authenticate helper source against the exact source commit, before any import.
        for relative in ('scripts/art-vm-build.py', 'scripts/art-vm-elf.py'):
            local = regular(REPO, relative)
            remote = api('/contents/' + relative + '?ref=' + SOURCE_COMMIT)
            need(remote.get('encoding') == 'base64' and
                 base64.b64decode(remote['content']) == local.read_bytes(), 'Checkout helper differs from source commit')
        need(source.get('builder_sha256') == sha(REPO / 'scripts/art-vm-build.py'), 'Recorded driver hash mismatch')
        profiles = source['inputs']['repository_profiles']
        need(len(profiles) == 9, 'Incomplete source profile evidence')
        for relative, expected in profiles.items():
            check_hash(regular(REPO, relative), expected)
        bundle = source['configuration_bundle']
        names = set()
        for row in bundle:
            name = safe(row['file'])
            need('/' not in name and name.casefold() not in names, 'Invalid frozen bundle member')
            names.add(name.casefold())
            path = check(result / 'configuration', row)
            checkout = REPO / ('scripts/art-vm-elf.py' if name == 'elf-verifier.py' else 'art/vm/' + name)
            need(path.read_bytes() == regular(checkout.parent, checkout.name).read_bytes(), 'Frozen configuration differs from checkout')
        check_hash(regular(result, 'configuration/elf-verifier.py'), source['elf_verifier_sha256'])
        need(source['elf_verifier_sha256'] == sha(REPO / 'scripts/art-vm-elf.py'), 'Frozen verifier hash mismatch')
        driver = load_helper(REPO / 'scripts/art-vm-build.py', 'trusted_art_driver')
        elf = load_helper(REPO / 'scripts/art-vm-elf.py', 'trusted_art_elf')
        driver.validate_probe(source['probe'])
        driver.validate_palette_smoke(source['palette_backend']['priority_smoke'])
        need(source['palette_backend']['priority_smoke_passed'] is True, 'Source palette acceptance missing')
        need(driver.verify_compile_contract(result / 'build', read_json(REPO / 'art/vm/build-contract.json')) ==
             source['native_compilation_contract'], 'Compile database provenance mismatch')
        fixture_root = extracted / 'art-vm-fixtures'
        java_root = extracted / 'art-vm-java'
        foundation_root = extracted / 'art-vm-foundation'
        fixture = read_json(check_hash(regular(fixture_root, 'manifest.json'), source['inputs']['fixture_manifest_sha256']))
        need(fixture.get('official_apk_v2_verified') is True and
             fixture.get('certificate_sha256') == source['inputs']['fixture_certificate_sha256'], 'Fixture signing evidence mismatch')
        for row in fixture['sources']:
            check_hash(regular(REPO / 'samples/art-java', row['file']), row['sha256'])
        apk_row = next(x for x in fixture['files'] if x['file'] == 'java-fixture.apk')
        apk = check(fixture_root, apk_row)
        check_hash(apk, source['app_classpath']['sha256'])
        java = read_json(check_hash(regular(java_root, 'java-build-report.json'), source['inputs']['java_report_sha256']))
        need(java.get('status') == 'passed' and java.get('runtime_api_stubs') is False, 'Invalid Java build evidence')
        need(java['builder_sha256'] == sha(regular(REPO, 'scripts/art-vm-java.py')), 'Java builder provenance mismatch')
        need(tuple(x['name'] for x in source['java_libraries']) == ORDER and
             tuple(x['name'] for x in java['libraries']) == ORDER, 'Wrong seven-jar bootclasspath')
        need(all(x['all_javac_classes_retained'] is True for x in java['libraries']), 'Original Java class retention failed')
        need([(x['file'], x['bytes'], x['sha256']) for x in java['libraries']] ==
             [(x['file'], x['bytes'], x['sha256']) for x in source['java_libraries']], 'Java report disagreement')
        foundation = read_json(regular(foundation_root, 'compact-report.json'))
        need(foundation.get('status') == 'host-dex-and-profile-linked-and-tested' and
             foundation.get('aconfig_mode') == 'production' and foundation.get('automatic_stack_initialization') == 'zero',
             'Foundation acceptance contract failed')
        need([(x['file'], x['bytes'], x['sha256']) for x in foundation['libraries']] ==
             [(x['file'], x['bytes'], x['sha256']) for x in source['foundation_libraries']], 'Foundation report disagreement')
        runtime_rows, foundation_rows = source['libraries'], source['foundation_libraries']
        need(len(runtime_rows) == 15 and {x['file'] for x in runtime_rows} ==
             {'build/lib' + x + '.so' for x in RUNTIME}, 'Unexpected runtime library set')
        need(len(foundation_rows) == 8 and {x['file'] for x in foundation_rows} ==
             {'build/lib' + x + '.so' for x in FOUNDATION}, 'Unexpected foundation library set')
        need({x.name for x in (result / 'build').glob('*.so')} ==
             {'lib' + x + '.so' for x in RUNTIME}, 'Unrecorded runtime DSO')
        need({x.name for x in (foundation_root / 'build').glob('*.so')} ==
             {'lib' + x + '.so' for x in FOUNDATION}, 'Unrecorded foundation DSO')
        logs = source['commands']
        need(len(logs) == 40 and len({x['label'] for x in logs}) == 40, 'Expected forty unique original commands')
        original_log_count = 0
        for command in logs:
            expected = 2 if command['label'] in ('vm-negative-missing', 'vm-negative-corrupted') else 0
            need(command.get('exit_code') == expected and not command.get('error'), 'Original command exit mismatch')
            for stream in ('stdout', 'stderr'):
                row = command[stream]
                need(safe(row['file']).startswith('logs/'), 'Unsafe original log location')
                check(result, row)
                original_log_count += 1
        need(original_log_count == 80, 'Incomplete original raw logs')
        audit['original_raw_stream_logs_verified'] = original_log_count
        # Relocate only verified runtime inputs; preserve extracted original reports and bytes.
        replay = output / 'replay'
        replay.mkdir()
        watched = {}
        dso_paths = []
        for group, root, rows in (('runtime', result, runtime_rows), ('foundation', foundation_root, foundation_rows)):
            for row in rows:
                original = check(root, row)
                elf_header(original)
                relative = ('build/' if group == 'runtime' else 'foundation/build/') + original.name
                staged = stage(original, replay / relative)
                watched[relative] = row['sha256']
                dso_paths.append(staged)
        bcp = []
        for row in source['java_libraries']:
            need(row['file'] == 'bootclasspath/' + row['name'] + '.jar', 'Unexpected boot jar path')
            path = stage(check(java_root, row), replay / 'java' / row['file'])
            watched[path.relative_to(replay).as_posix()] = row['sha256']
            bcp.append(str(path))
        for filename, expected in (('vm-probe', source['probe_sha256']),
                                   ('palette_vm_smoke', source['palette_backend']['priority_smoke_sha256'])):
            path = check_hash(regular(result, 'build/' + filename), expected)
            elf_header(path, dso=False)
            staged = stage(path, replay / 'build' / filename, executable=True)
            watched[staged.relative_to(replay).as_posix()] = expected
        backend = regular(replay, 'build/libartpalette-system.so')
        check_hash(backend, source['palette_backend']['sha256'])
        check_hash(regular(result, source['palette_backend']['source']), source['palette_backend']['source_sha256'])
        worker = source['managed_worker']
        worker_path = stage(check_hash(regular(result, worker['file']), worker['sha256']), replay / 'managed-worker.jar')
        check_hash(regular(REPO, worker['source']), worker['source_sha256'])
        check_hash(regular(result, 'managed-worker/ManagedWorker.java'), worker['source_sha256'])
        watched['managed-worker.jar'] = worker['sha256']
        staged_apk = stage(apk, replay / 'java-fixture.apk')
        watched['java-fixture.apk'] = apk_row['sha256']
        icu = source['icu_data']
        staged_icu = stage(check(result, icu), replay / 'runtime/i18n/etc/icu/icudt76l.dat')
        watched[staged_icu.relative_to(replay).as_posix()] = icu['sha256']
        env = {'PATH': '/usr/bin:/bin', 'LANG': 'C', 'LC_ALL': 'C', 'TZ': 'UTC'}
        for variable, relative in (('ANDROID_DATA', 'data'), ('ANDROID_TZDATA_ROOT', 'tzdata'),
                                  ('ANDROID_I18N_ROOT', 'i18n'), ('ANDROID_ROOT', 'system'), ('ART_ROOT', 'art')):
            path = replay / 'runtime' / relative
            path.mkdir(parents=True, exist_ok=True)
            env[variable] = str(path)
        env['ANDROID_ART_ROOT'] = env['ART_ROOT']
        for relative in ('runtime/data/dalvik-cache/x86_64', 'runtime/system/framework', 'runtime/system/lib64',
                         'runtime/art/javalib', 'runtime/art/lib64', 'home', 'tmp'):
            (replay / relative).mkdir(parents=True, exist_ok=True)
        env.update(HOME=str(replay / 'home'), TMPDIR=str(replay / 'tmp'),
                   LD_LIBRARY_PATH=str(replay / 'build') + ':' + str(replay / 'foundation/build'))
        commands = driver.Commands(replay, audit)
        commands.run('readelf-version', ['/usr/bin/readelf', '--version'], env=env, timeout=30)
        audit['elf_hardening'] = []
        for path in dso_paths:
            stdout, _ = commands.run('elf-' + path.relative_to(replay).as_posix().replace('/', '-'),
                ['/usr/bin/readelf', '--wide', '--program-headers', '--dynamic', path], env=env, timeout=30)
            row = elf.verify(stdout.decode('utf-8', 'strict'), path.relative_to(replay).as_posix())
            row['sha256'] = sha(path)
            audit['elf_hardening'].append(row)
        need(len(audit['elf_hardening']) == 23, 'Incomplete repeated ELF verification')
        stdout, _ = commands.run('palette-replay', [replay / 'build/palette_vm_smoke'], env=env, timeout=30)
        smoke = parse(stdout)
        driver.validate_palette_smoke(smoke)
        audit['palette'] = smoke
        boot = ':'.join(bcp)
        positive = str(staged_apk) + ':' + str(worker_path)
        stdout, stderr = commands.run('vm-positive-replay', [replay / 'build/vm-probe', boot, positive], env=env, timeout=120)
        probe = parse(stdout)
        driver.validate_probe(probe)
        audit['loaded_libart'] = driver.validate_origin(stderr, replay / 'build/libart.so')
        audit['probe'] = probe
        missing = replay / 'missing-app.apk'
        need(not missing.exists(), 'Missing replay fixture unexpectedly exists')
        _, stderr = commands.run('vm-missing-replay',
            [replay / 'build/vm-probe', boot, str(missing) + ':' + str(worker_path)], env=env, timeout=120, expected=2)
        driver.validate_origin(stderr, replay / 'build/libart.so')
        dex_row = next(x for x in fixture['files'] if x['file'] == 'classes.dex')
        with zipfile.ZipFile(staged_apk) as z:
            info = z.getinfo('classes.dex')
            need(info.file_size == dex_row['bytes'] <= 4 * 1024 * 1024, 'Unexpected fixture DEX size')
            with z.open(info) as stream:
                dex = stream.read(dex_row['bytes'] + 1)
        need(len(dex) == dex_row['bytes'] and hashlib.sha256(dex).hexdigest() == dex_row['sha256'] and
             dex.startswith(b'dex\n'), 'Fixture DEX hash/header mismatch')
        bad = replay / 'generated-corrupted-app.jar'
        with zipfile.ZipFile(bad, 'x', compression=zipfile.ZIP_STORED) as z:
            z.writestr(zipfile.ZipInfo('classes.dex', (1980, 1, 1, 0, 0, 0)), b'BAD!' + dex[4:])
        audit['generated_negative'] = {'file': bad.name, 'sha256': sha(bad),
            'semantics': 'Original DEX with first four bytes BAD!, ZIP_STORED; new deterministic ZIP timestamp',
            'original_zip_bytes_reproduced': False}
        _, stderr = commands.run('vm-corrupt-replay',
            [replay / 'build/vm-probe', boot, str(bad) + ':' + str(worker_path)], env=env, timeout=120, expected=2)
        driver.validate_origin(stderr, replay / 'build/libart.so')
        for relative, expected in watched.items():
            check_hash(regular(replay, relative), expected)
        audit['before_after_input_hashes'] = watched
        audit['replay_exit_codes'] = [0, 0, 2, 2]
        audit['verified_counts'] = {'runtime_libraries': 15, 'foundation_libraries': 8, 'boot_jars': 7,
                                   'source_commands': 40, 'source_raw_logs': 80, 'repeated_elf_checks': 23}
        audit.update(status='verified-and-replayed', vm_created=True, java_executed=True)
        return 0
    except Exception as error:
        audit['error'] = str(error)
        print(str(error), file=sys.stderr)
        return 1
    finally:
        (output / 'report.json').write_text(json.dumps(audit, indent=2) + '\n')
        print(json.dumps(audit, indent=2))


if __name__ == '__main__':
    raise SystemExit(main())
