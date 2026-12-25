"""In AndroDos's place for the store fixture (scripts/location-windows-tests.py, run
"install"): the engine starts it as it starts AndroDos.exe for an app that wants
to install another (engine/src/install.cpp, art/framework/INSTALL-HOST.md).

  install-answer.py --root DATA_ROOT --install-from APP_ID N

Records what it was given in DATA_ROOT/APP_ID/installs-seen.txt, one JSON line a
request, tries to change a file, which must not work, and answers as a user would:
the first is installed, the third is not whole, the others are cancelled."""
import json, sys
from pathlib import Path

ANSWERS = {'1': 'installed com.example.one', '3': 'failed Not a whole app'}

_, _, root, option, app, number = sys.argv
home = Path(root) / '.system' / app[7:] if app.startswith('system:') else Path(root) / app
folder = home / 'installs' / number
files = {p.name: p.read_text(encoding='utf-8') for p in sorted(folder.glob('*.apk'))}
try:
    with open(folder / '1.apk', 'r+b') as file:
        file.write(b'!')
    changed = True
except OSError:
    changed = False
with open(home / 'installs-seen.txt', 'a', encoding='utf-8') as out:
    out.write(json.dumps({'number': number, 'option': option, 'files': files, 'changed': changed}) + '\n')
passing = folder / 'result.new'
passing.write_bytes((ANSWERS.get(number, 'cancelled') + '\n').encode())  # byte for byte as AppInstalls.cs writes it: no CR
passing.rename(folder / 'result.txt')
