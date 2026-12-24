"""The internet behind a filter (art/framework/FILTERED-NETWORK.md): the app
patterns fixture (samples/art-apps/Filtered.java, built in CI by
scripts/apps-fixture.py) run by run-app inside its AppContainer, while this
script is the filter: a proxy on 127.0.0.1 that signs every site's certificate
with one of its own, which it put into Windows' list of trusted roots.

Names under androdos.test exist only behind the proxy, so an answer from one
came through it. The proxy opens anything else as it is, and says so here.

Runs:
- static: Windows' proxy setting with an exception;
- script: a script (PAC) that names a proxy that does not answer, then ours;
- later: no proxy when the app starts, then Windows' setting changes while it
  runs; and only one of the certificates is left in Windows.
Each time: HTTPS and HTTP through java.net, 3 MB there and back, 24 requests at
once, an exception that goes directly, a site signed by an authority nobody
added (which must fail), and the same two in a WebView.

Changes Windows' settings and its trusted roots, and puts both back: it runs on
GitHub's machines only.
"""
import argparse, ctypes, importlib.util, json, os, platform, shutil, socket, ssl, subprocess, tempfile, threading, time
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('apps_windows_tests', ROOT / 'scripts/apps-windows-tests.py')
apps = importlib.util.module_from_spec(spec)
spec.loader.exec_module(apps)
pick, tests = apps.pick, apps.tests
spec = importlib.util.spec_from_file_location('webview_windows_tests', ROOT / 'scripts/webview-windows-tests.py')
webview = importlib.util.module_from_spec(spec)
spec.loader.exec_module(webview)
require, sha, wait = tests.require, tests.sha, pick.wait
APP_ID = apps.APP_ID
OK = ['proxy', 'https', 'http', 'untrusted', 'large', 'many', 'direct']
EXPIRED, CLIENTS, LEAF = 'expired', 'clients', 'leaf'


def command(*args):
    done = subprocess.run([str(a) for a in args], capture_output=True, text=True, errors='replace', timeout=120)
    require(done.returncode == 0, '%s failed: %s %s' % (Path(str(args[0])).name, done.stdout[-600:], done.stderr[-600:]))
    return done.stdout


class Authorities:
    """Made anew for every run of this script; the keys never leave its temporary folder."""

    def __init__(self, folder):
        self.folder, self.added = folder, []
        git = Path(shutil.which('git')).resolve().parents[1]
        self.openssl = next(p for p in [git / 'usr/bin/openssl.exe', git / 'mingw64/bin/openssl.exe', Path(r'C:\Program Files\Git\usr\bin\openssl.exe')] if p.exists())
        (folder / 'openssl.cnf').write_text('[req]\ndistinguished_name=dn\n[dn]\n[ca]\nbasicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\n'
                                            '[clients]\nbasicConstraints=critical,CA:TRUE\nextendedKeyUsage=clientAuth\n[leaf]\nbasicConstraints=critical,CA:FALSE\n')
        for name, kind in [('filter', 'ca'), ('company', 'ca'), ('stranger', 'ca'), (CLIENTS, 'clients'), (LEAF, 'leaf')]:
            self.root(name, kind)
        self.root(EXPIRED, 'ca')  # its key and name; then the certificate again, over since yesterday
        # `openssl ca` takes the days themselves in every version; `x509 -days` takes no day that is past.
        (folder / 'index.txt').write_text('')
        (folder / 'serial.txt').write_text('01\n')
        where = folder.as_posix()
        (folder / 'ca.cnf').write_text('[ca]\ndefault_ca=one\n[one]\ndatabase=%s/index.txt\nserial=%s/serial.txt\nnew_certs_dir=%s\ndefault_md=sha256\npolicy=any\n'
                                       'x509_extensions=root\n[any]\norganizationName=optional\ncommonName=supplied\n'
                                       '[root]\nbasicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\n' % (where, where, where))
        day = lambda back: time.strftime('%y%m%d%H%M%SZ', time.gmtime(time.time() - back * 86400))
        command(self.openssl, 'x509', '-x509toreq', '-in', folder / (EXPIRED + '.crt'), '-signkey', folder / (EXPIRED + '.key'), '-out', folder / 'over.csr')
        command(self.openssl, 'ca', '-batch', '-notext', '-selfsign', '-config', folder / 'ca.cnf', '-in', folder / 'over.csr', '-keyfile', folder / (EXPIRED + '.key'),
                '-startdate', day(30), '-enddate', day(1), '-out', folder / 'over.crt')
        (folder / 'over.crt').replace(folder / (EXPIRED + '.crt'))

    def root(self, name, kind):
        f = self.folder
        command(self.openssl, 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-sha256', '-config', f / 'openssl.cnf', '-extensions', kind, '-days', '30',
                '-subj', '/O=AndroDos/CN=AndroDos test ' + name, '-keyout', f / (name + '.key'), '-out', f / (name + '.crt'))

    def site(self, host, authority):
        f, out = self.folder, self.folder / (host + '.pem')
        if not out.exists():
            (f / (host + '.ext')).write_text('basicConstraints=CA:FALSE\nextendedKeyUsage=serverAuth\nsubjectAltName=DNS:%s\n' % host)
            command(self.openssl, 'req', '-new', '-newkey', 'rsa:2048', '-nodes', '-config', f / 'openssl.cnf', '-subj', '/CN=' + host,
                    '-keyout', f / (host + '.key'), '-out', f / (host + '.csr'))
            command(self.openssl, 'x509', '-req', '-in', f / (host + '.csr'), '-CA', f / (authority + '.crt'), '-CAkey', f / (authority + '.key'),
                    '-set_serial', str(int(time.time() * 1000)), '-days', '20', '-sha256', '-extfile', f / (host + '.ext'), '-out', f / (host + '.crt'))
            out.write_text((f / (host + '.key')).read_text() + (f / (host + '.crt')).read_text())
        return out

    def add(self, name, *where):
        command('certutil', *where, '-f', '-addstore', 'Root', self.folder / (name + '.crt'))
        self.added.append((name, where))

    def remove(self, *names):
        left = []
        for name, where in self.added:
            if not names or name in names:
                command('certutil', *where, '-delstore', 'Root', 'AndroDos test ' + name)
            else:
                left.append((name, where))
        self.added = left


class Filter:
    """The proxy, and the script's server on the same port."""

    def __init__(self, authorities):
        self.contexts = {}
        for host, authority in [('filtered.androdos.test', 'filter'), ('untrusted.androdos.test', 'stranger')]:
            context = self.contexts[host] = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(str(authorities.site(host, authority)))
        self.seen, self.lock, self.closed = [], threading.Lock(), False
        self.listener = socket.create_server(('127.0.0.1', 0), backlog=128)
        self.port = self.listener.getsockname()[1]
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            try:
                one, _ = self.listener.accept()
            except OSError:
                return
            threading.Thread(target=self.serve, args=(one,), daemon=True).start()

    def note(self, what):
        with self.lock:
            self.seen.append(what)

    def serve(self, s):
        try:
            with s:
                s.settimeout(60)
                stream = s.makefile('rwb')
                line, fields = self.head(stream)
                if not line:
                    return
                method, target = line.split(' ')[:2]
                if method == 'CONNECT':
                    host, port = target.rsplit(':', 1)
                    if host.endswith('.androdos.test'):
                        self.note('CONNECT ' + host)
                        s.sendall(b'HTTP/1.1 200 OK\r\n\r\n')
                        try:
                            with self.contexts[host].wrap_socket(s, server_side=True) as secure:
                                self.page(secure.makefile('rwb'), 'filtered')
                        except ssl.SSLError:
                            pass  # the app refused the certificate
                    else:
                        self.note('other example.com' if host == 'example.com' else 'CONNECT elsewhere')  # Windows' own programs use the setting too
                        with socket.create_connection((host, int(port)), 30) as out:
                            s.sendall(b'HTTP/1.1 200 OK\r\n\r\n')
                            self.tunnel(s, out)
                elif target.startswith('http://plain.androdos.test'):
                    self.note('plain')
                    self.answer(stream, method, target[len('http://plain.androdos.test'):] or '/', fields, 'plain')
                elif target == '/proxy.pac':
                    self.note('script')
                    self.reply(stream, ('function FindProxyForURL(url, host) { if (dnsDomainIs(host, ".androdos.test")) return "PROXY 127.0.0.1:9; PROXY 127.0.0.1:%d"; '
                                        'return "DIRECT"; }' % self.port).encode(), 'application/x-ns-proxy-autoconfig')
                else:
                    self.note('other ' + ('example.com' if 'example.com' in target else 'site'))
                    stream.write(b'HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n')
                    stream.flush()
        except (OSError, ValueError):
            pass

    @staticmethod
    def head(stream):
        line, fields = stream.readline().decode('latin-1').strip(), {}
        while line:
            field = stream.readline().decode('latin-1').strip()
            if not field:
                break
            name, _, value = field.partition(':')
            fields[name.lower()] = value.strip()
        return line, fields

    def page(self, stream, kind):
        while True:  # several requests over one connection
            line, fields = self.head(stream)
            if not line:
                return
            self.note(kind)
            method, target = line.split(' ')[:2]
            self.answer(stream, method, target, fields, kind)

    def answer(self, stream, method, path, fields, kind):
        body = stream.read(int(fields.get('content-length', 0)))
        if path == '/echo':
            return self.reply(stream, body, 'application/octet-stream')
        if path == '/page':
            return self.reply(stream, b'<!doctype html><title>filtered page</title><p>AndroDos', 'text/html')
        self.reply(stream, ('%s %s' % (kind, path)).encode(), 'text/plain')

    @staticmethod
    def reply(stream, body, kind):
        stream.write(('HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %d\r\n\r\n' % (kind, len(body))).encode() + body)
        stream.flush()

    @staticmethod
    def tunnel(a, b):
        def pump(x, y):
            try:
                while True:
                    part = x.recv(65536)
                    if not part:
                        break
                    y.sendall(part)
                y.shutdown(socket.SHUT_WR)
            except OSError:
                pass
        other = threading.Thread(target=pump, args=(a, b), daemon=True)
        other.start()
        pump(b, a)
        other.join(60)

    def take(self):
        with self.lock:
            seen, self.seen = self.seen, []
        return {what: seen.count(what) for what in sorted(set(seen))}


class Option(ctypes.Structure):
    class Value(ctypes.Union):
        _fields_ = [('number', wintypes.DWORD), ('text', wintypes.LPWSTR), ('time', wintypes.FILETIME)]
    _fields_ = [('option', wintypes.DWORD), ('value', Value)]


class Options(ctypes.Structure):
    _fields_ = [('size', wintypes.DWORD), ('connection', wintypes.LPWSTR), ('count', wintypes.DWORD), ('error', wintypes.DWORD), ('options', ctypes.POINTER(Option))]


def windows_proxy(proxy=None, bypass=None, script=None):
    """Windows' proxy setting, as its Settings page makes it; without arguments: none, and no looking for one."""
    rows = (Option * 4)()
    rows[0].option, rows[0].value.number = 1, 1 | (2 if proxy else 0) | (4 if script else 0)  # DIRECT, PROXY, AUTO_PROXY_URL
    for row, number, text in [(rows[1], 2, proxy), (rows[2], 3, bypass), (rows[3], 4, script)]:
        row.option, row.value.text = number, text or ''
    options = Options(ctypes.sizeof(Options), None, 4, 0, rows)
    wininet = ctypes.WinDLL('wininet', use_last_error=True)
    wininet.InternetSetOptionW.argtypes = [ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD]
    require(wininet.InternetSetOptionW(None, 75, ctypes.byref(options), ctypes.sizeof(options)), "Windows' proxy setting: %d" % ctypes.get_last_error())
    for changed in (39, 37):  # SETTINGS_CHANGED, REFRESH
        wininet.InternetSetOptionW(None, changed, None, 0)


def run(name, engine, native, apk, framework, out, ui, dialogs, failures, proxy, android_roots, again):
    root = Path(tempfile.gettempdir()) / 'AndroDos filtered שלום'
    files = root / APP_ID / 'first/user/0' / APP_ID / 'files'
    record = {'run': name}

    def need(ok, what):
        if not ok:
            failures.append('%s: %s' % (name, what))
    files.mkdir(parents=True, exist_ok=True)
    (files / 'apps.txt').unlink(missing_ok=True)
    (files / 'filtered').write_text('later' if name == 'later' else '')
    said = lambda key: pick.read_report(files / 'apps.txt').get(key)
    setting = {'proxy': '127.0.0.1:%d' % proxy.port, 'bypass': 'example.com;<local>'}
    windows_proxy(**{'static': setting, 'script': {'script': 'http://127.0.0.1:%d/proxy.pac' % proxy.port}, 'later': {}}[name])
    proxy.take()
    proc, output, readers = apps.start(engine, native / 'runtime', apk, framework, root)
    alive = lambda: proc.poll() is None
    try:
        h = ui.window(420)
        require(h, name + ': no app window')
        if name == 'later':
            need(wait(lambda: said('no_proxy') or not alive(), 60) and said('no_proxy') == 'ok', 'without a proxy: %r' % said('no_proxy'))
            windows_proxy(**setting)
        need(wait(lambda: said('filtered_end') or not alive(), 300) and said('filtered_end'), 'the app did not finish its list')
        time.sleep(1)
        if alive():
            ui.close(ui.window(5) or h)
        proc.wait(timeout=180)
    except Exception as error:
        need(False, '%s: %s' % (type(error).__name__, error))
    finally:
        windows_proxy()
        if alive():
            proc.kill()
            proc.wait()
        for reader in readers:
            reader.join(30)
    report = record['report'] = pick.read_report(files / 'apps.txt')
    seen = record['seen'] = proxy.take()
    stderr = output.get('stderr', '')
    (out / (name + '.stderr.log')).write_text(stderr, encoding='utf-8')
    (out / (name + '.stdout.log')).write_text(output.get('stdout', ''), encoding='utf-8')
    record['exit'] = proc.returncode
    need(proc.returncode == 0, 'run failed: exit %r' % proc.returncode)
    for check in OK + (['proxy_change'] if name == 'later' else []):
        need(report.get(check) == 'ok', '%s: %r' % (check, report.get(check)))
    need(report.get('page') == 'title filtered page', 'the page: %r' % report.get('page'))
    need(report.get('page_untrusted') == 'certificate', "the stranger's page: %r" % report.get('page_untrusted'))
    line = record['roots_line'] = next((l[l.index('ANDRODOS_WINDOWS_ROOTS'):].strip() for l in stderr.splitlines() if 'ANDRODOS_WINDOWS_ROOTS' in l), None)
    numbers = dict(p.split('=') for p in line.split()[1:] if '=' in p) if line else {}
    trusted = 'filter' if name == 'later' else 'company,filter'
    need(numbers.get('made') == ('0' if again else '1') and int(numbers.get('added', 0)) >= trusted.count(',') + 1, "the engine's certificates: %r" % line)
    count, _, own = str(report.get('roots')).partition(' ')
    need(own == trusted and count == str(android_roots + int(numbers.get('added', 0))), 'the certificates the app sees: %r, Android has %d' % (report.get('roots'), android_roots))
    # Requests, not connections: one that is still open carries the next request, so there are fewer of them.
    need(seen.get('CONNECT filtered.androdos.test', 0) >= 1 and seen.get('filtered', 0) >= 14 and seen.get('plain', 0) >= 14, 'the proxy saw %r' % seen)
    need('other example.com' not in seen, 'an exception went through the proxy')
    need(name != 'script' or seen.get('script'), 'Windows did not read the script')
    faults = [l[:200] for l in stderr.splitlines() if pick.FAULTS.search(l)][:5]
    need(not faults, 'faults in the log: %r' % faults)
    need('androdos.test' not in stderr.replace('com.androdos', ''), 'an address in the log')
    return record


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for n in ['engine', 'native-build', 'framework', 'resource-fixture', 'bionic', 'webview-provider', 'webview-bridge', 'output']:
        p.add_argument('--' + n, required=True)
    a = p.parse_args()
    require(platform.system() == 'Windows' and platform.machine().lower() in ['amd64', 'x86_64'], 'Actual Windows x64 required')
    require(os.environ.get('GITHUB_ACTIONS') == 'true' and os.environ.get('RUNNER_ENVIRONMENT') == 'github-hosted',
            "This changes Windows' trusted certificates and proxy: it runs on GitHub's machines only")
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
    android = native / 'runtime/etc/security/cacerts'
    android_roots = sum(1 for f in android.iterdir() if f.is_file()) if android.is_dir() else 0
    require(android_roots > 100, "Android's certificates are missing from the build")
    system = native / 'runtime/system'
    result = {'passed': False, 'windows': platform.platform(), 'image': os.environ.get('ImageOS'), 'image_version': os.environ.get('ImageVersion'),
              'fixture': row, 'android_roots': android_roots, 'runs': [], 'failures': []}

    def save():
        (out / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    ui, dialogs = tests.ProductRunUser(), pick.Dialogs()
    profile, root = 'AndroDos.App.' + APP_ID, Path(tempfile.gettempdir()) / 'AndroDos filtered שלום'
    keys = Path(tempfile.mkdtemp(prefix='androdos-filter-'))
    authorities = None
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
        authorities = Authorities(keys)
        authorities.add('filter')
        authorities.add('company', '-enterprise')
        for name in [EXPIRED, CLIENTS, LEAF]:  # in Windows' list, and not for a web site
            authorities.add(name)
        proxy = Filter(authorities)
        for name, again in [('static', False), ('script', True), ('later', False)]:
            if name == 'later':
                authorities.remove('company', EXPIRED, CLIENTS, LEAF)
            result['runs'].append(run(name, engine, native, apk, framework, out, ui, dialogs, result['failures'], proxy, android_roots, again))
            save()
            print(json.dumps({'run': name, 'failures': [f for f in result['failures'] if f.startswith(name + ':')]}, ensure_ascii=False), flush=True)
        result['passed'] = not result['failures'] and len(result['runs']) == 3
    except Exception as error:
        result['failures'].append('%s: %s' % (type(error).__name__, error))
        raise
    finally:
        windows_proxy()
        if authorities:
            authorities.remove()
        shutil.rmtree(keys, ignore_errors=True)
        tests.delete_app_profile(profile)
        shutil.rmtree(root, ignore_errors=True)
        shutil.rmtree(system, ignore_errors=True)
        save()
    require(result['passed'], 'Filtered network gate failed:\n' + '\n'.join(result['failures']))


if __name__ == '__main__':
    main()
