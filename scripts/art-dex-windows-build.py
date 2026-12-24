#!/usr/bin/env python3
"""Cross-build original AOSP DEX libraries for Windows x64. Never creates an ART VM."""
import argparse
import concurrent.futures
import hashlib
import json
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path, PurePosixPath

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--snapshot', required=True)
    parser.add_argument('--fixtures', required=True)
    parser.add_argument('--output', required=True)
    parser.add_argument('--cxx', default='clang++-18')
    parser.add_argument('--sysroot', default='/usr/x86_64-w64-mingw32')
    parser.add_argument('--gtest-header', default='/usr/include/gtest/gtest_prod.h')
    parser.add_argument('--collector', choices=('CMC', 'SS'), default='CMC',
                        help='Keep the foundation configuration consistent with its ART runtime consumer')
    args = parser.parse_args()
    repo = Path(__file__).resolve().parents[1]
    snapshot, fixtures, out = [Path(v).resolve() for v in [args.snapshot, args.fixtures, args.output]]
    out.mkdir(parents=True, exist_ok=False)
    report = {'passed': False, 'art_vm_created': False, 'java_executed': False,
              'production_configuration': False, 'patches': [], 'commands': []}
    report['collector'] = args.collector
    def digest(data): return hashlib.sha256(data).hexdigest()
    def save(): (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    def run(label, command):
        result = subprocess.run([str(v) for v in command], capture_output=True, text=True, timeout=180)
        (out / (label + '.log')).write_text(result.stdout + result.stderr)
        report['commands'].append({'case': label, 'command': [str(v) for v in command], 'exit': result.returncode})
        if result.returncode: raise RuntimeError(label + ': ' + result.stderr[-8000:])
        return result.stdout
    save()
    try:
        if json.loads((snapshot / 'source-inputs.lock.json').read_text()) != json.loads((repo / 'art/source-inputs.lock.json').read_text()):
            raise ValueError('Wrong pinned source lock')
        rows = json.loads((snapshot / 'source-manifest.json').read_text())
        seen = set()
        for row in rows:
            name = row['file']; path = PurePosixPath(name)
            if path.is_absolute() or path.as_posix() != name or '\\' in name or '..' in path.parts or name in seen:
                raise ValueError('Unsafe/duplicate original source path')
            seen.add(name); member = snapshot.joinpath(*path.parts)
            if member.is_symlink() or not member.is_file(): raise ValueError('Not a regular source: ' + name)
            data = member.read_bytes()
            if len(data) != row['bytes'] or digest(data) != row['sha256']: raise ValueError('Modified source: ' + name)
        report['verified_source_files'] = len(rows)
        # Private copy: the verified cache is never changed or compiled through a patch overlay.
        source = out / 'source'
        shutil.copytree(snapshot / 'source', source)
        def patch(name, edits):
            target = source / name; before = target.read_bytes(); text = before.decode()
            for old, new, count in edits:
                if text.count(old) != count: raise ValueError('Windows patch drift: ' + name)
                text = text.replace(old, new)
            target.write_text(text)
            report['patches'].append({'file': name, 'original_sha256': digest(before),
                                     'compiled_sha256': digest(target.read_bytes()),
                                     'changes': [{'before': a, 'after': b, 'count': n} for a, b, n in edits]})
        patch('art/libartbase/base/mem_map.cc', [
            ('#include "mem_map.h"', '#include "mem_map.h"\n#include "port.h"', 1),
            ('#ifndef _WIN32\n  if (mprotect(base_begin_, base_size_, prot) == 0) {\n    prot_ = prot;\n    return true;\n  }\n#endif',
             '  if (androdos_art_mprotect(base_begin_, base_size_, prot) == 0) {\n    prot_ = prot;\n    return true;\n  }', 1),
            ('                          bool low_4gb) {\n#ifdef __LP64__',
             '                          bool low_4gb) {\n#ifdef _WIN32\n  if (low_4gb) flags |= ANDRODOS_MAP_LOW4G;\n#endif\n#ifdef __LP64__', 1)])
        patch('art/libartbase/base/memory_region.h', [
            ('return IsAligned<kRuntimePointerSize>(address);', 'return IsAligned<static_cast<size_t>(kRuntimePointerSize)>(address);', 1)])
        # ThreadCpuNanoTime (Debug.threadCpuTimeNanos, SystemClock.currentThreadTimeMillis):
        # GetThreadTimes; the original reports it as not implemented at every call.
        patch('art/libartbase/base/time_utils.cc', [('#include "time_utils.h"', '#include <limits>\n#include "time_utils.h"', 1),
            ('#include "logging.h"\n', '#include "logging.h"\n\n#if defined(_WIN32)\n#include <windows.h>\n#undef ERROR\n#endif\n', 1),
            ('''  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
  return static_cast<uint64_t>(now.tv_sec) * UINT64_C(1000000000) + now.tv_nsec;
#else
''', '''  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
  return static_cast<uint64_t>(now.tv_sec) * UINT64_C(1000000000) + now.tv_nsec;
#elif defined(_WIN32)
  FILETIME created, exited, kernel, user;
  if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) return 0;
  auto ticks = [](const FILETIME& t) {
    return (static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime;  // 100 ns
  };
  return (ticks(kernel) + ticks(user)) * 100;
#else
''', 1)])
        # A thread that winpthreads did not start has no name there (ESRCH, and a
        # warning at every rename: OkHttp renames its threads for every request).
        # The current thread's name is given to Windows itself.
        patch('art/libartbase/base/utils.cc', [('''  errno = pthread_setname_np(thr, buf);
  if (errno != 0) {
''', '''#if defined(_WIN32)
  if (pthread_equal(thr, pthread_self())) {
    using Describe = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    static const auto describe = reinterpret_cast<Describe>(reinterpret_cast<void*>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription")));
    wchar_t wide[sizeof(buf)] = {};
    MultiByteToWideChar(CP_UTF8, 0, buf, -1, wide, static_cast<int>(sizeof(buf)));
    if (describe != nullptr) describe(GetCurrentThread(), wide);
    return;
  }
#endif
  errno = pthread_setname_np(thr, buf);
  if (errno != 0) {
''', 1)])
        patch('system/libbase/properties.cpp', [
            ('const prop_info& rhs) {', 'const prop_info& rhs) const {', 2),
            ('std::string_view rhs) {', 'std::string_view rhs) const {', 1)])
        patch('art/libartbase/base/unix_file/fd_file.cc', [
            ('#include <android-base/file.h>', '#include <android-base/file.h>\n#include <android-base/utf8.h>', 1),
            ('  fd_ = TEMP_FAILURE_RETRY(open(path.c_str(), flags, mode));',
             '#ifdef _WIN32\n  fd_ = TEMP_FAILURE_RETRY(android::base::utf8::open(path.c_str(), flags | O_BINARY, mode));\n#else\n  fd_ = TEMP_FAILURE_RETRY(open(path.c_str(), flags, mode));\n#endif', 1)])
        # Guest names (/system, /data, /storage/emulated/0) resolve through the
        # app's guest mounts (art/windows/java/guest_system_mount.hpp) wherever
        # libbase opens a file by name: ART's dex and oat files (FdFile above),
        # libziparchive's archives (ApkAssets, class loaders) and libbase's own
        # file helpers. The app's APK and data directories are guest paths
        # (/data/app/<id>/base.apk, /data/user/0/<id>), never host paths that
        # name the Windows user (art/framework/ACTIVITY-HOST.md "Guest paths").
        # A Windows alias of a mount name is refused; any other name is unchanged.
        mount_header = (repo / 'art/windows/java/guest_system_mount.hpp').as_posix()
        patch('system/libbase/utf8.cpp', [
            ('#include "android-base/logging.h"\n',
             '#include "android-base/logging.h"\n#include "' + mount_header + '"\n', 1),
            ('bool UTF8PathToWindowsLongPath(const char* utf8, std::wstring* utf16) {\n  if (!UTF8ToWide(utf8, utf16)) {\n    return false;\n  }\n',
             'bool UTF8PathToWindowsLongPath(const char* utf8, std::wstring* utf16) {\n  if (!UTF8ToWide(utf8, utf16)) {\n    return false;\n  }\n'
             '  // AndroDos: a guest name resolves through the guest mounts first.\n'
             '  if (!utf16->empty() && (utf16->front() == L\'/\' || utf16->front() == L\'\\\\\')) {\n'
             '    try {\n'
             '      if (adr_system_mount::translate(*utf16) == ERROR_INVALID_NAME) {\n'
             '        errno = EINVAL;\n'
             '        return false;\n'
             '      }\n'
             '    } catch (const std::exception&) {\n'
             '      errno = EINVAL;\n'
             '      return false;\n'
             '    }\n'
             '  }\n', 1)])
        # ART's existence checks (OS::FileExists, OS::DirectoryExists: a vdex beside an odex,
        # an oat directory) resolve a name as libbase's opens above do: guest names in the
        # guest file system (the runtime directory as "/", the mounts), so a file ART opens
        # by its guest name is also found by them. The CRT's stat would look on the drive.
        patch('art/libartbase/base/os_linux.cc', [
            ('#include "os.h"\n', '#include "os.h"\n#ifdef _WIN32\n#include <android-base/utf8.h>\n#endif\n', 1),
            ('namespace art {\n',
             'namespace art {\n\n#ifdef _WIN32\n'
             '// AndroDos: stat through libbase\'s name resolution (the guest file system).\n'
             'static int AdrStat(const char* name, struct _stat64* st) {\n'
             '  std::wstring wide;\n'
             '  if (!android::base::UTF8PathToWindowsLongPath(name, &wide)) return -1;\n'
             '  return _wstat64(wide.c_str(), st);\n'
             '}\n#endif\n', 1),
            ('bool OS::FileExists(const char* name, bool check_file_type) {\n  struct stat st;\n  if (stat(name, &st) == 0) {',
             'bool OS::FileExists(const char* name, bool check_file_type) {\n#ifdef _WIN32\n  struct _stat64 st;\n  if (AdrStat(name, &st) == 0) {\n#else\n'
             '  struct stat st;\n  if (stat(name, &st) == 0) {\n#endif', 1),
            ('bool OS::DirectoryExists(const char* name) {\n  struct stat st;\n  if (stat(name, &st) == 0) {',
             'bool OS::DirectoryExists(const char* name) {\n#ifdef _WIN32\n  struct _stat64 st;\n  if (AdrStat(name, &st) == 0) {\n#else\n'
             '  struct stat st;\n  if (stat(name, &st) == 0) {\n#endif', 1)])
        # An app's uncompressed dex files are views of its APK. A private view that may be written
        # counts whole against the PC's memory at once; nothing here writes to a dex file.
        patch('art/libartbase/base/zip_archive.cc', [
            ("""                      PROT_READ | PROT_WRITE,
                      MAP_PRIVATE,
                      zip_fd,
""", """#ifdef _WIN32
                      PROT_READ,
                      MAP_SHARED,
#else
                      PROT_READ | PROT_WRITE,
                      MAP_PRIVATE,
#endif
                      zip_fd,
""", 1)])
        # So such a view is read only already when it is made so.
        patch('art/libdexfile/dex/dex_file_loader.cc', [
            ("""  if (!container->DisableWrite()) {
""", """  if (!container->IsReadOnly() && !container->DisableWrite()) {
""", 1)])
        # The foundation object must be compiled from the cache adaptation;
        # patching the source later in the VM layer would retain the old object.
        cache_patch = repo / 'art/windows/dex/file-cache.patch'
        cache_member = 'art/libartbase/base/file_utils.cc'
        if re.findall(r'^diff --git a/(\S+) b/\1$', cache_patch.read_text(), re.MULTILINE) != [cache_member]:
            raise ValueError('Unexpected Windows file-cache patch members')
        cache_source = source / cache_member
        cache_before = digest(cache_source.read_bytes())
        for options in (['--dry-run'], []):
            subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', *options, '-i', str(cache_patch)],
                           cwd=source, capture_output=True, text=True, check=True)
        report['patches'].append({'file': cache_member, 'original_sha256': cache_before,
                                 'compiled_sha256': digest(cache_source.read_bytes()),
                                 'patch_sha256': digest(cache_patch.read_bytes())})
        flags = json.loads((snapshot / 'generated-flags/report.json').read_text())
        if flags['mode'] != 'production' or flags['default_permission'] != 'read_only' or flags['tool'] != json.loads((repo / 'art/generator-tool.lock.json').read_text()):
            raise ValueError('Wrong original generated flags configuration')
        for row in flags['files']:
            name = PurePosixPath(row['file'])
            if name.is_absolute() or '..' in name.parts or name.parts[0] != 'generated-flags': raise ValueError('Unsafe generated flag path')
            data = snapshot.joinpath(*name.parts).read_bytes()
            if len(data) != row['bytes'] or digest(data) != row['sha256']: raise ValueError('Modified generated flags')
        report['flags'] = flags
        shutil.copytree(snapshot / 'generated-flags', out / 'generated-flags')
        manifest = json.loads((fixtures / 'manifest.json').read_text())
        if manifest.get('official_apk_v2_verified') is not True or manifest.get('java_executed') is not False:
            raise ValueError('Official-tool signed APK fixture required')
        specs = {}
        for spec in manifest['files']:
            name = spec['file']; member = fixtures / name
            if member.parent != fixtures or member.is_symlink(): raise ValueError('Unsafe fixture path')
            data = member.read_bytes()
            if len(data) != spec['bytes'] or digest(data) != spec['sha256']: raise ValueError('Fixture hash mismatch')
            specs[name] = data
        report['fixtures'] = manifest
        (out / 'fixtures.h').write_text('\n'.join('alignas(16) static const uint8_t '+symbol+'[] = {'+
            ','.join(str(v) for v in specs[name])+'};' for symbol, name in
            [('fixture_dex', 'classes.dex'), ('fixture_apk', 'java-fixture.apk'), ('fixture_multidex', 'multidex.jar')])+'\n')
        profile = json.loads((repo / 'art/windows/dex/source-profile.json').read_text())
        report['source_profile'] = profile
        sources = []
        for group, folder in [('artbase', 'art/libartbase'), ('base', 'system/libbase'),
                              ('log', 'system/logging/liblog'), ('ziparchive', 'system/libziparchive'), ('dexfile', 'art/libdexfile')]:
            for name in profile['sources'][group]: sources.append((group+'-'+name.replace('/', '_'), source / folder / name))
        for group, folder, field in [('artbase', 'art/libartbase', 'operator_headers'), ('dexfile', 'art/libdexfile', 'dex_operator_headers')]:
            text = run(group+'-operators', [sys.executable, source / 'art/tools/generate_operator_out.py', source / folder] +
                       [source / folder / name for name in profile[field]])
            target = out / (group+'-operators.cc'); target.write_text(text); sources.append((group+'-operators', target))
        sources += [('native-storage', repo / 'art/windows/memmap/backend.cpp'),
                    ('fmt', source / 'external/fmtlib/src/format.cc'), ('tinyxml2', source / 'external/tinyxml2/tinyxml2.cpp'),
                    ('flags', out / 'generated-flags/com_android_art_flags.cc')]
        gtest = out / 'include/gtest'; gtest.mkdir(parents=True)
        shutil.copyfile(args.gtest_header, gtest / 'gtest_prod.h')
        report['gtest_production_header_sha256'] = digest((gtest / 'gtest_prod.h').read_bytes())
        report['compiler_version'] = run('compiler-version', [args.cxx, '--version'])
        report['linker_driver_version'] = run('linker-version', ['x86_64-w64-mingw32-g++', '--version'])
        gcc = Path(run('gcc-runtime', ['x86_64-w64-mingw32-g++', '-print-file-name=libstdc++.a']).strip()).parent
        common = [args.cxx, '--target=x86_64-w64-windows-gnu', '--sysroot='+args.sysroot, '-std=c++20', '-O2', '-DNDEBUG',
                  '-D_FILE_OFFSET_BITS=64', '-DART_PAGE_SIZE_AGNOSTIC=1', '-DART_BASE_ADDRESS=0x70000000',
                  '-DART_DEFAULT_GC_TYPE_IS_' + args.collector, '-DART_USE_TLAB=1',
                  '-DART_USE_GENERATIONAL_GC=' + ('1' if args.collector == 'CMC' else '0'), '-DART_FRAME_SIZE_LIMIT=1744',
                  '-DNOMINMAX', '-DWIN32_LEAN_AND_MEAN', '-D_WIN32_WINNT=0x0a00', '-D_POSIX_THREAD_SAFE_FUNCTIONS',
                  '-DSTATIC_LIB', '-DINCFS_SUPPORT_DISABLED=1', '-DZLIB_CONST', '-DLIBLOG_LOG_TAG=1006',
                  '-DSNET_EVENT_LOG_TAG=1397638484', '-DANDROID_DEBUGGABLE=0', '-ffunction-sections', '-fdata-sections',
                  '-ftrivial-auto-var-init=zero', '-Werror=return-type', '-Wno-thread-safety']
        for name in ['include/c++', 'include/c++/x86_64-w64-mingw32', 'include/c++/backward']: common += ['-isystem', str(gcc / name)]
        # A6 M1: Windows delivers a fault through the vectored handler on the faulting thread's
        # own stack (CONTEXT record and dispatcher frames below RSP), so x86-64 keeps 16 KiB
        # between the compiled code's stack probe and the protected region. With 8 KiB a
        # compiled-code StackOverflowError left 3.2-3.6 KiB (run 47770991456). The runtime
        # and the compiler (built with the runtime's flags) see the same value.
        for isa in ['arm', 'arm64', 'riscv64', 'x86', 'x86_64']:
            common += ['-DART_STACK_OVERFLOW_GAP_' + isa + '=' + ('16384' if isa == 'x86_64' else '8192')]
        for name in ['art', 'art/libartbase', 'art/libartbase/base', 'art/runtime', 'art/libdexfile', 'art/libartpalette/include',
                     'system/libbase/include', 'system/logging/liblog/include', 'external/fmtlib/include', 'libnativehelper/include_jni',
                     'system/core/libcutils/include', 'system/core/libutils/include', 'system/core/libsystem/include',
                     'system/libziparchive/include', 'system/libziparchive/incfs_support/include',
                     'system/unwinding/libunwindstack/include', 'external/tinyxml2']: common += ['-I', str(source / name)]
        for path in [repo / 'art/windows/memmap', repo / 'engine/include', out / 'generated-flags/include', out / 'include', out]: common += ['-I', str(path)]
        def compile_one(item):
            label, path = item; target = out / (label+'.o')
            options = ['-fno-exceptions', '-fno-rtti'] if label.startswith(('artbase', 'dexfile')) else []
            if label.startswith('ziparchive'): options += ['-mno-ms-bitfields']
            run(label, common + options + ['-c', path, '-o', target]); return str(target)
        with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool: objects = list(pool.map(compile_one, sources))
        report['compiled_translation_units'] = len(objects)
        report['compiled_sources'] = [{'file': str(path.relative_to(out)) if path.is_relative_to(out) else str(path.relative_to(repo)),
                                       'sha256': digest(path.read_bytes())} for _, path in sources]
        # All C++ remains inside each image. Only three fixed C diagnostics are exported.
        linker = ['x86_64-w64-mingw32-g++', '-static', '-static-libgcc', '-static-libstdc++', '-pthread',
                  '-Wl,--gc-sections', '-Wl,--strip-all', '-Wl,--dynamicbase', '-Wl,--nxcompat', '-Wl,--high-entropy-va']
        for label, options, filename, extra in [('provider', [], 'AndroDos.ArtDex.dll', ['-shared', '-Wl,--exclude-all-symbols']),
                                              ('probe', ['-DANDRODOS_DEX_EXE'], 'androdos-art-dex-probe.exe', ['-municode'])]:
            target = out / (label+'.o'); run(label+'-compile', common + options + ['-c', repo / 'art/windows/dex/probe.cpp', '-o', target])
            run(label+'-link', linker + objects + [str(target), str(Path(args.sysroot) / 'lib/libz.a'), '-ladvapi32', '-lws2_32', '-lbcrypt', '-o', out / filename] + extra)
            data = (out / filename).read_bytes(); pe = struct.unpack_from('<I', data, 0x3c)[0]
            if data[pe:pe+4] != b'PE\0\0' or struct.unpack_from('<H', data, pe+4)[0] != 0x8664 or struct.unpack_from('<H', data, pe+24)[0] != 0x20b:
                raise ValueError('Not Windows x64 PE32+')
            if struct.unpack_from('<H', data, pe+24+70)[0] & 0x160 != 0x160: raise ValueError('Missing high entropy ASLR/NX')
            report.setdefault('outputs', []).append({'file': filename, 'bytes': len(data), 'sha256': digest(data), 'high_entropy_aslr_nx': True})
        native = run('native-imports', ['x86_64-w64-mingw32-objdump', '-p', out / 'AndroDos.ArtDex.dll'])
        imports = sorted(set(re.findall(r'DLL Name:\s*(\S+)', native)))
        allowed = {'kernel32.dll', 'msvcrt.dll', 'advapi32.dll', 'ntdll.dll', 'user32.dll', 'ws2_32.dll', 'bcrypt.dll'}
        if not imports or any(n.lower() not in allowed and not n.lower().startswith('api-ms-win-') for n in imports):
            raise ValueError('Unexpected DLL import: ' + repr(imports))
        report['system_imports'] = imports
        exports = native.split('[Ordinal/Name Pointer] Table', 1)[1]
        names = re.findall(r'^\s*\[\s*\d+\]\s+(?:\+base\[\s*\d+\]\s+[0-9a-f]+\s+)?([A-Za-z_][A-Za-z_0-9]*)\s*$', exports, re.M)
        if sorted(names) != ['AndroDosDexReadStats', 'AndroDosDexRunChecks', 'AndroDosMemMapReadStats']: raise ValueError('Unexpected C exports: '+repr(names))
        report['c_exports'] = names
        report['port_sources'] = [{'file': str(path.relative_to(repo)), 'sha256': digest(path.read_bytes())}
                                  for path in [repo / 'art/windows/dex/probe.cpp', repo / 'art/windows/memmap/backend.cpp',
                                               repo / 'art/windows/memmap/port.h', repo / 'engine/include/dex_abi.h']]
        report['passed'] = True
        report['scope'] = 'Original Windows DEX verifier and APK/JAR decoding; no Java execution, JNI or ART VM'
        shutil.copyfile(repo / 'engine/aosp/Apache-2.0.txt', out / 'Apache-2.0.txt')
    finally: save()
    print(json.dumps({k: v for k, v in report.items() if k not in ['commands', 'flags', 'fixtures', 'source_profile', 'compiled_sources']}, indent=2))

if __name__ == '__main__': main()
