"""The product's version is stated once, in Directory.Build.props
(AndroDosVersionName). Everything else that names it must say the same:
packaging/androdos.iss (AppVersion, file version, Setup's name) and
.github/workflows/windows.yml (VERSION_NAME and the artifact's name). The
update signing key the manager accepts must be the one the relay accepts."""
import re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
read = lambda name: (ROOT / name).read_text(encoding='utf-8-sig')
props, iss, workflow = read('Directory.Build.props'), read('packaging/androdos.iss'), read('.github/workflows/windows.yml')
version = re.search(r'<AndroDosVersionName>([^<]+)</AndroDosVersionName>', props).group(1)
m = re.fullmatch(r'(\d+\.\d+\.\d+)(?:-beta\.(\d+))?', version)
assert m, version
numeric = '%s.%s' % (m.group(1), m.group(2) or 0)
problems = []
# Setup's file version is MAJOR.MINOR.PATCH.BETA, so a final 0.2.0 (0.2.0.0) would look older to Windows than its betas (0.2.0.19).
if m.group(1) == '0.2.0' and not m.group(2):
    problems.append('a final version needs a number above the betas\', such as 1.0.0: its file version would be below theirs')


def same(what, found, expected):
    if found != expected:
        problems.append('%s: %r, expected %r' % (what, found, expected))


same('Version', re.search(r'<Version>([^<]+)', props).group(1), m.group(1))
same('FileVersion', re.search(r'<FileVersion>([^<]+)', props).group(1), numeric)
same('androdos.iss AppVersion', re.search(r'#define AppVersion "([^"]+)"', iss).group(1), version)
same('androdos.iss VersionInfoVersion', re.search(r'^VersionInfoVersion=(.+?)\s*$', iss, re.M).group(1), numeric)
same('androdos.iss OutputBaseFilename', re.search(r'^OutputBaseFilename=(.+?)\s*$', iss, re.M).group(1), 'AndroDos-Setup-%s-x64' % version)
same('windows.yml VERSION_NAME', re.search(r'^  VERSION_NAME: (\S+)', workflow, re.M).group(1), version)
same('windows.yml artifact names', sorted(set(re.findall(r'name: AndroDos-(\S+)-windows-x64', workflow))), [version])
keys = re.findall(r'"([A-Za-z0-9+/]{43}=)"', re.search(r'ProductKeys = \[([^\]]*)\]', read('src/AndroDos.Core/Updates.cs')).group(1))
relay = re.search(r'^UPDATE_PUBLIC_KEYS = "([^"]*)"', read('services/report-relay/wrangler.toml'), re.M).group(1).split(',')
same('relay UPDATE_PUBLIC_KEYS', relay, keys)
if problems:
    sys.exit('\n'.join(problems))
print('version identity:', version, numeric)
