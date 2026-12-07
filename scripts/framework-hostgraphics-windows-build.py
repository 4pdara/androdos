"""Compile AOSP's host buffer queue and UI types; no physical display/UI claim.

The upstream host display reports synthetic geometry. It is used only by the
CPU component profile, never as evidence that a Windows window was presented.
"""
import argparse,concurrent.futures,importlib.util,json,re,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('graphics_sources',ROOT/'scripts/framework-skia-windows-build.py');graphics=importlib.util.module_from_spec(spec);spec.loader.exec_module(graphics)
sha=graphics.sha;read=graphics.read;require=graphics.require
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['sources','dependencies','hwui','output']:p.add_argument('--'+name,required=True)
    p.add_argument('--jobs',type=int,default=3);a=p.parse_args();require(1<=a.jobs<=8,'Use one to eight workers')
    sources=Path(a.sources).resolve();deps=Path(a.dependencies).resolve();hwui=Path(a.hwui).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);objects=out/'objects';objects.mkdir()
    report={'compiled':False,'linked':False,'java_executed':False,'ui_verified':False,'physical_display_verified':False,'builder_sha256':sha(Path(__file__)),'sources':[],'display_profile':'Unmodified AOSP synthetic host display; CPU component only'}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    save()
    try:
        graphics.checked_snapshot(sources,ROOT/'art/framework/graphics-inputs.lock.json');graphics.checked_snapshot(deps,ROOT/'art/framework/hwui-inputs.lock.json')
        h=read(hwui/'report.json');require(h['compiled'] and h['complete_host_target_compiled'] and h['translation_units']==81+len(h.get('gpu_units',[])) and h['builder_sha256']==sha(ROOT/'scripts/framework-hwui-windows-build.py'),'Complete checked HWUI host profile required')
        require(h['graphics_source_report_sha256']==sha(sources/'report.json') and h['dependency_source_report_sha256']==sha(deps/'report.json'),'Mixed HWUI source profiles')
        root=sources/'source/frameworks/base/libs/hostgraphics';ui=deps/'source/frameworks/native/libs/ui'
        def selection(file,target):
            text=file.read_text();start=text.index('name: "'+target+'",');body=re.search(r'\bsrcs\s*:\s*\[([^\]]*)\]',text[start:]).group(1);return re.findall(r'"([^"\n]+\.cpp)"',body)
        host_names=selection(root/'Android.bp','libhostgraphics');ui_names=selection(ui/'Android.bp','libui-types')
        require(host_names==['ADisplay.cpp','ANativeWindow.cpp','Fence.cpp','HostBufferQueue.cpp','PublicFormat.cpp'] and ui_names==['ColorSpace.cpp','Rect.cpp','Region.cpp','Transform.cpp'],'Original host/UI selection changed')
        entries=[('host/'+name,root/name) for name in host_names]+[('ui/'+name,ui/name) for name in ui_names]
        # Rect.h uses std::round without including <cmath>; supply its required
        # standard declaration without altering the locked source snapshot.
        flags=h['compiler_flags']+['-include','cmath','-I',str(ui/'include_private'),'-I',str(ui/'include_mock')]
        report.update(compiler_flags=flags,hwui_build_report_sha256=sha(hwui/'report.json'),core_build_report_sha256=h['core_build_report_sha256'],graphics_source_report_sha256=sha(sources/'report.json'),dependency_source_report_sha256=sha(deps/'report.json'))
        def compile(entry):
            name,file=entry;target=objects/(name.replace('/','_')+'.o');command=flags+['-ferror-limit=3','-c',str(file),'-o',str(target)];result=subprocess.run(command,capture_output=True,text=True,timeout=240);target.with_suffix('.log').write_text(result.stdout+result.stderr)
            row={'file':name,'source_sha256':sha(file),'command':command,'exit':result.returncode,'errors':re.findall(r'(?:fatal )?error: (.*)',result.stderr)[:3]}
            if not result.returncode:row['object_sha256']=sha(target)
            return row
        with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
            for row in pool.map(compile,entries):
                report['sources'].append(row);save()
                if row['exit']:print(json.dumps({k:row[k] for k in ['file','exit','errors']}),flush=True)
        require(all(row['exit']==0 for row in report['sources']),'Original host graphics compilation failed; inspect logs')
        archive=out/'libandrodos-hostgraphics-windows.a';subprocess.run(['x86_64-w64-mingw32-ar','rcs',str(archive),*[str(objects/(name.replace('/','_')+'.o')) for name,_ in entries]],check=True)
        require(len(subprocess.check_output(['x86_64-w64-mingw32-ar','t',str(archive)],text=True).splitlines())==len(entries),'Host graphics archive coverage mismatch')
        report.update(compiled=True,translation_units=len(entries),static_archive={'file':archive.name,'bytes':archive.stat().st_size,'sha256':sha(archive)})
    except BaseException as error:report['error']=str(error);raise
    finally:save()
    print(json.dumps({k:report[k] for k in ['compiled','linked','translation_units','java_executed','ui_verified']}))
if __name__=='__main__':main()
