#!/usr/bin/env python3
"""WebView milestone 0 spike (art/framework/WEBVIEW-HOST.md).

Question: can the WebView2 runtime that is part of Windows initialize, run
script and render a page from a process inside an AppContainer like the
engine's (engine/src/sandbox.cpp), and with which capabilities, job limits
and file ACLs? The answer is recorded, whatever it is; this script fails only
if its own control (the probe outside any AppContainer) cannot render, which
would make every other row meaningless.

Steps: record the host (Windows build, runner image, CPU/RAM/disk, WebView2
runtime and its folder ACL); fetch the pinned WebView2 SDK and check its
hashes (art/framework/webview2-spike.lock.json); build
art/framework/webview/spike with CMake/MSVC; run the variants below through
the probe's launcher; write one report per host.
"""
import argparse
import ctypes
import hashlib
import json
import os
import pathlib
import platform
import re
import secrets
import shutil
import subprocess
import sys
import time
import urllib.request
import zipfile

RUNTIME_GUID = '{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}'
EDGE_GUID = '{56EB18F8-B008-4CBD-B6D2-8C97FE7E9062}'
BOOTSTRAPPER = 'https://go.microsoft.com/fwlink/p/?LinkId=2124703'
STEPS = ['self', 'runtime_version', 'create_environment', 'create_controller', 'settings', 'navigate_intercepted_origin',
         'evaluate_javascript', 'fetch_intercepted_subresource', 'render_capture', 'cookie_manager', 'storage_write',
         'storage_read', 'second_webview', 'composition_controller', 'network_https', 'snapshot', 'shutdown']


def run(command, timeout=600, **kwargs):
    return subprocess.run(command, capture_output=True, text=True, timeout=timeout, errors='replace', **kwargs)


def reg_value(root, path, name):
    import winreg
    for view in (winreg.KEY_WOW64_32KEY, winreg.KEY_WOW64_64KEY):
        try:
            with winreg.OpenKey(root, path, 0, winreg.KEY_READ | view) as key:
                return str(winreg.QueryValueEx(key, name)[0])
        except OSError:
            continue
    return None


def memory_bytes():
    class Status(ctypes.Structure):
        _fields_ = [('dwLength', ctypes.c_ulong), ('dwMemoryLoad', ctypes.c_ulong), ('ullTotalPhys', ctypes.c_ulonglong),
                    ('ullAvailPhys', ctypes.c_ulonglong), ('ullTotalPageFile', ctypes.c_ulonglong), ('ullAvailPageFile', ctypes.c_ulonglong),
                    ('ullTotalVirtual', ctypes.c_ulonglong), ('ullAvailVirtual', ctypes.c_ulonglong), ('ullAvailExtendedVirtual', ctypes.c_ulonglong)]
    status = Status(); status.dwLength = ctypes.sizeof(Status)
    ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status))
    return status.ullTotalPhys


def runtime_facts():
    import winreg
    folder = pathlib.Path(os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)')) / 'Microsoft' / 'EdgeWebView' / 'Application'
    versions = sorted(p.name for p in folder.iterdir() if p.is_dir() and re.match(r'^\d+\.\d+\.\d+\.\d+$', p.name)) if folder.is_dir() else []
    facts = {
        'machine_pv': reg_value(winreg.HKEY_LOCAL_MACHINE, rf'SOFTWARE\Microsoft\EdgeUpdate\Clients\{RUNTIME_GUID}', 'pv'),
        'user_pv': reg_value(winreg.HKEY_CURRENT_USER, rf'Software\Microsoft\EdgeUpdate\Clients\{RUNTIME_GUID}', 'pv'),
        'edge_browser_pv': reg_value(winreg.HKEY_LOCAL_MACHINE, rf'SOFTWARE\Microsoft\EdgeUpdate\Clients\{EDGE_GUID}', 'pv'),
        'folder': str(folder), 'folder_versions': versions,
        'system32_webview_folder_present': (pathlib.Path(os.environ['SystemRoot']) / 'System32' / 'Microsoft-Edge-WebView').exists(),
    }
    if versions:
        target = folder / versions[-1]
        facts['folder_acl'] = run(['icacls', str(target)]).stdout.strip().splitlines()
        exe = target / 'msedgewebview2.exe'
        facts['msedgewebview2_present'] = exe.is_file()
        if exe.is_file():
            facts['msedgewebview2_sha256'] = hashlib.sha256(exe.read_bytes()).hexdigest()
    facts['present'] = bool(facts['machine_pv'] or facts['user_pv']) and bool(versions)
    return facts


def host_facts(work):
    import winreg
    key = r'SOFTWARE\Microsoft\Windows NT\CurrentVersion'
    drives = {}
    for drive in ('C:\\', 'D:\\'):
        if os.path.exists(drive):
            usage = shutil.disk_usage(drive)
            drives[drive] = {'total_gb': round(usage.total / 2**30, 1), 'free_gb': round(usage.free / 2**30, 1)}
    return {
        'runner_image': os.environ.get('ImageOS'), 'runner_image_version': os.environ.get('ImageVersion'),
        'windows': {name: reg_value(winreg.HKEY_LOCAL_MACHINE, key, name) for name in ('ProductName', 'DisplayVersion', 'CurrentBuild', 'UBR', 'EditionID', 'InstallationType')},
        'platform': platform.platform(),
        # For the build-from-source options (Chromium/CEF/android_webview):
        # what a hosted runner offers.
        'logical_cpus': os.cpu_count(), 'memory_gb': round(memory_bytes() / 2**30, 1), 'disks': drives,
        'session_id': session_id(),
    }


def session_id():
    value = ctypes.c_ulong(0)
    ctypes.windll.kernel32.ProcessIdToSessionId(os.getpid(), ctypes.byref(value))
    return value.value


def install_runtime(work):
    """Hosted images may lack the runtime that client Windows carries; install
    it on the runner only (never shipped) and record what was installed."""
    setup = work / 'MicrosoftEdgeWebview2Setup.exe'
    urllib.request.urlretrieve(BOOTSTRAPPER, setup)
    signature = run(['powershell', '-NoProfile', '-Command',
                     f"$s = Get-AuthenticodeSignature -LiteralPath '{setup}'; \"$($s.Status)|$($s.SignerCertificate.Subject)\""]).stdout.strip()
    record = {'bootstrapper_sha256': hashlib.sha256(setup.read_bytes()).hexdigest(), 'authenticode': signature}
    if not signature.startswith('Valid|') or 'O=Microsoft Corporation' not in signature:
        record['refused'] = 'bootstrapper signature is not a valid Microsoft signature'
        return record
    started = time.time()
    result = run([str(setup), '/silent', '/install'], timeout=900)
    record.update({'exit_code': result.returncode, 'seconds': round(time.time() - started, 1)})
    return record


def fetch_sdk(lock, work):
    sdk = lock['sdk']
    package = work / 'webview2-sdk.nupkg'
    urllib.request.urlretrieve(sdk['url'], package)
    data = package.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    if len(data) != sdk['bytes'] or digest != sdk['sha256']:
        raise SystemExit(f'WebView2 SDK package mismatch: {len(data)} bytes, sha256 {digest}')
    target = work / 'sdk'
    shutil.rmtree(target, ignore_errors=True)
    with zipfile.ZipFile(package) as archive:
        for name in list(sdk['files']) + ['LICENSE.txt']:
            archive.extract(name, target)
    for name, expected in sdk['files'].items():
        actual = hashlib.sha256((target / name).read_bytes()).hexdigest()
        if actual != expected:
            raise SystemExit(f'WebView2 SDK file {name} mismatch: {actual}')
    return target


def build(source, sdk, work):
    out = work / 'build'
    shutil.rmtree(out, ignore_errors=True)
    configure = run(['cmake', '-S', str(source), '-B', str(out), '-A', 'x64', f'-DWEBVIEW2_SDK={sdk.as_posix()}'])
    built = run(['cmake', '--build', str(out), '--config', 'Release'])
    log = configure.stdout + configure.stderr + built.stdout + built.stderr
    (work / 'build.log').write_text(log, encoding='utf-8')
    if configure.returncode or built.returncode:
        print(log)
        raise SystemExit('spike build failed')
    binary = work / 'bin'
    shutil.rmtree(binary, ignore_errors=True)
    binary.mkdir()
    shutil.copy2(out / 'Release' / 'webview2_spike.exe', binary / 'webview2_spike.exe')
    return binary / 'webview2_spike.exe'


def sandbox_flags(command):
    return sorted({flag for flag in re.findall(r'--[A-Za-z0-9-]+(?:=[^ "]+)?', command or '')
                   if re.search(r'sandbox|lpac|appcontainer|no-zygote|single-process|in-process|renderer-process-limit|embedded-browser-webview|webview-exe-name', flag, re.I)})


def summarize(name, report):
    events = {event.get('step'): event for event in report.get('events', []) if isinstance(event, dict)}
    steps = {step: {'ok': events[step].get('ok'), 'hr': events[step].get('hr')} for step in STEPS if step in events}
    processes = []
    for row in report.get('processes_at_snapshot', []):
        token = row.get('token', {})
        processes.append({'type': row.get('type'), 'app_container': token.get('app_container'),
                          'same_app_container_as_probe': bool(report.get('app_container_sid')) and token.get('app_container_sid') == report.get('app_container_sid'),
                          'less_privileged_app_container': token.get('less_privileged_app_container'),
                          'integrity': token.get('integrity'), 'restricted': token.get('restricted'),
                          'capabilities': token.get('capabilities'), 'in_probe_job': row.get('in_probe_job'),
                          'sandbox_flags': sandbox_flags(row.get('command_line'))})
    render = events.get('render_capture', {})
    rendered = bool(render.get('ok')) and bool(events.get('navigate_intercepted_origin', {}).get('ok'))
    return {
        'variant': name, 'exit_code': report.get('exit_code'), 'timed_out': report.get('timed_out'),
        'runtime_version': events.get('runtime_version', {}).get('version'),
        'environment_hr': events.get('create_environment', {}).get('hr'),
        'environment_created': bool(events.get('create_environment', {}).get('ok')),
        'rendered': rendered,
        'pixels': {'red_square': render.get('pixel_red_square'), 'background': render.get('pixel_background'),
                   'size': [render.get('width'), render.get('height')]} if render else None,
        'steps': steps,
        'job_total_processes': report.get('job_total_processes'),
        'webview_processes': processes,
        'processes_left_after_exit': len(report.get('processes_left_after_exit', [])),
    }


def sanitize(value, replacements):
    if isinstance(value, dict):
        return {k: sanitize(v, replacements) for k, v in value.items()}
    if isinstance(value, list):
        return [sanitize(v, replacements) for v in value]
    if isinstance(value, str):
        for old, new in replacements:
            if old:
                value = re.sub(re.escape(old), new.replace('\\', '\\\\'), value, flags=re.I)
        return value
    return value


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--lock', default='art/framework/webview2-spike.lock.json')
    parser.add_argument('--source', default='art/framework/webview/spike')
    parser.add_argument('--work', default=r'C:\wv2spike')
    parser.add_argument('--output', required=True)
    parser.add_argument('--host-label', default=os.environ.get('ImageOS', platform.node()))
    parser.add_argument('--install-runtime-if-missing', action='store_true')
    args = parser.parse_args()
    work = pathlib.Path(args.work); output = pathlib.Path(args.output)
    shutil.rmtree(work, ignore_errors=True); work.mkdir(parents=True); output.mkdir(parents=True, exist_ok=True)
    lock = json.loads(pathlib.Path(args.lock).read_text(encoding='utf-8'))

    report = {'schema': 1, 'host_label': args.host_label, 'lock_sha256': hashlib.sha256(pathlib.Path(args.lock).read_bytes()).hexdigest(),
              'sdk_version': lock['sdk']['version'], 'host': host_facts(work)}
    report['runtime_before'] = runtime_facts()
    report['runtime_installed_by_workflow'] = False
    if not report['runtime_before']['present'] and args.install_runtime_if_missing:
        report['runtime_install'] = install_runtime(work)
        report['runtime_installed_by_workflow'] = report['runtime_install'].get('exit_code') == 0
    report['runtime'] = runtime_facts()

    sdk = fetch_sdk(lock, work)
    exe = build(pathlib.Path(args.source).resolve(), sdk, work)
    report['probe_sha256'] = hashlib.sha256(exe.read_bytes()).hexdigest()

    tag = secrets.token_hex(4)
    profiles = {key: f'AndroDos.Spike.WebView2.{tag}.{key}' for key in ('a', 'b', 'c')}
    udf = {key: work / 'data' / key for key in ('outside', 'a', 'b', 'b-engine-job', 'b-multi-job', 'b-full-env')}
    for path in udf.values():
        path.mkdir(parents=True, exist_ok=True)
    # (name, profile or None, capabilities, job, environment, udf, phase, network, extra)
    variants = [
        ('outside-write', None, 'none', 'none', 'full', 'outside', 'write', True, []),
        ('outside-read', None, 'none', 'none', 'full', 'outside', 'read', False, []),
        ('appcontainer-nocaps-write', 'a', 'none', 'none', 'engine', 'a', 'write', True, []),
        ('appcontainer-internet-write', 'b', 'internet', 'none', 'engine', 'b', 'write', True, []),
        ('appcontainer-internet-read', 'b', 'internet', 'none', 'engine', 'b', 'read', False, []),
        ('appcontainer-internet-engine-job', 'b', 'internet', 'engine', 'engine', 'b-engine-job', 'write', False, []),
        ('appcontainer-internet-multi-job', 'b', 'internet', 'multi', 'engine', 'b-multi-job', 'write', True, []),
        ('appcontainer-internet-full-env', 'b', 'internet', 'none', 'full', 'b-full-env', 'write', False, []),
        # Another app (profile c) pointed at app b's user data folder, which
        # is ACL'd for b only: per-app isolation of cookies and storage. In a
        # job, so that whatever it starts ends with it.
        ('other-app-reads-b', 'c', 'internet', 'multi', 'engine', 'b', 'read', False, ['--no-udf-acl']),
    ]
    results = work / 'results'; results.mkdir()
    rows, full = [], {}
    for name, profile, caps, job, env, data, phase, network, extra in variants:
        out = work / 'out' / name; out.mkdir(parents=True, exist_ok=True)
        result_file = results / f'{name}.json'
        command = [str(exe), 'launch', '--caps', caps, '--job', job, '--env', env, '--udf', str(udf[data]), '--out', str(out),
                   '--bin', str(exe.parent), '--phase', phase, '--result', str(result_file), '--timeout', '240'] + extra
        command += ['--profile', profiles[profile]] if profile else ['--no-appcontainer']
        if network:
            command.append('--network')
        started = time.time()
        try:
            completed = run(command, timeout=420)
            launcher = {'exit_code': completed.returncode, 'stderr': completed.stderr[-4000:]}
        except subprocess.TimeoutExpired:
            launcher = {'exit_code': None, 'stderr': 'launcher timed out'}
        launcher['seconds'] = round(time.time() - started, 1)
        variant = json.loads(result_file.read_text(encoding='utf-8')) if result_file.is_file() else {'missing': True}
        variant['launcher'] = launcher
        full[name] = variant
        row = summarize(name, variant)
        rows.append(row)
        for picture in out.glob('*.png'):
            shutil.copy2(picture, output / f'{args.host_label}-{name}-{picture.name}')
        print(json.dumps(row), flush=True)
    report['udf_acl_after'] = {key: run(['icacls', str(path)]).stdout.strip().splitlines() for key, path in udf.items() if key in ('a', 'b')}
    report['profiles_deleted'] = {key: run([str(exe), 'delete-profile', name]).stdout.strip() for key, name in profiles.items()}
    report['variants'] = rows

    replacements = [(os.environ.get('USERPROFILE', ''), '%USERPROFILE%'), (os.environ.get('LOCALAPPDATA', ''), '%LOCALAPPDATA%'),
                    (os.environ.get('USERNAME', ''), '%USERNAME%'), (str(work), '%WORK%'), (tag, '%TAG%')]
    report = sanitize(report, replacements)
    full = sanitize(full, replacements)
    (output / f'webview2-spike-{args.host_label}.json').write_text(json.dumps(report, indent=1, ensure_ascii=False), encoding='utf-8')
    (output / f'webview2-spike-{args.host_label}-full.json').write_text(json.dumps(full, indent=1, ensure_ascii=False), encoding='utf-8')
    shutil.copy2(work / 'build.log', output / f'webview2-spike-{args.host_label}-build.log')
    shutil.copy2(sdk / 'LICENSE.txt', output / 'WebView2-SDK-LICENSE.txt')

    control = next(row for row in rows if row['variant'] == 'outside-write')
    print(json.dumps({'control_rendered': control['rendered'],
                      'appcontainer_rendered': {row['variant']: row['rendered'] for row in rows}}, indent=1))
    if not control['rendered']:
        raise SystemExit('control (outside any AppContainer) did not render: the probe itself is not trustworthy on this host')


if __name__ == '__main__':
    main()
