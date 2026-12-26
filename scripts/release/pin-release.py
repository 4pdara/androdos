"""usage, in a checkout of main: pin-release.py DESKTOP_RUN BETA_NUMBER, or DESKTOP_RUN VERSION for a final version, such as 1.0.0. Writes the pins of release-alpha.yml from windows.yml's and from the desktop run's own artifact (docs/RELEASE-STEPS.md)."""
import re, sys, pathlib
sys.argv, desk, beta = [sys.argv[0]], sys.argv[1], sys.argv[2]
src = pathlib.Path(__file__).with_name('pin-windows.py').read_text().split("ec = run(")[0].replace("engine, gate, version = sys.argv[1:4]", "")
exec(src)
final = re.fullmatch(r'\d+\.\d+\.\d+', beta) is not None
name = beta if final else f'0.2.0-beta.{beta}'
dc = run(desk, '.github/workflows/windows.yml', 'main')
z = artifact(desk, f'AndroDos-{name}-windows-x64')
zs = artifact(desk, 'androdos-third-party-sources')
w = pathlib.Path('.github/workflows/windows.yml').read_text(encoding='utf-8')
pin = lambda k: re.search(rf'(?m)^  {k}: (\S+)', w).group(1)
at = lambda f: sha(z.read([n for n in z.namelist() if n.endswith(f)][0]))
setup, zipn = f'AndroDos-Setup-{name}-x64.exe', f'AndroDos-{name}-win-x64.zip'
assert at(pin('ENGINE_SETUP')) == pin('ENGINE_SETUP_SHA256')
new = {'TAG': f'v{name}', 'TITLE': f'AndroDos {name}' if final else f'AndroDos 0.2.0 beta {beta} (גרסת בדיקה)', 'DESKTOP_RUN': f"'{desk}'", 'DESKTOP_COMMIT': dc, 'DESKTOP_ARTIFACT': f'AndroDos-{name}-windows-x64',
       'DESKTOP_SETUP': setup, 'SOURCES_ARCHIVE': f'AndroDos-{name}-third-party-sources.tar.gz', 'SOURCES_SHA256': sha([zs.read(n) for n in zs.namelist() if n.endswith('third-party-sources.tar.gz')][0]), 'DESKTOP_SETUP_SHA256': at(setup), 'DESKTOP_ZIP': zipn, 'DESKTOP_ZIP_SHA256': at(zipn), **{k: pin(k) for k in ('ENGINE_RUN', 'ENGINE_COMMIT', 'ENGINE_SETUP', 'ENGINE_SETUP_SHA256')}}
p = pathlib.Path('.github/workflows/release-alpha.yml'); s = p.read_bytes().decode()
for k, v in new.items():
    s, n = re.subn(rf'(?m)^      {k}: [^\r\n]*', lambda m: f'      {k}: {v}', s); assert n == 1, k
    print(k, v)
s, n = re.subn(r'the full gate \d+', 'the full gate ' + pin('GATE_RUN').strip("'"), s); assert n == 1
p.write_bytes(s.encode())
