"""M3 app matrix (docs/APP-COMPATIBILITY.md): merge the Windows shards of both
hosts into one report (app-matrix.json) and a markdown table (app-matrix.md):
per app its version, packaged ABIs, and per host and pass (CPU drawing, GPU
WARP) the result and the first failure's class; then the failure classes
ranked by how many apps each blocks. With --history (earlier merged
reports) it also lists the apps that passed every pass on every host in each
of them: the candidates for the regression list. A report, never a gate:
the regression apps are gated by app-matrix-run.py --regression.
"""
import argparse, importlib.util, json
from collections import Counter, OrderedDict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('app_matrix_classify', ROOT / 'scripts/app-matrix-classify.py')
classifier = importlib.util.module_from_spec(spec)
spec.loader.exec_module(classifier)


def merge(reports, lock):
    order = [a['id'] for a in lock['apps']] + ['com.whatsapp']
    rows = OrderedDict()
    hosts = sorted({r['host'] for r in reports})
    for report in reports:
        for app in report['apps']:
            row = rows.setdefault(app['id'], {k: app.get(k) for k in ('id', 'name', 'area', 'version_name', 'version_code', 'abis', 'abi_class')})
            row.setdefault('hosts', {})[report['host']] = app['passes']
    ordered = [rows[i] for i in order if i in rows] + [r for i, r in rows.items() if i not in order]
    for row in ordered:
        passes = [p for h in row['hosts'].values() for p in h.values()]
        row['passed_everywhere'] = bool(passes) and all(p.get('passed') for p in passes) and set(row['hosts']) == set(hosts)
        classes = [p.get('class') for p in passes if not p.get('passed') and p.get('class')]
        # The app's class: the first failing pass's, CPU on the first host first.
        row['class'] = None if row['passed_everywhere'] else (classes[0] if classes else 'other')
        first = next((p for h in hosts for m in ('cpu', 'gpu') for p in [row['hosts'].get(h, {}).get(m)] if p and not p.get('passed')), None)
        row['reason'] = first.get('reason') if first else None
        row['lines'] = (first or {}).get('lines', [])[:8]
        row['partial'] = not row['passed_everywhere'] and any(p.get('passed') for p in passes)
    return hosts, ordered


def table(hosts, rows):
    head = ['App', 'Version', 'ABI'] + ['%s %s' % (h.replace('windows-', 'win'), m.upper()) for h in hosts for m in ('cpu', 'gpu')] + ['Failure class', 'First failure']
    out = ['| ' + ' | '.join(head) + ' |', '|' + '---|' * len(head)]
    for r in rows:
        esc = lambda text: str(text).replace('|', '\\|')
        cells = [('%s (`%s`)' % (esc(r.get('name') or r['id']), r['id'])), esc('%s (%s)' % (r.get('version_name'), r.get('version_code'))), r.get('abi_class') or '']
        for h in hosts:
            for m in ('cpu', 'gpu'):
                p = r['hosts'].get(h, {}).get(m)
                cells.append('—' if p is None else ('pass' if p.get('passed') else 'FAIL'))
        reason = (r.get('reason') or '').replace('|', '\\|').replace('\n', ' ')
        cells += [r['class'] or '—', reason[:140]]
        out.append('| ' + ' | '.join(cells) + ' |')
    return '\n'.join(out)


def ranking(rows):
    counts = Counter(r['class'] for r in rows if r['class'])
    return [{'class': c, 'apps': n, 'ids': [r['id'] for r in rows if r['class'] == c]} for c, n in counts.most_common()]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--shards', required=True, help='Directory holding the shard reports (any depth: */report.json)')
    p.add_argument('--lock', default=str(ROOT / 'art/framework/app-matrix.lock.json'))
    p.add_argument('--history', nargs='*', default=[], help='Earlier app-matrix.json files')
    p.add_argument('--run-id', default='')
    p.add_argument('--reclassify', action='store_true', help='Classify every pass again from its log with this classifier')
    p.add_argument('--output', required=True)
    a = p.parse_args()
    lock = json.loads(Path(a.lock).read_text())
    files = [(f, json.loads(f.read_text(encoding='utf-8'))) for f in sorted(Path(a.shards).rglob('report.json'))]
    files = [(f, r) for f, r in files if 'shard' in r and not r.get('regression')]
    reports = [r for _, r in files]
    if a.reclassify:
        # The classes again from each pass's own log (beside its shard report), with this classifier.
        for f, report in files:
            for app in report['apps']:
                for p in app['passes'].values():
                    log = f.parent / (p.get('log') or 'none')
                    if not log.is_file() or p.get('infrastructure') or p.get('error'):
                        continue
                    found = classifier.classify(dict(p, run=None), log.read_text(encoding='utf-8', errors='replace'), app.get('abis') or [], report.get('limits'))
                    p.update({k: found[k] for k in ('class', 'reason', 'lines', 'missing_services_seen', 'unimplemented_syscalls_seen')})
    hosts, rows = merge(reports, lock)
    rank = ranking(rows)
    shards = sorted((r['host'], r['shard']) for r in reports)
    expected = {(h, s) for h in hosts for s in range(max([r['shards'] for r in reports] or [0]))}
    merged = {'run_id': a.run_id, 'hosts': hosts, 'shards': shards, 'missing_shards': sorted(expected - set(shards)), 'limits': lock['smoke'],
              'apps': rows, 'fdroid_apps': sum(1 for r in rows if r['id'] != 'com.whatsapp'),
              'passed_everywhere': [r['id'] for r in rows if r['passed_everywhere']], 'partial': [r['id'] for r in rows if r['partial']],
              'classes_ranked': rank}
    history = [json.loads(Path(h).read_text()) for h in a.history]
    every = [merged] + history
    merged['regression_candidates'] = [r['id'] for r in rows if r['id'] != 'com.whatsapp' and all(r['id'] in run.get('passed_everywhere', []) for run in every)]
    merged['regression_candidate_runs'] = len(every)
    out = Path(a.output)
    out.mkdir(parents=True, exist_ok=True)
    (out / 'app-matrix.json').write_text(json.dumps(merged, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    md = ['# M3 app matrix%s' % (' (run %s)' % a.run_id if a.run_id else ''), '',
          'Hosts: %s. Smoke: window within %d s, first frame within %d ms, drawn, a click and a key, closed by its window, clean exit, guest environment.' % (
              ', '.join(hosts), lock['smoke']['window_seconds'], lock['smoke']['first_frame_ms']),
          'Passed every pass on every host: %d of %d F-Droid apps.%s' % (
              sum(1 for r in rows if r['passed_everywhere'] and r['id'] != 'com.whatsapp'), merged['fdroid_apps'],
              ' Missing shards: %s.' % merged['missing_shards'] if merged['missing_shards'] else ''), '',
          table(hosts, rows), '', '## Failure classes ranked by apps blocked', '']
    md += ['| Class | Apps | Which |', '|---|---|---|'] + ['| %s | %d | %s |' % (c['class'], c['apps'], ', '.join(c['ids'])) for c in rank]
    md += ['', 'Regression candidates (passed everywhere in %d run(s)): %s' % (len(every), ', '.join(merged['regression_candidates']) or 'none')]
    (out / 'app-matrix.md').write_text('\n'.join(md) + '\n', encoding='utf-8')
    print('\n'.join(md))


if __name__ == '__main__':
    main()
