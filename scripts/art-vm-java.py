"""Build the seven genuine Android 16 boot jars for an ART host bootstrap.

This reconstructs a documented subset of Soong, not a production Android build.
Only compile-time inputs contain API stubs. Runtime jars contain DEX compiled
from the locked implementation sources, original generators, and resources.
"""
from __future__ import annotations

import argparse
import base64
import concurrent.futures
import gzip
import hashlib
import io
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import time
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[1]
MAX_ARCHIVE = 64 * 1024 * 1024
MAX_EXPANDED = 256 * 1024 * 1024
MAX_MEMBER = 32 * 1024 * 1024


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def canonical(value):
    return json.dumps(value, separators=(',', ':'), ensure_ascii=True).encode()


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + '\n')


def safe_name(name):
    require(isinstance(name, str) and len(name) <= 4096, 'Source path length limit')
    p = PurePosixPath(name)
    require(bool(name) and not p.is_absolute() and '..' not in p.parts and
            '\\' not in name and '\x00' not in name and p.as_posix() == name,
            'Unsafe/noncanonical source member: ' + name)
    return p


def download(url, maximum=MAX_ARCHIVE):
    for attempt in range(3):
        try:
            with urllib.request.urlopen(url, timeout=50) as response:
                data = response.read(maximum + 1)
            require(len(data) <= maximum, 'Download limit exceeded: ' + url)
            return data
        except OSError:
            if attempt == 2:
                raise
            time.sleep(attempt + 1)


def archive_rows(data):
    """Same canonical tar member tree representation as art-source-snapshot.py."""
    rows, names, expanded = [], set(), 0
    raw_tar = bounded_tar(data)
    with tarfile.open(fileobj=io.BytesIO(raw_tar), mode='r:') as archive:
        for member in archive:
            require(len(names) < 50000, 'Source archive member count limit')
            safe_name(member.name)
            require(member.name not in names, 'Duplicate tar member: ' + member.name)
            names.add(member.name)
            if member.isfile():
                require(member.size <= MAX_MEMBER, 'Oversized source member')
                expanded += member.size
                require(expanded <= MAX_EXPANDED, 'Expanded source archive limit')
                content = archive.extractfile(member).read(MAX_MEMBER + 1)
                require(len(content) == member.size, 'Truncated source member')
                rows.append([member.name, 'file', member.mode & 0o777, member.size, sha(content)])
            elif member.issym() or member.islnk():
                rows.append([member.name, 'symlink' if member.issym() else 'hardlink', member.linkname])
            else:
                require(member.isdir(), 'Unsupported source tar member')
    return rows


def bounded_tar(data):
    # Bound actual gzip expansion before tarfile parses even PAX metadata.
    with gzip.GzipFile(fileobj=io.BytesIO(data)) as archive:
        result = archive.read(MAX_EXPANDED + 1)
    require(len(result) <= MAX_EXPANDED, 'Actual source archive expansion limit')
    return result


def extract_archive(spec, data, destination):
    rows = archive_rows(data)
    require(sha(canonical(sorted(rows))) == spec['tree_sha256'],
            'Source tree hash mismatch: ' + spec['id'])
    destination.mkdir(parents=True)
    manifest, written = [], 0
    with tarfile.open(fileobj=io.BytesIO(bounded_tar(data)), mode='r:') as archive:
        members = archive.getmembers()
        by_name = {m.name: m for m in members}
        for member in members:
            path = safe_name(member.name)
            if member.isdir():
                continue
            source = member
            if member.issym() or member.islnk():
                require(len(member.linkname) <= 4096, 'Source link length limit')
                target = path.parent / member.linkname if member.issym() else PurePosixPath(member.linkname)
                require(not target.is_absolute() and '\\' not in member.linkname, 'Unsafe source link')
                parts = []
                for part in target.parts:
                    if part == '..':
                        require(bool(parts), 'Escaping source link')
                        parts.pop()
                    elif part != '.':
                        parts.append(part)
                source = by_name.get('/'.join(parts))
                require(source is not None and source.isfile(), 'Source link must resolve to an archive file')
            content = archive.extractfile(source).read(MAX_MEMBER + 1)
            require(len(content) == source.size and len(content) <= MAX_MEMBER, 'Source read limit')
            written += len(content)
            require(written <= MAX_EXPANDED, 'Actual materialized source bytes limit')
            output = destination.joinpath(*path.parts)
            output.parent.mkdir(parents=True, exist_ok=True)
            output.write_bytes(content)
            manifest.append({'file': member.name, 'bytes': len(content), 'sha256': sha(content)})
    return {'id': spec['id'], 'tree_sha256': spec['tree_sha256'],
            'observed_archive_sha256': sha(data), 'observed_archive_bytes': len(data),
            'files': manifest}


def clean_blueprint(text):
    tokens = re.compile(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*[\s\S]*?\*/')
    return tokens.sub(lambda m: m.group() if m.group().startswith('"') else ' ', text)


def filegroups(source):
    groups = {}
    for path in sorted(source.rglob('*.bp')):
        text = clean_blueprint(path.read_text())
        for match in re.finditer(r'\bfilegroup\s*\{', text):
            depth, end = 1, match.end()
            tokens = re.finditer(r'"(?:\\.|[^"\\])*"|[{}]', text[end:])
            for token in tokens:
                if token.group() == '{':
                    depth += 1
                elif token.group() == '}':
                    depth -= 1
                    if depth == 0:
                        end += token.start()
                        break
            require(depth == 0, 'Unbalanced pinned Blueprint file')
            body = text[match.end():end]
            name = re.search(r'\bname\s*:\s*"([^"]+)"', body)
            srcs = re.search(r'\bsrcs\s*:\s*\[([^\]]*)\]', body)
            if name is None or srcs is None:
                continue
            require(name.group(1) not in groups, 'Duplicate source filegroup')
            groups[name.group(1)] = (path.parent, srcs.group(1), body)
    return groups


def resolve_group(source, groups, name, active=()):
    if name == 'conscrypt_generated_constants':
        return []  # Explicitly supplied by the original native generator below.
    require(name not in active and name in groups, 'Missing/cyclic source filegroup: ' + name)
    parent, srcs, body = groups[name]
    require('exclude_srcs' not in body, 'Unsupported filegroup exclusion')
    require(not re.sub(r'"(?:\\.|[^"\\])*"|[\s,]', '', srcs), 'Nonliteral source filegroup')
    result = []
    for value in re.findall(r'"([^"]+)"', srcs):
        if value.startswith(':'):
            result += resolve_group(source, groups, value[1:], active + (name,))
        else:
            safe_name(value)
            found = sorted(parent.glob(value)) if '*' in value else [parent / value]
            require(bool(found), 'Empty pinned source glob: ' + value)
            for path in found:
                require(path.is_file() and path.is_relative_to(source), 'Missing/escaping source file')
                result.append(path)
    return sorted(set(result))


def selected_sources(spec, source, groups):
    files = []
    for name in spec.get('groups', []):
        files += resolve_group(source, groups, name)
    for glob in spec.get('globs', []):
        safe_name(glob)
        files += sorted(source.glob(glob))
    files = sorted(set(files))
    paths = [p.relative_to(source).as_posix() for p in files]
    require(len(files) == spec['count'] and sha(canonical(paths)) == spec['paths_sha256'],
            'Pinned source selection changed: ' + spec['id'])
    require(all(p.is_file() and p.suffix == '.java' for p in files), 'Unexpected Java source input')
    return files


def deterministic_jar(path, files):
    names = set()
    with zipfile.ZipFile(path, 'w', compression=zipfile.ZIP_DEFLATED) as archive:
        for name, data in sorted(files):
            safe_name(name)
            require(name not in names, 'Duplicate output jar member: ' + name)
            names.add(name)
            entry = zipfile.ZipInfo(name, (2008, 1, 1, 0, 0, 0))
            entry.compress_type = zipfile.ZIP_DEFLATED
            entry.external_attr = 0o100644 << 16
            archive.writestr(entry, data)


def class_files(directory):
    return [(p.relative_to(directory).as_posix(), p.read_bytes())
            for p in sorted(directory.rglob('*.class')) if p.name != 'module-info.class']


def class_descriptor(data):
    """Read the compiler's actual this_class, not a guessed source/class name."""
    offset = 0
    def take(length):
        nonlocal offset
        require(length <= len(data) - offset, 'Truncated emitted Java class')
        result = data[offset:offset + length]
        offset += length
        return result
    def u2():
        return struct.unpack('>H', take(2))[0]
    require(take(4) == b'\xca\xfe\xba\xbe', 'Invalid emitted Java class')
    take(4)  # minor/major version
    count = u2()
    pool, index = {}, 1
    while index < count:
        tag = take(1)[0]
        if tag == 1:
            pool[index] = (tag, take(u2()))
        elif tag == 7:
            pool[index] = (tag, u2())
        elif tag in (8, 16, 19, 20):
            take(2)
        elif tag in (3, 4, 9, 10, 11, 12, 17, 18):
            take(4)
        elif tag in (5, 6):
            take(8)
            index += 1
        elif tag == 15:
            take(3)
        else:
            raise ValueError('Unsupported emitted Java constant pool tag')
        index += 1
    take(2)  # access_flags
    reference = pool.get(u2())
    require(reference is not None and reference[0] == 7, 'Invalid Java this_class')
    name = pool.get(reference[1])
    require(name is not None and name[0] == 1, 'Invalid Java class name')
    name = name[1].decode('utf-8')
    safe_name(name)
    return 'L' + name + ';'


def dex_classes(data):
    require(len(data) >= 112 and data[:4] == b'dex\x0a', 'Expected standard DEX output')
    u32 = lambda offset: struct.unpack_from('<I', data, offset)[0]
    def bounded(offset, length):
        require(offset <= len(data) and length <= len(data) - offset, 'DEX output bounds')
    def string(index):
        require(index < u32(56), 'DEX string index')
        offset = u32(u32(60) + index * 4)
        bounded(offset, 1)
        for _ in range(5):
            c = data[offset]
            offset += 1
            if not c & 128:
                break
            bounded(offset, 1)
        end = data.index(0, offset)
        return data[offset:end].decode('utf-8')  # Type descriptors here are ASCII.
    bounded(u32(60), u32(56) * 4)
    bounded(u32(68), u32(64) * 4)
    bounded(u32(100), u32(96) * 32)
    result = []
    for i in range(u32(96)):
        type_index = u32(u32(100) + i * 32)
        require(type_index < u32(64), 'DEX class type index')
        result.append(string(u32(u32(68) + type_index * 4)))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', required=True, help='New, nonexistent output directory')
    parser.add_argument('--archive-cache')
    parser.add_argument('--tool-cache')
    parser.add_argument('--jdk-bin', help='Directory with javac, jmod, and jlink')
    parser.add_argument('--java', default=shutil.which('java'))
    parser.add_argument('--cxx', default=shutil.which('c++'))
    parser.add_argument('--jobs', type=int, default=2)
    args = parser.parse_args()
    require(sys.platform.startswith('linux'), 'This is a Linux build-host tool, not a Windows runtime')
    require(1 <= args.jobs <= 8, 'Use between one and eight source download workers')
    output = Path(args.output).resolve()
    require(not output.exists(), 'Refusing to reuse a possibly stale build output')
    output.mkdir(parents=True)
    report = {'status': 'blocked', 'java_executed': False, 'vm_created': False,
              'builder_sha256': sha(Path(__file__).read_bytes()),
              'runtime_api_stubs': False, 'production_configuration': False,
              'scope': 'Source-built Android 16 boot DEX jars; no Java VM execution claim',
              'flag_configuration': 'Original production generator, all-disabled read-only defaults; not release flag values',
              'commands': []}
    write_json(output / 'java-build-report.json', report)
    try:
        lock_path = ROOT / 'art/vm/java-inputs.lock.json'
        profile_path = ROOT / 'art/vm/java-source-profile.json'
        lock = json.loads(lock_path.read_text())
        profile = json.loads(profile_path.read_text())
        report['lock_sha256'] = sha(lock_path.read_bytes())
        report['profile_sha256'] = sha(profile_path.read_bytes())
        report['art_commit'] = lock['art_commit']
        report['sources'], report['tools'], report['libraries'] = [], {}, []
        sources = output / 'source'
        sources.mkdir()
        archive_cache = Path(args.archive_cache).resolve() if args.archive_cache else None
        tool_cache = Path(args.tool_cache).resolve() if args.tool_cache else None
        def prepare_archive(spec):
            cached = archive_cache / spec['archive'] if archive_cache else None
            if cached and cached.is_file():
                require(cached.stat().st_size <= MAX_ARCHIVE, 'Cached source archive limit')
                data = cached.read_bytes()
            else:
                data = download(spec['url'])
            require(len(data) <= MAX_ARCHIVE, 'Cached archive limit')
            result = extract_archive(spec, data, sources / spec['id'])
            if cached and not cached.exists():
                cached.parent.mkdir(parents=True, exist_ok=True)
                cached.write_bytes(data)
            return result
        with concurrent.futures.ThreadPoolExecutor(max_workers=min(args.jobs, 4)) as pool:
            report['sources'] = list(pool.map(prepare_archive, lock['archives']))
        tools = {}
        for spec in lock['files']:
            cached = tool_cache / spec['filename'] if tool_cache else None
            if cached and cached.is_file():
                require(cached.stat().st_size == spec['bytes'], 'Cached tool/API size mismatch')
                data = cached.read_bytes()
            else:
                data = base64.b64decode(download(spec['url']))
            require(len(data) == spec['bytes'] and sha(data) == spec['sha256'], 'Locked tool/API file hash mismatch: ' + spec['id'])
            target = output / 'tools' / spec['filename']
            target.parent.mkdir(exist_ok=True)
            target.write_bytes(data)
            if spec.get('executable'):
                target.chmod(0o700)
            tools[spec['id']] = target
            report['tools'][spec['id']] = {'sha256': sha(data), 'bytes': len(data), 'url': spec['url'],
                                         'compile_only': spec.get('compile_only', False)}
            if cached and not cached.exists():
                cached.parent.mkdir(parents=True, exist_ok=True)
                cached.write_bytes(data)
        java = Path(args.java or '').resolve()
        require(java.is_file() and args.cxx, 'Java 21 and a native C++ compiler are required')
        jdk_bin = Path(args.jdk_bin).resolve() if args.jdk_bin else java.parent
        commands = {name: jdk_bin / name for name in ['javac', 'jmod', 'jlink']}
        # Preserve the compiler driver's invocation name (for example a
        # ccache c++ symlink). Resolving it can invoke ccache without a compiler.
        commands.update(java=java, cxx=Path(args.cxx).absolute())
        require(all(p.is_file() for p in commands.values()), 'Missing selected compiler/tool')
        env = os.environ.copy()
        for name in ['JAVA_TOOL_OPTIONS', 'JDK_JAVA_OPTIONS', '_JAVA_OPTIONS', 'CLASSPATH']:
            env.pop(name, None)
        java_lib = java.parent.parent / 'lib'
        env['LD_LIBRARY_PATH'] = str(java_lib) + (':' + env['LD_LIBRARY_PATH'] if env.get('LD_LIBRARY_PATH') else '')
        logs = output / 'logs'
        logs.mkdir()
        def run(label, argv, timeout=300):
            argv = list(map(str, argv))
            result = subprocess.run(argv, env=env, text=True, stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, timeout=timeout)
            (logs / (label + '.log')).write_text(result.stdout)
            report['commands'].append({'label': label, 'argv': argv, 'exit': result.returncode,
                                       'log_sha256': sha(result.stdout.encode())})
            require(result.returncode == 0, label + ' failed; see ' + str(logs / (label + '.log')))
            return result.stdout
        report['compilers'] = {}
        for name, command in commands.items():
            version = run('version-' + name, [command, '-version' if name in ['java', 'javac'] else '--version'], 30)
            if name != 'cxx':
                require(re.search(r'(?:version\s+"|javac\s+|^|\n)21[.\s"]', version) is not None, 'Java 21 toolchain required')
            report['compilers'][name] = {'path': str(command), 'sha256': sha(command.read_bytes()), 'version': version.strip()}
        resolved = {}
        group_maps = {spec['id']: filegroups(sources / spec['id']) for spec in lock['archives']}
        for spec in profile['selections']:
            resolved[spec['id']] = selected_sources(spec, sources / spec['source'], group_maps[spec['source']])
        # Host ports are explicit, hash-pinned private views. Retain the original
        # extracted trees and their archive provenance unchanged.
        report['host_patches'] = []; host_overrides = {}
        for patch in profile.get('host_patches', []):
            original = sources / safe_name(patch['file'])
            require(original not in host_overrides, 'Duplicate hosted source/resource patch')
            raw = original.read_bytes()
            require(sha(raw) == patch['original_sha256'], 'Changed original Java host patch input')
            for edit in patch['edits']:
                old, new = edit['old'].encode(), edit['new'].encode()
                require(old and raw.count(old) == 1, 'Java host patch occurrence mismatch')
                raw = raw.replace(old, new)
            require(sha(raw) == patch['patched_sha256'], 'Changed Java host patch output')
            private = output / 'host-source' / safe_name(patch['file'])
            private.parent.mkdir(parents=True, exist_ok=True); private.write_bytes(raw)
            found = False
            for group, files in resolved.items():
                if original in files:
                    resolved[group] = [private if file == original else file for file in files]; found = True
            if not found and patch.get('resource') is True:
                for library in profile['libraries']:
                    for resource in library.get('resources', []):
                        directory = sources / resource['source'] / resource['directory']
                        if original.is_relative_to(directory) and (resource.get('recursive') or original in [directory / p for p in resource.get('files', [])]):
                            found = True
            require(found, 'Host patch did not affect a selected implementation')
            host_overrides[original] = private
            report['host_patches'].append({k: patch[k] for k in ['file', 'original_sha256', 'patched_sha256']})
        report['host_sources'] = []
        for entry in profile.get('host_sources', []):
            relative = safe_name(entry['file']); file = ROOT / relative
            require(file.is_file() and not file.is_symlink() and sha(file.read_bytes()) == entry['sha256'], 'Changed hosted Java implementation')
            private = output / 'host-source' / relative
            private.parent.mkdir(parents=True, exist_ok=True); shutil.copyfile(file, private)
            resolved[entry['selection']].append(private)
            report['host_sources'].append(entry)
        write_json(output / 'resolved-source-groups.json', {k: [str(p.relative_to(output)) for p in v] for k, v in resolved.items()})
        generated = output / 'generated'
        flag_sources = {}
        for spec in profile['flags']:
            directory = generated / spec['id']
            directory.mkdir(parents=True)
            cache = directory / 'flags.cache'
            declaration = (tools[spec['declaration_input']] if spec.get('declaration_input')
                           else sources / spec['source'] / spec['declaration'])
            run('cache-' + spec['id'], [tools['aconfig'], 'create-cache', '--package', spec['package'],
                '--container', spec['container'], '--declarations', declaration,
                '--default-permission', 'read_only', '--cache', cache])
            run('flags-' + spec['id'], [tools['aconfig'], 'create-java-lib', '--cache', cache,
                '--mode', 'production', '--out', directory])
            flag_sources[spec['id']] = sorted(directory.rglob('*.java'))
            require(len(flag_sources[spec['id']]) == 5, 'Unexpected aconfig Java outputs')
            run('flags-dump-' + spec['id'], [tools['aconfig'], 'dump-cache', '--cache', cache, '--format', 'textproto'])
            if spec['id'] == 'art':
                run('flags-art-cpp', [tools['aconfig'], 'create-cpp-lib', '--cache', cache,
                    '--mode', 'production', '--out', directory / 'cpp'])
        native_constants = generated / 'native-constants/com/android/org/conscrypt/NativeConstants.java'
        native_constants.parent.mkdir(parents=True)
        generator = generated / 'conscrypt-generate-constants'
        run('build-native-constants', [commands['cxx'], '-std=c++17', '-I' + str(sources / 'boringssl-include'),
            sources / 'conscrypt/constants/src/gen/cpp/generate_constants.cc', '-o', generator])
        native_constants.write_text(run('native-constants', [generator, 'com.android.org.conscrypt']))
        require('package com.android.org.conscrypt;' in native_constants.read_text(), 'Unexpected constants generator output')
        report['generated_inputs'] = [{'file': p.relative_to(output).as_posix(), 'bytes': p.stat().st_size,
                                       'sha256': sha(p.read_bytes())}
                                      for p in sorted(generated.rglob('*')) if p.is_file()]
        bootstrap = output / 'bootstrap'
        bootstrap.mkdir()
        compile_jars = [tools[k] for k in profile['compile_only_inputs']]
        def javac(label, files, system, patch):
            directory = output / 'classes' / label
            directory.mkdir(parents=True)
            rsp = output / (label + '.sources.rsp')
            # Paths may contain spaces; javac response-file quoting is separate from shell quoting.
            rsp.write_text('\n'.join('"' + str(p).replace('\\', '\\\\').replace('"', '\\"') + '"' for p in files) + '\n')
            run('javac-' + label, [commands['javac'], '-J-Xmx1500m', '--system=' + str(system),
                '--patch-module=java.base=' + ':'.join(map(str, patch)), '-source', '21', '-target', '21',
                '-proc:none', '-implicit:none', '-XDstringConcat=inline', '-d', directory, '@' + str(rsp)])
            require(bool(list(directory.rglob('*.class'))), 'Empty Java compiler output')
            target = output / (label + '.classes.jar')
            deterministic_jar(target, class_files(directory))
            return target, directory
        bootstrap_files = sorted(set(p for name in profile['bootstrap_selections'] for p in resolved[name]))
        bootstrap_files += flag_sources['art'] + flag_sources['libcore']
        bootstrap_files += [sources / 'libcore/luni/src/module/java/module-info.java']
        core_all, _ = javac('core-all', bootstrap_files, 'none', [sources, generated, *compile_jars])
        bootstrap_inputs = [core_all, tools['compile-icu'], tools['compile-conscrypt']]
        module_info = bootstrap / 'module-info.java'
        module_info.write_text(run('module-info-source', ['bash', tools['module-info-generator'], 'java.base', *bootstrap_inputs]))
        run('module-info-compile', [commands['javac'], '--system=none', '--patch-module=java.base=' + ':'.join(map(str, bootstrap_inputs)), module_info])
        merged = [('module-info.class', (bootstrap / 'module-info.class').read_bytes())]
        seen = {'module-info.class'}
        for path in bootstrap_inputs:
            with zipfile.ZipFile(path) as archive:
                for name in archive.namelist():
                    if name.endswith('.class') and name not in seen:
                        seen.add(name)
                        merged.append((name, archive.read(name)))
        module_jar = bootstrap / 'module.jar'
        deterministic_jar(module_jar, merged)
        jmods = bootstrap / 'jmod'
        jmods.mkdir()
        run('jmod', [commands['jmod'], 'create', '--module-version', '21', '--target-platform', 'LINUX-OTHER',
            '--class-path', module_jar, jmods / 'java.base.jmod'])
        system = bootstrap / 'system'
        run('jlink', [commands['jlink'], '--module-path', jmods, '--add-modules', 'java.base',
            '--output', system, '--disable-plugin', 'system-modules'])
        jrt = java_lib / 'jrt-fs.jar'
        require(jrt.is_file(), 'JDK jrt-fs.jar is required')
        shutil.copyfile(jrt, system / 'lib/jrt-fs.jar')
        runtime = output / 'bootclasspath'
        runtime.mkdir()
        definitions = {}
        for library in profile['libraries']:
            name = library['name']
            files = sorted(set(p for selection in library['selections'] for p in resolved[selection]))
            for flag in library.get('flags', []):
                files += flag_sources[flag]
            if library.get('native_constants'):
                files.append(native_constants)
            class_jar, class_directory = javac(name, files, system, [sources, generated])
            expected_classes = set()
            for path, data in class_files(class_directory):
                descriptor = class_descriptor(data)
                require(descriptor == 'L' + path[:-6] + ';', 'Java output path/descriptor mismatch')
                require(descriptor not in expected_classes, 'Duplicate emitted Java class')
                expected_classes.add(descriptor)
            dex_out = output / 'dex' / name
            dex_out.mkdir(parents=True)
            run('dex-' + name, [commands['java'], '-Xmx1500m', '-Dcom.android.tools.r8.emitRecordAnnotationsInDex',
                '-Dcom.android.tools.r8.emitPermittedSubclassesAnnotationsInDex', '-cp', tools['d8'],
                'com.android.tools.r8.D8', '--release', '--min-api', '31', '--android-platform-build',
                '--lib', core_all, '--lib', tools['compile-icu'], '--lib', tools['compile-conscrypt'],
                '--output', dex_out, class_jar])
            members, dex_reports, emitted_classes = [], [], set()
            for path in sorted(dex_out.glob('*.dex')):
                data = path.read_bytes()
                classes = dex_classes(data)
                for descriptor in classes:
                    require(descriptor not in definitions, 'Duplicate runtime class: ' + descriptor)
                    definitions[descriptor] = name
                    emitted_classes.add(descriptor)
                dex_reports.append({'file': path.name, 'sha256': sha(data), 'bytes': len(data), 'classes': len(classes)})
                members.append((path.name, data))
            require(bool(dex_reports), 'Missing DEX output')
            missing = expected_classes - emitted_classes
            require(not missing, 'D8 lost javac classes in ' + name + ': ' + ', '.join(sorted(missing)[:10]))
            for resource in library.get('resources', []):
                directory = sources / resource['source'] / resource['directory']
                found = [directory / p for p in resource.get('files', [])]
                if resource.get('recursive'):
                    found += sorted(p for p in directory.rglob('*') if p.is_file() and p.suffix not in ['.java', '.src'])
                for path in found:
                    require(path.is_file() and path.is_relative_to(directory), 'Missing/escaping Java resource')
                    members.append((path.relative_to(directory).as_posix(), host_overrides.get(path, path).read_bytes()))
            target = runtime / (name + '.jar')
            deterministic_jar(target, members)
            # No class-file/API jar or bootstrap-module archive can be copied into runtime jars.
            require(all(n.endswith('.dex') or not n.endswith(('.class', '.jar', '.jmod')) for n, _ in members),
                    'Compile-only file leaked into a runtime jar')
            report['libraries'].append({'name': name, 'source_files': len(files),
                'class_files': len(list(class_directory.rglob('*.class'))), 'class_jar_sha256': sha(class_jar.read_bytes()),
                'file': str(target.relative_to(output)), 'bytes': target.stat().st_size, 'sha256': sha(target.read_bytes()),
                'dex': dex_reports, 'resources': len(members) - len(dex_reports),
                'javac_class_descriptors_sha256': sha(canonical(sorted(expected_classes))),
                'all_javac_classes_retained': True, 'synthetic_dex_classes': len(emitted_classes - expected_classes)})
            print('Built original source boot jar: ' + name, flush=True)
        require([x['name'] for x in report['libraries']] == profile['bootclasspath_order'], 'Bootclasspath order mismatch')
        for descriptor in ['Ljava/lang/Object;', 'Ljava/lang/Class;', 'Ljava/lang/String;', 'Ljava/lang/Daemons;', 'Ldalvik/system/VMRuntime;']:
            require(descriptor in definitions, 'Required original core class missing')
        report['status'] = 'passed'
        report['runtime_class_count'] = len(definitions)
        report['bootclasspath'] = ':'.join(str(runtime / (name + '.jar')) for name in profile['bootclasspath_order'])
        write_json(output / 'runtime-class-origins.json', definitions)
    except Exception as error:
        report['error'] = str(error)
        raise
    finally:
        write_json(output / 'java-build-report.json', report)


if __name__ == '__main__':
    main()
