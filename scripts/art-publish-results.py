"""Expose compact, real ART diagnostics in CI logs as well as downloadable artifacts."""
from pathlib import Path
import hashlib,json,os,re
root=Path('artifacts/art-probe-results');raw=(root/'report.json').read_bytes();r=json.loads(raw)
result={k:r[k] for k in ['art_commit','target','platform','status','compiled_units','attempted_units','source_verification','source_modified','applied_patches','include_adjustments','generated_headers','generator_steps','probe_configuration','objects','full_art_build_attempted','libart_linked','java_executed','apk_executed']}
result['full_report_sha256']=hashlib.sha256(raw).hexdigest()
result['workflow_commit']=os.environ.get('GITHUB_SHA')
result['setup']=r['setup']
result['compiler_identification']=[]
for setup in r['setup']:
    log=(root/setup['log']).read_text()
    result['compiler_identification'] += [line for line in log.splitlines() if 'compiler identification' in line]
result['aconfig']={key:r['aconfig_generation'][key] for key in ['mode','production_configuration','release_values_supplied','tool','files']}
result['apex_generation']={key:r['apex_generation'][key] for key in ['status','inputs_verified','files','steps']}
result['apex_generated_compilation']=r['apex_generated_compilation']
result['apex_parser_roundtrip']=r['apex_parser_roundtrip']
snapshot=Path('artifacts/art-source-snapshot')
result['source_snapshot']=json.loads((snapshot/'snapshot-report.json').read_text())
result['source_manifest_sha256']=hashlib.sha256((snapshot/'source-manifest.json').read_bytes()).hexdigest()
result['units']=[]
for unit in r['translation_units']:
    log=(root/unit['log']).read_text()
    errors=list(dict.fromkeys(line.strip()[:1400] for line in log.splitlines() if re.search(r'\berror\s*:|\berror C\d+:',line)))
    result['units'].append({key:unit[key] for key in ['source','source_sha256','exit','missing_headers','attempts']} | {'errors':errors[:12]})
(root/'compact-report.json').write_text(json.dumps(result,indent=2)+'\n')
print('ART_BRINGUP_JSON_BEGIN')
print(json.dumps(result,separators=(',',':')))
print('ART_BRINGUP_JSON_END')
