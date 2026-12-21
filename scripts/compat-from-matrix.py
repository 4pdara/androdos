"""Build the CI part of the AndroDos compatibility list (services/report-relay
GET /v1/compat, schema androdos-compat/1; AndroDos.Core CompatList) from app
matrix results.

Inputs (--report, one or more, later files win for the same app):
  * the app-matrix-report artifact (app-matrix.json from
    scripts/app-matrix-report.py): "apps" with per-host passes under "hosts",
    "passed_everywhere" and "partial" per app;
  * a docs/validation/*.json record of a matrix run: "apps" with per-host
    "passes" (true/false or {"passed": ...}), or blocks such as "after_fixes"
    / "after" / "baseline" holding them, or only a "passed_everywhere" list.

Each app is matched to the matrix lock (art/framework/app-matrix.lock.json),
which pins the package, the version and the signer certificate. An app counts
only when the report's version is the locked one (a result is about one APK):
  passed every pass on every host  -> status "works"
  passed some passes               -> status "partial"
  passed none                      -> not listed (the list makes no "broken"
                                      claims from CI)
Apps that are not in the lock (no signer pin, e.g. com.whatsapp) are skipped.

With --merge, entries of an existing list whose source is "reports" are kept,
and its "ci" entries are replaced. The result is checked with the same rules
the relay and the manager apply before it is written.

  python scripts/compat-from-matrix.py --report app-matrix.json --output compat.json
  python scripts/compat-from-matrix.py --report docs/validation/windows-app-matrix-2026-12-14.json \
      --merge current-compat.json --date 2026-12-21 --output compat.json

Upload (owner, services/report-relay/README.md):
  curl -X PUT -H "Authorization: Bearer $ADMIN_TOKEN" -H "content-type: application/json" \
       --data-binary @compat.json https://RELAY/v1/compat
"""
import argparse
import datetime
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCHEMA = 'androdos-compat/1'
PACKAGE = re.compile(r'^[A-Za-z][A-Za-z0-9_]*(\.[A-Za-z][A-Za-z0-9_]*)+$')
SIGNERS = re.compile(r'^[0-9a-f]{64}(,[0-9a-f]{64}){0,9}$')
DATE = re.compile(r'^\d{4}-\d{2}-\d{2}$')
ENTRY_KEYS = {'package', 'versionCode', 'signerSha256', 'status', 'source', 'updated'}


def is_date(text):
    if not isinstance(text, str) or not DATE.match(text):
        return False
    try:
        datetime.date.fromisoformat(text)
        return True
    except ValueError:
        return False


def check(lst):
    """The rules of AndroDos.Core CompatList.Parse and the relay's validateCompat."""
    errors = []
    if set(lst) != {'schema', 'updated', 'entries'}:
        errors.append('top-level keys: %s' % sorted(lst))
    if lst.get('schema') != SCHEMA:
        errors.append('schema')
    if not is_date(lst.get('updated')):
        errors.append('updated')
    entries = lst.get('entries')
    if not isinstance(entries, list) or len(entries) > 20000:
        return errors + ['entries']
    for i, e in enumerate(entries):
        at = 'entries[%d]' % i
        if not isinstance(e, dict) or set(e) != ENTRY_KEYS:
            errors.append(at + ': keys')
            continue
        if not isinstance(e['package'], str) or len(e['package']) > 200 or not PACKAGE.match(e['package']):
            errors.append(at + ': package')
        if not isinstance(e['signerSha256'], str) or not SIGNERS.match(e['signerSha256']):
            errors.append(at + ': signerSha256')
        v = e['versionCode']
        if v != 'any':
            ok = isinstance(v, dict) and set(v) == {'min', 'max'} and all(
                isinstance(v[k], int) and not isinstance(v[k], bool) and 0 <= v[k] <= 2 ** 53 - 1 for k in ('min', 'max'))
            if not ok or v['min'] > v['max']:
                errors.append(at + ': versionCode')
        if e['status'] not in ('works', 'partial'):
            errors.append(at + ': status')
        if e['source'] not in ('ci', 'reports'):
            errors.append(at + ': source')
        if not is_date(e['updated']):
            errors.append(at + ': updated')
    return errors


def passed(value):
    """A pass as the reports spell it: true/false, or {"passed": bool, ...}."""
    if isinstance(value, bool):
        return value
    if isinstance(value, dict):
        return value.get('passed') is True
    return False


def app_results(report):
    """{app id: (version_code or None, 'works' | 'partial' | None)} from one report document."""
    blocks = [report]
    if not isinstance(report.get('apps'), list):
        blocks = [report[k] for k in ('after_fixes', 'after', 'baseline') if isinstance(report.get(k), dict)][:1] or [report]
    results = {}
    for block in blocks:
        apps = block.get('apps')
        if isinstance(apps, list) and apps and isinstance(apps[0], dict):
            for app in apps:
                app_id = app.get('id')
                if not isinstance(app_id, str):
                    continue
                hosts = app.get('hosts') or app.get('passes') or {}
                runs = [passed(p) for h in hosts.values() if isinstance(h, dict) for p in h.values()]
                if 'passed_everywhere' in app:
                    everywhere = app['passed_everywhere'] is True
                else:
                    everywhere = bool(runs) and all(runs)
                some = everywhere or app.get('partial') is True or any(runs)
                status = 'works' if everywhere else ('partial' if some else None)
                results[app_id] = (app.get('version_code'), status)
        elif isinstance(block.get('passed_everywhere'), list):
            for app_id in block['passed_everywhere']:
                if isinstance(app_id, str):
                    results[app_id] = (None, 'works')
            for app_id in block.get('partial') or []:
                if isinstance(app_id, str) and app_id not in results:
                    results[app_id] = (None, 'partial')
    return results


def build(reports, lock, date, existing=None):
    locked = {a['id']: a for a in lock['apps']}
    merged, skipped = {}, []
    for name, report in reports:
        for app_id, (version, status) in app_results(report).items():
            pin = locked.get(app_id)
            if pin is None:
                skipped.append('%s: not in the matrix lock (no signer pin)' % app_id)
                continue
            if version is not None and version != pin['version_code']:
                skipped.append('%s: %s tested versionCode %s, the lock pins %s' % (app_id, name, version, pin['version_code']))
                continue
            merged[app_id] = status
    entries = []
    for app_id, status in merged.items():
        if status is None:
            continue
        pin = locked[app_id]
        signers = ','.join(sorted(s.lower() for s in pin['signer_sha256']))
        entries.append({'package': app_id, 'versionCode': {'min': pin['version_code'], 'max': pin['version_code']},
                        'signerSha256': signers, 'status': status, 'source': 'ci', 'updated': date})
    kept = [e for e in (existing or {}).get('entries', []) if e.get('source') == 'reports']
    entries = sorted(entries, key=lambda e: e['package']) + kept
    return {'schema': SCHEMA, 'updated': date, 'entries': entries}, skipped


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--report', nargs='+', required=True, help='app-matrix.json or docs/validation/*.json; later files win')
    p.add_argument('--lock', default=str(ROOT / 'art/framework/app-matrix.lock.json'))
    p.add_argument('--merge', help='An existing list: its "reports" entries are kept')
    p.add_argument('--date', default=datetime.date.today().isoformat(), help='The updated date, YYYY-MM-DD (default today)')
    p.add_argument('--output', required=True)
    a = p.parse_args()
    if not is_date(a.date):
        sys.exit('--date must be YYYY-MM-DD')
    lock = json.loads(Path(a.lock).read_text(encoding='utf-8'))
    reports = [(r, json.loads(Path(r).read_text(encoding='utf-8'))) for r in a.report]
    existing = None
    if a.merge:
        existing = json.loads(Path(a.merge).read_text(encoding='utf-8'))
        problems = check(existing)
        if problems:
            sys.exit('The list to merge does not check out: %s' % problems[:5])
    result, skipped = build(reports, lock, a.date, existing)
    problems = check(result)
    if problems:
        sys.exit('The built list does not check out: %s' % problems[:5])
    Path(a.output).write_text(json.dumps(result, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    counts = {s: sum(1 for e in result['entries'] if e['status'] == s and e['source'] == 'ci') for s in ('works', 'partial')}
    print('%d entries (CI: %d works, %d partial; reports kept: %d) -> %s' % (
        len(result['entries']), counts['works'], counts['partial'],
        sum(1 for e in result['entries'] if e['source'] == 'reports'), a.output))
    for line in skipped:
        print('skipped ' + line)


if __name__ == '__main__':
    main()
