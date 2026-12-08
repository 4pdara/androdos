#!/usr/bin/env python3
"""Build AndroDosWebView2.dll, the WebView provider's native library
(art/framework/WEBVIEW-HOST.md, milestone 2), on Windows with MSVC.

The public Microsoft.Web.WebView2 SDK is fetched and checked against
art/framework/webview2-sdk.lock.json (package size and SHA-256, then each
extracted file); its static loader is linked in. The output is the DLL, the
SDK's licence notice to ship beside it, and report.json with their hashes,
the export the engine binds (AndroDosWebView2Bridge, checked by loading the
DLL here) and its imports. Nothing of the WebView2 runtime is involved.
"""
import argparse
import ctypes
import hashlib
import json
import os
import platform
import shutil
import subprocess
import sys
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'art/framework/webview/bridge'
LOCK = ROOT / 'art/framework/webview2-sdk.lock.json'


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def run(command, log, **kwargs):
    result = subprocess.run(command, capture_output=True, text=True, errors='replace', **kwargs)
    log.write('$ ' + ' '.join(map(str, command)) + '\n' + result.stdout + result.stderr + '\n')
    log.flush()
    require(result.returncode == 0, 'Command failed: %s\n%s' % (' '.join(map(str, command)), (result.stdout + result.stderr)[-4000:]))
    return result.stdout


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows', 'Windows with MSVC required')
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    work = out / 'work'
    work.mkdir()
    lock = json.loads(LOCK.read_text())
    sdk = lock['sdk']
    report = {'built': False, 'lock_sha256': sha(LOCK), 'sdk': {k: sdk[k] for k in ('package', 'version', 'sha256')},
              'sources': [{'file': f.relative_to(ROOT).as_posix(), 'sha256': sha(f)} for f in sorted(SOURCE.iterdir()) if f.is_file()]}
    def save():
        (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    save()
    with open(out / 'build.log', 'w', encoding='utf-8') as log:
        package = work / 'webview2-sdk.nupkg'
        for attempt in range(4):
            try:
                urllib.request.urlretrieve(sdk['url'], package)
                break
            except OSError as error:
                log.write('download attempt %d: %s\n' % (attempt + 1, error))
                if attempt == 3:
                    raise
        data = package.read_bytes()
        require(len(data) == sdk['bytes'] and hashlib.sha256(data).hexdigest() == sdk['sha256'], 'WebView2 SDK package does not match its lock')
        extracted = work / 'sdk'
        with zipfile.ZipFile(package) as archive:
            for name, digest in sdk['files'].items():
                target = extracted / name
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(archive.read(name))
                require(sha(target) == digest, 'Changed SDK file ' + name)
        package.unlink()
        build = work / 'build'
        run(['cmake', '-S', str(SOURCE), '-B', str(build), '-A', 'x64', '-DWEBVIEW2_SDK=' + str(extracted)], log)
        run(['cmake', '--build', str(build), '--config', 'Release'], log)
        dll = build / 'Release' / 'AndroDosWebView2.dll'
        require(dll.is_file(), 'AndroDosWebView2.dll not built')
        shutil.copyfile(dll, out / 'AndroDosWebView2.dll')
        shutil.copyfile(extracted / 'LICENSE.txt', out / 'NOTICE.WebView2-SDK.txt')
        # The DLL loads with system DLLs only and exports the bridge entry.
        library = ctypes.WinDLL(str(out / 'AndroDosWebView2.dll'), winmode=0x100 | 0x800)
        entry = library.AndroDosWebView2Bridge
        entry.restype = ctypes.c_void_p
        entry.argtypes = [ctypes.c_uint32, ctypes.c_void_p, ctypes.c_void_p]
        require(entry(99, None, None) is None, 'Bridge accepted a wrong ABI version')
        dumpbin = shutil.which('dumpbin')
        imports = None
        if dumpbin:
            imports = sorted({line.strip().lower() for line in run([dumpbin, '/dependents', str(out / 'AndroDosWebView2.dll')], log).splitlines()
                              if line.strip().lower().endswith('.dll') and 'androdoswebview2' not in line.lower()})
        report.update(built=True, output={'file': 'AndroDosWebView2.dll', 'bytes': (out / 'AndroDosWebView2.dll').stat().st_size,
                                          'sha256': sha(out / 'AndroDosWebView2.dll')},
                      notice={'file': 'NOTICE.WebView2-SDK.txt', 'sha256': sha(out / 'NOTICE.WebView2-SDK.txt')},
                      export='AndroDosWebView2Bridge', wrong_abi_refused=True, imports=imports)
        save()
    shutil.rmtree(work, ignore_errors=True)
    print(json.dumps(report['output']))


if __name__ == '__main__':
    main()
