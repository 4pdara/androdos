"""Package only an already successful independent native APK acceptance run."""
from pathlib import Path
import argparse
import hashlib
import json
import shutil

def main():
    p = argparse.ArgumentParser()
    p.add_argument('--abi', choices=['x86_64', 'arm64-v8a'], required=True)
    p.add_argument('--root', default='artifacts')
    a = p.parse_args()
    root = Path(a.root)
    results = root / 'native-apk-results'
    summary = json.loads((results / 'summary.json').read_text())
    if summary.get('passed') is not True or summary.get('abi') != a.abi or summary.get('positive_apks') != 2 or summary.get('native_negative_cases') != 6:
        raise RuntimeError('Both signed APK acceptance programs must pass before packaging')
    out = root / 'native-apk-demo'
    out.mkdir()
    for file in (root / 'native-launcher').iterdir():
        if file.is_file():
            shutil.copy2(file, out / file.name)
    shutil.copy2(root / 'native-engine/AndroDos.Engine.exe', out / 'AndroDos.Engine.exe')
    for name in ['sample-a.apk', 'sample-b.apk', 'native-apk-manifest.json']:
        shutil.copy2(root / 'native-apk' / name, out / name)
    shutil.copytree(results, out / 'validation', ignore=shutil.ignore_patterns('*.apk', '*.so'))
    for variant in ['a', 'b']:
        lines = ['@echo off', 'setlocal',
                 'set "demo_output=%TEMP%\\AndroDos-NativeApk-' + variant + '-%RANDOM%-%RANDOM%"',
                 '"%~dp0AndroDos.NativeApkDemo.exe" "%~dp0sample-' + variant +
                 '.apk" --engine "%~dp0AndroDos.Engine.exe" --abi ' + a.abi + ' --output "%demo_output%"',
                 'set "demo_exit=%ERRORLEVEL%"', 'echo.',
                 'echo Exit code: %demo_exit%', 'echo Results: "%demo_output%"', 'pause', 'exit /b %demo_exit%']
        (out / ('Run-APK-' + variant.upper() + '.cmd')).write_bytes(('\r\n'.join(lines) + '\r\n').encode('ascii'))
    (out / 'README.txt').write_text(
        'AndroDos independent native-only APK development demo\n\n'
        'Architecture: ' + a.abi + '\n'
        'Extract all files, then double-click Run-APK-A.cmd or Run-APK-B.cmd.\n'
        'The APK draws a 256x192 gradient in a Windows window for about 1.5 seconds.\n'
        'The launcher checks every captured RGB pixel and writes apk-execution.json and frame.bmp.\n'
        'The command window shows the result and location of those files.\n\n'
        'Only these two signed, compiled-in-hash approved fixtures are accepted.\n'
        'Java/Kotlin/DEX, ART/JNI, assets, general Android services and arbitrary APKs are unsupported.\n'
        'This finite acceptance demo is not the public beta or the existing AndroDos desktop library.\n'
        'Guest code runs in a separate capability-free Windows AppContainer child.\n'
        'No external Android engine (emulator, VM or third-party runtime) is used by this demo.\n'
        'The validation directory contains the CI run evidence for these exact binaries and APKs.\n',
        encoding='utf-8')
    hashes = {str(f.relative_to(out)).replace('\\', '/'): hashlib.sha256(f.read_bytes()).hexdigest()
              for f in sorted(out.rglob('*')) if f.is_file()}
    (out / 'SHA256.json').write_text(json.dumps(hashes, indent=2) + '\n')
    print(json.dumps({'bundle': str(out), 'abi': a.abi, 'files': len(hashes), 'passed': True}))

if __name__ == '__main__':
    main()
