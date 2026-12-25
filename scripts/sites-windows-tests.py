"""Blocked sites (docs/SITES.md): the app patterns fixture (samples/art-apps/Sites.java,
built in CI by scripts/apps-fixture.py) run by run-app inside its AppContainer, with
the options that the manager gives for the user's choice.

Every name is asked for by Java, by native code's three ways, and opened as a page:
- open: nothing is blocked. Every name must be found, or the other runs prove nothing;
- lists: two kinds of the file, the user's own lists, a page's own request, and a
  server that sends a page on to a refused site;
- asked: the kinds that Cloudflare answers for, with its own test name for malware;
  safe search and YouTube's restricted mode by name;
- silent: Cloudflare's service cannot be reached: no site opens, and the page says why;
- missing: the engine does not start an app without the file.
The log must hold no name of a refused site.

Changes the PC's hosts file for one run and puts it back: on GitHub's machines only.
"""
import argparse, importlib.util, json, os, platform, shutil, subprocess, tempfile, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'scripts' / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


apps = load('apps_windows_tests', 'apps-windows-tests.py')
webview = load('webview_windows_tests', 'webview-windows-tests.py')
pick, tests = apps.pick, apps.tests
require, sha, wait = tests.require, tests.sha, pick.wait
APP_ID = apps.APP_ID
HOSTS = Path(os.environ.get('SystemRoot', r'C:\Windows')) / 'System32/drivers/etc/hosts'
MALWARE = 'malware.testcategory.com'  # Cloudflare's own name for trying its service
# What the page of a refusal is called in the app's language, Hebrew, which AndroDos's own apps start with (androdos_webview2.cpp).
BLOCKED, UNCHECKED = 'title האתר הזה חסום', 'title לא הצלחנו לבדוק את האתר'
# Two that any page may read: the first is refused in the run `lists`, and `open` proves that it answers.
READ, READ_TOO = ['https://%s/jquery@3.7.1/package.json' % n for n in ('unpkg.com', 'cdn.jsdelivr.net/npm')]
NAMES = ['example.com', 'example.org', 'betway.com', 'getoutline.org', 'binance.com']
RUNS = {
    'open': ([], ['%s %s' % (how, n) for n in NAMES + [MALWARE] for how in ('java', 'native')] + ['page https://example.org/', 'http https://example.org/', 'inside ' + READ, 'inside ' + READ_TOO]),
    'lists': (['--block-sites', 'gambling,around', '--sites-refused', 'example.org,www.google.com,unpkg.com', '--sites-allowed', 'getoutline.org'],
              ['%s %s' % (how, n) for n in NAMES for how in ('java', 'native')] +
              ['java www.betway.com', 'java nordvpn.com', 'http https://betway.com/', 'http https://example.com/', 'page https://example.com/', 'inside ' + READ,
               'inside ' + READ_TOO, 'page http://google.com/', 'page https://betway.com/a?b=c']),
    'asked': (['--block-sites', 'adults,fraud', '--safe-youtube'],
              ['%s %s' % (how, n) for n in ('example.com', MALWARE) for how in ('java', 'native')] +
              ['java ' + n for n in ('www.google.com', 'forcesafesearch.google.com', 'www.google.co.il', 'www.bing.com', 'strict.bing.com', 'www.youtube.com', 'restrictmoderate.youtube.com')] +
              ['http https://www.google.com/', 'page https://example.com/', 'page https://%s/' % MALWARE]),
    'silent': (['--block-sites', 'fraud'], ['java example.com', 'java localhost', 'page https://example.com/']),
}


def run(name, engine, runtime, apk, framework, out, ui, screen, failures):
    root = Path(tempfile.gettempdir()) / 'AndroDos sites שלום'
    files = root / APP_ID / 'first/user/0' / APP_ID / 'files'
    options, asked = RUNS[name]
    record = {'run': name, 'options': options}

    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    files.mkdir(parents=True, exist_ok=True)
    (files / 'apps.txt').unlink(missing_ok=True)
    (files / 'sites').write_text('\n'.join(asked) + '\n')
    said = lambda: pick.read_report(files / 'apps.txt')
    began = time.time()
    proc, output, readers = apps.start(engine, runtime, apk, framework, root, options=options)
    alive = lambda: proc.poll() is None
    try:
        h = ui.window(420)
        require(h, 'no app window')
        need(wait(lambda: 'sites_end' in said() or not alive(), 900) and 'sites_end' in said(), 'the app did not finish its list')
        record['seconds'] = round(time.time() - began, 1)
        time.sleep(1)
        h = ui.window(5) or h
        if alive():
            (out / (name + '.bmp')).write_bytes(ui.capture(h, composed=True))
            (out / (name + '-screen.bmp')).write_bytes(screen.capture(h)[0])
            ui.close(h)
        proc.wait(timeout=180)
    except Exception as error:
        need(False, '%s: %s' % (type(error).__name__, error))
    finally:
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
    report = record['report'] = {k.replace('~', '='): v for k, v in said().items()}
    stderr = output.get('stderr', '')
    (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
    (out / (name + '.stdout.log')).write_text(output.get('stdout', ''), encoding='utf-8')
    need(proc.returncode == 0, 'exit %r' % proc.returncode)
    faults = [l[:200] for l in stderr.splitlines() if pick.FAULTS.search(l)][:5]
    need(not faults, 'faults in the log: %r' % faults)
    answer = lambda question: str(report.get(question))

    def found(n, yes=True):
        for how in ('java', 'native'):
            got = answer('%s %s' % (how, n))
            wanted = ('found',) if yes else ('UnknownHostException',) if how == 'java' else ('not found',)
            need(got.startswith(wanted), '%s %s: %r' % (how, n, got))
    lines = [l[l.index('ANDRODOS_SITES'):] for l in stderr.splitlines() if 'ANDRODOS_SITES' in l]
    kinds = record['refused'] = {k: sum('refused=%s ' % k in l for l in lines) for k in ('own', 'gambling', 'around', 'service', 'no-answer')}
    if name == 'open':
        for n in NAMES + [MALWARE]:
            found(n)
        need(answer('page https://example.org/') == 'title Example Domain' and answer('http https://example.org/') == 'status 200', 'example.org: %r, %r' % (answer('page https://example.org/'), answer('http https://example.org/')))
        need(answer('inside ' + READ) == answer('inside ' + READ_TOO) == '"came"', 'requests of a page: %r, %r' % (answer('inside ' + READ), answer('inside ' + READ_TOO)))
        need(not lines, 'something was blocked without a choice: %r' % lines[:3])
        return record
    need(any(l.startswith('ANDRODOS_SITES blocked=1') for l in lines), 'the engine did not say that sites are blocked')
    leaked = [n for n in ('betway', 'nordvpn', 'example.org', 'unpkg', MALWARE) if any(n in l for l in stderr.splitlines() if 'ANDRODOS' in l)]
    need(not leaked, 'names of refused sites in the log: %r' % leaked)
    if name == 'lists':
        for n, yes in [('example.com', True), ('binance.com', True), ('getoutline.org', True), ('example.org', False), ('betway.com', False)]:
            found(n, yes)
        for question, wanted in [('java www.betway.com', 'UnknownHostException'), ('java nordvpn.com', 'UnknownHostException'), ('http https://betway.com/', 'UnknownHostException'),
                                 ('http https://example.com/', 'status 200'), ('page https://example.com/', 'title Example Domain'), ('inside ' + READ, '"refused"'),
                                 ('inside ' + READ_TOO, '"came"'), ('page http://google.com/', BLOCKED), ('page https://betway.com/a?b=c', BLOCKED)]:
            need(answer(question).startswith(wanted), '%s: %r' % (question, answer(question)))
        need(any('file=read' in l for l in lines) and kinds['own'] and kinds['gambling'] and kinds['around'], 'the lists were not read: %r' % lines[:5])
    if name == 'asked':
        found('example.com')
        found(MALWARE, False)
        for own, safe in [('www.google.com', 'forcesafesearch.google.com'), ('www.google.co.il', 'forcesafesearch.google.com'), ('www.bing.com', 'strict.bing.com'), ('www.youtube.com', 'restrictmoderate.youtube.com')]:
            one, other = (set(answer('java ' + n).removeprefix('found ').split(',')) for n in (own, safe))
            need(answer('java ' + safe).startswith('found') and one & other, '%s is not answered as %s: %r, %r' % (own, safe, one, other))
        need(answer('http https://www.google.com/').startswith('status '), 'Google under its safe name: %r' % answer('http https://www.google.com/'))
        need(answer('page https://example.com/') == 'title Example Domain', 'a page that was asked about: %r' % answer('page https://example.com/'))
        need(answer('page https://%s/' % MALWARE) == BLOCKED, 'the page of a refused site: %r' % answer('page https://%s/' % MALWARE))
        need(kinds['service'], 'the service refused nothing')
    if name == 'silent':
        need(answer('java example.com').startswith('UnknownHostException') and answer('java localhost').startswith('found'), 'without the service: %r, %r' % (answer('java example.com'), answer('java localhost')))
        need(answer('page https://example.com/') == UNCHECKED, 'without the service the page is %r' % answer('page https://example.com/'))
        need(kinds['no-answer'], 'the log does not say that there was no answer')
    return record


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'webview-provider', 'webview-bridge', 'output']:
        p.add_argument('--' + n, required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ['amd64', 'x86_64'], 'Actual Windows x64 required')
    require(os.environ.get('GITHUB_ACTIONS') == 'true' and os.environ.get('RUNNER_ENVIRONMENT') == 'github-hosted', "This changes Windows' hosts file: it runs on GitHub's machines only")
    engine, native = Path(a.engine).resolve(), Path(a.native_build).resolve()
    out = Path(a.output).resolve()
    out.mkdir(parents=True, exist_ok=False)
    framework_dir = Path(a.framework).resolve()
    manifest = json.loads((framework_dir / 'report.json').read_text())
    framework = framework_dir / manifest['output']['file']
    require(sha(framework) == manifest['output']['sha256'], 'Changed Framework candidate')
    fixture = Path(a.resource_fixture).resolve()
    fixture_report = json.loads((fixture / 'report.json').read_text())
    font_apk = fixture / 'resource-fixture.apk'
    require(fixture_report['official_apk_v2_verified'] and fixture_report['apk']['sha256'] == sha(font_apk), 'Changed signed resource APK')
    apps_report = json.loads((fixture / 'apps/report.json').read_text())
    row = apps_report['apps']['apps']
    apk = fixture / 'apps' / row['file']
    require(apps_report['official_apk_v2_verified'] and row['package'] == APP_ID and sha(apk) == row['sha256'], 'Unverified app patterns fixture')
    source_dir = ROOT / 'samples/art-apps'
    require(sorted(apps_report['sources'], key=lambda r: r['file']) == sorted([{'file': f.relative_to(source_dir).as_posix(), 'sha256': sha(f)}
            for f in source_dir.rglob('*') if f.is_file()], key=lambda r: r['file']), 'Changed app patterns fixture sources')
    names = native / 'runtime/etc/sites/sites.bin'
    require(names.is_file() and sha(names) == sha(ROOT / 'art/windows/sites/sites.bin'), 'The list of sites is not the one of these sources')
    system = native / 'runtime/system'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'), 'fixture': row, 'runs': [], 'failures': []}

    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    ui = tests.ProductRunUser()
    screen = webview.Screen(ui)
    profile, root = 'AndroDos.App.' + APP_ID, Path(tempfile.gettempdir()) / 'AndroDos sites שלום'
    hosts = HOSTS.read_bytes()
    try:
        result['system_font_files'] = tests.stage_system_fonts(system, font_apk)
        result['system_bionic'] = tests.stage_system_bionic(system, Path(a.bionic).resolve())
        result['webview_provider'] = tests.stage_webview_provider(system, Path(a.webview_provider).resolve(), Path(a.webview_bridge).resolve(), framework_dir)
        # A WebView2 runtime as a user's Windows has it: one of the images keeps an old one.
        result['webview_runtime'] = webview.runtime_facts()
        if (webview.version_tuple(result['webview_runtime']['best'] or '') or (0,)) < webview.MINIMUM:
            result['webview_update'] = webview.update_runtime(out)
        shutil.rmtree(root, ignore_errors=True)
        tests.delete_app_profile(profile)
        for name in RUNS:
            if name == 'silent':
                HOSTS.write_bytes(hosts + b'\r\n127.0.0.1 security.cloudflare-dns.com\r\n::1 security.cloudflare-dns.com\r\n')
                subprocess.run(['ipconfig', '/flushdns'], capture_output=True, timeout=60)
            result['runs'].append(run(name, engine, native / 'runtime', apk, framework, out, ui, screen, result['failures']))
            save()
            print(json.dumps(result['runs'][-1], ensure_ascii=False), flush=True)
            print(json.dumps([f for f in result['failures'] if f.startswith(name + ':')], ensure_ascii=False), flush=True)
        kept = names.with_suffix('.kept')
        names.rename(kept)
        try:
            proc, output, readers = apps.start(engine, native / 'runtime', apk, framework, root, options=['--block-sites', 'gambling'])
            try:
                proc.wait(timeout=120)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
            for reader in readers:
                reader.join(30)
            result['missing'] = {'exit': proc.returncode, 'said': output.get('stderr', '')[-300:]}
            if proc.returncode != 1 or 'The list of blocked sites is missing' not in output.get('stderr', ''):
                result['failures'].append('missing: %r' % result['missing'])
        finally:
            kept.rename(names)
        result['passed'] = not result['failures'] and len(result['runs']) == len(RUNS)
    except Exception as error:
        result['failures'].append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        HOSTS.write_bytes(hosts)
        subprocess.run(['ipconfig', '/flushdns'], capture_output=True, timeout=60)
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
        shutil.rmtree(system, ignore_errors=True)
        save()
    require(result['passed'], 'Sites gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
