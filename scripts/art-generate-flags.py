"""Generate real ART flags with the pinned upstream aconfig binary in test mode."""
if not __debug__:
    raise RuntimeError('Optimized Python disables required validation; run without -O')
from pathlib import Path
import argparse,base64,hashlib,json,os,subprocess,urllib.request
p=argparse.ArgumentParser();p.add_argument('--snapshot',required=True);p.add_argument('--tool-cache');p.add_argument('--mode',choices=['test','force-read-only','production'],default='test');a=p.parse_args()
root=Path(__file__).resolve().parents[1];snapshot=Path(a.snapshot).resolve();lock=json.loads((root/'art/generator-tool.lock.json').read_text());out=snapshot/'generated-flags';out.mkdir(exist_ok=True)
assert os.name!='nt','The pinned generator is a Linux build-host tool, not a Windows runtime'
manifest=json.loads((snapshot/'source-manifest.json').read_text());decl=snapshot/'source/art/build/flags/art-flags.aconfig';spec=next(x for x in manifest if x['file']==str(decl.relative_to(snapshot)))
assert hashlib.sha256(decl.read_bytes()).hexdigest()==spec['sha256']
tool=Path(a.tool_cache).resolve() if a.tool_cache else snapshot.parent/'art-generator-aconfig'
if not tool.exists():
    with urllib.request.urlopen(lock['url'],timeout=45) as r:data=base64.b64decode(r.read(16*1024*1024))
    assert len(data)==lock['bytes'] and hashlib.sha256(data).hexdigest()==lock['sha256'];tool.write_bytes(data)
assert hashlib.sha256(tool.read_bytes()).hexdigest()==lock['sha256'];tool.chmod(0o700)
commands=[[str(tool),'create-cache','--package','com.android.art.flags','--container','com.android.art','--declarations',str(decl),'--cache',str(out/'flags.cache')],[str(tool),'create-cpp-lib','--cache',str(out/'flags.cache'),'--mode',a.mode,'--out',str(out)]]
if a.mode == 'production':
    commands[0] += ['--default-permission','read_only']
steps=[]
for i,command in enumerate(commands):
    r=subprocess.run(command,capture_output=True,text=True,timeout=60);(out/f'generator-{i}.log').write_text(r.stdout+r.stderr);steps.append({'command':command,'exit':r.returncode});r.check_returncode()
assert (out/'include/com_android_art_flags.h').stat().st_size>0 and (out/'com_android_art_flags.cc').stat().st_size>0
files=[{'file':str(f.relative_to(snapshot)),'bytes':f.stat().st_size,'sha256':hashlib.sha256(f.read_bytes()).hexdigest()} for f in out.rglob('*') if f.is_file() and f.name!='report.json']
report={'tool':lock,'input':spec,'mode':a.mode,'default_permission':('read_only' if a.mode=='production' else None),'release_values_supplied':False,'production_configuration':False,'steps':steps,'files':files,'art_built':False,'java_executed':False}
(out/'report.json').write_text(json.dumps(report,indent=2)+'\n');print(f'Original aconfig generated ART C++ flags in {a.mode} mode; no release values supplied, not a production configuration')
