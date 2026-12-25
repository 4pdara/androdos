"""usage, in a checkout of main: pin-windows.py ENGINE_RUN GATE_RUN ENGINE_VERSION. Writes the pins of windows.yml, read from the runs' own artifacts (docs/RELEASE-STEPS.md)."""
import hashlib, json, re, subprocess, sys, zipfile, io, pathlib
engine, gate, version = sys.argv[1:4]
R = 'repos/4pdara/androdos/actions/'
def gh(path, raw=False):
    out = subprocess.run(['gh', 'api', path], capture_output=True, check=True).stdout
    return out if raw else json.loads(out)
def run(i, path, branch=None):
    r = gh(R + 'runs/' + i)
    assert r['path'] == path and r['conclusion'] == 'success', (i, r['path'], r['status'], r['conclusion'])
    assert branch is None or r['head_branch'] == branch, r['head_branch']
    subprocess.run(['git', 'merge-base', '--is-ancestor', r['head_sha'], 'origin/main'], check=True)
    return r['head_sha']
def artifact(i, name):
    a = [x for x in gh(R + f'runs/{i}/artifacts?per_page=100')['artifacts'] if x['name'] == name]
    assert len(a) == 1, (name, len(a))
    return zipfile.ZipFile(io.BytesIO(gh(R + f"artifacts/{a[0]['id']}/zip", True)))
sha = lambda b: hashlib.sha256(b).hexdigest()
ec = run(engine, '.github/workflows/installer-windows.yml', 'main')
gc = run(gate, '.github/workflows/art-dex-windows.yml')
setup = f'AndroDos-Engine-Setup-{version}-x64.exe'
def one(z, end):
    n = [x for x in z.namelist() if x.endswith(end)]
    assert len(n) == 1, (end, n)
    return sha(z.read(n[0]))
zi, zf, zb = artifact(engine, 'androdos-engine-installer'), artifact(engine, 'androdos-installer-test-fixture'), artifact(gate, 'androdos-owner-test-bundle')
pins = {'ENGINE_RUN': f"'{engine}'", 'ENGINE_COMMIT': ec, 'GATE_RUN': f"'{gate}'", 'GATE_COMMIT': gc, 'ENGINE_SETUP': setup, 'ENGINE_VERSION': version,
        'ENGINE_SETUP_SHA256': one(zi, setup), 'FIXTURE_SHA256': one(zf, 'resource-fixture.apk')}
for k, f in (('BASE', 'base'), ('IW', 'split_config.iw'), ('MDPI', 'split_config.mdpi'), ('X86_64', 'split_config.x86_64'), ('FEATURE', 'split_feature')):
    pins[f'SPLIT_{k}_SHA256'] = one(zb, f'apps/split-fixture/{f}.apk')
pins['STORE_FIXTURE_SHA256'] = one(zb, 'apps/store-fixture.apk')
p = pathlib.Path('.github/workflows/windows.yml'); s = p.read_bytes().decode()
for k, v in pins.items():
    s, n = re.subn(rf'(?m)^  {k}: [^\r\n]*', f'  {k}: {v}', s); assert n == 1, k
    print(k, v)
p.write_bytes(s.encode())
