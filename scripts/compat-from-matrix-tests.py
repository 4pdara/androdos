"""Tests for scripts/compat-from-matrix.py (python scripts/compat-from-matrix-tests.py)."""
import importlib.util
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('compat_from_matrix', ROOT / 'scripts/compat-from-matrix.py')
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)

A, B = 'a' * 64, 'b' * 64
LOCK = {'apps': [
    {'id': 'org.example.works', 'version_code': 10, 'signer_sha256': [B, A]},
    {'id': 'org.example.partial', 'version_code': 20, 'signer_sha256': [A]},
    {'id': 'org.example.broken', 'version_code': 30, 'signer_sha256': [A]},
    {'id': 'org.example.other', 'version_code': 40, 'signer_sha256': [A.upper()]},
]}
DATE = '2026-12-21'


def artifact(apps):
    """The app-matrix-report artifact format (scripts/app-matrix-report.py)."""
    rows = []
    for app_id, version, passes in apps:
        hosts = {h: {mode: {'passed': ok} for mode, ok in modes.items()} for h, modes in passes.items()}
        runs = [ok for modes in passes.values() for ok in modes.values()]
        rows.append({'id': app_id, 'version_code': version, 'hosts': hosts, 'passed_everywhere': all(runs),
                     'partial': not all(runs) and any(runs)})
    return {'apps': rows}


def by_package(result):
    return {e['package']: e for e in result['entries']}


def test_artifact_statuses_versions_and_signers():
    report = artifact([
        ('org.example.works', 10, {'windows-2022': {'cpu': True, 'gpu': True}, 'windows-2025': {'cpu': True, 'gpu': True}}),
        ('org.example.partial', 20, {'windows-2022': {'cpu': True, 'gpu': False}, 'windows-2025': {'cpu': False, 'gpu': False}}),
        ('org.example.broken', 30, {'windows-2022': {'cpu': False, 'gpu': False}}),
        ('org.example.other', 41, {'windows-2022': {'cpu': True, 'gpu': True}}),
        ('com.whatsapp', 1, {'windows-2022': {'cpu': True, 'gpu': True}}),
    ])
    result, skipped = m.build([('r', report)], LOCK, DATE)
    assert m.check(result) == [], m.check(result)
    got = by_package(result)
    assert set(got) == {'org.example.works', 'org.example.partial'}, got
    assert got['org.example.works'] == {'package': 'org.example.works', 'versionCode': {'min': 10, 'max': 10},
                                        'signerSha256': A + ',' + B, 'status': 'works', 'source': 'ci', 'updated': DATE}
    assert got['org.example.partial']['status'] == 'partial'
    assert any('com.whatsapp' in s for s in skipped) and any('org.example.other' in s and '41' in s for s in skipped), skipped


def test_validation_record_formats():
    record = {'baseline': {'apps': [{'id': 'org.example.works', 'version_code': 10, 'passes': {'windows-2022': {'cpu': False, 'gpu': False}}}]},
              'after_fixes': {'apps': [{'id': 'org.example.works', 'version_code': 10, 'passes': {'windows-2022': {'cpu': True, 'gpu': True}},
                                        'passed_everywhere': True}]}}
    result, _ = m.build([('v', record)], LOCK, DATE)
    assert by_package(result)['org.example.works']['status'] == 'works'
    ids_only = {'passed_everywhere': ['org.example.works', 'com.whatsapp'], 'partial': ['org.example.partial']}
    result, _ = m.build([('ids', ids_only)], LOCK, DATE)
    assert {e['package']: e['status'] for e in result['entries']} == {'org.example.works': 'works', 'org.example.partial': 'partial'}
    # Later reports win: an app that failed in a later run is no longer listed.
    later = artifact([('org.example.works', 10, {'windows-2022': {'cpu': False, 'gpu': False}})])
    result, _ = m.build([('ids', ids_only), ('later', later)], LOCK, DATE)
    assert 'org.example.works' not in by_package(result)
    # Count-only records (no per-app lists) give no entries.
    result, _ = m.build([('counts', {'apps': {'before': {'passed_everywhere': 45}}})], LOCK, DATE)
    assert result['entries'] == []


def test_merge_keeps_reports_and_replaces_ci():
    existing = {'schema': m.SCHEMA, 'updated': '2026-12-01', 'entries': [
        {'package': 'org.example.reported', 'versionCode': 'any', 'signerSha256': A, 'status': 'partial', 'source': 'reports', 'updated': '2026-12-01'},
        {'package': 'org.example.works', 'versionCode': {'min': 9, 'max': 9}, 'signerSha256': A, 'status': 'works', 'source': 'ci', 'updated': '2026-12-01'},
    ]}
    report = artifact([('org.example.works', 10, {'windows-2022': {'cpu': True, 'gpu': True}})])
    result, _ = m.build([('r', report)], LOCK, DATE, existing)
    assert m.check(result) == []
    assert [(e['package'], e['source'], e['versionCode']) for e in result['entries']] == [
        ('org.example.works', 'ci', {'min': 10, 'max': 10}), ('org.example.reported', 'reports', 'any')], result


def test_check_matches_the_manager_rules():
    good = {'schema': m.SCHEMA, 'updated': DATE, 'entries': [
        {'package': 'org.example.a', 'versionCode': 'any', 'signerSha256': A, 'status': 'works', 'source': 'ci', 'updated': DATE}]}
    assert m.check(good) == []
    for change in [{'status': 'broken'}, {'source': 'owner'}, {'versionCode': {'min': 3, 'max': 2}}, {'versionCode': 'all'},
                   {'signerSha256': A.upper()}, {'package': 'single'}, {'updated': '2026-02-30'}, {'note': 'x'}]:
        bad = json.loads(json.dumps(good))
        bad['entries'][0].update(change)
        assert m.check(bad), change
    assert m.check(dict(good, schema='androdos-compat/2'))


def test_real_lock_and_record():
    lock = json.loads((ROOT / 'art/framework/app-matrix.lock.json').read_text(encoding='utf-8'))
    record = json.loads((ROOT / 'docs/validation/windows-app-matrix-2026-12-14.json').read_text(encoding='utf-8'))
    result, skipped = m.build([('record', record)], lock, DATE)
    assert m.check(result) == [] and len(result['entries']) == len(record['after_fixes']['passed_everywhere'])
    editor = by_package(result)['org.billthefarmer.editor']
    assert editor['versionCode'] == {'min': 198, 'max': 198}
    assert editor['signerSha256'] == 'dc44ca63efa2980355d9bc4e90897f6b66e0c26ee30b0190c89a6f6b2b13cc09'


if __name__ == '__main__':
    names = [n for n in dict(globals()) if n.startswith('test_')]
    for name in names:
        globals()[name]()
        print('PASS', name)
    print('%d/%d passed' % (len(names), len(names)))
