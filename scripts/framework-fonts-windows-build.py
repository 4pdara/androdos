"""Compile the pinned original FreeType/HarfBuzz implementation units for Windows."""
import argparse,concurrent.futures,hashlib,importlib.util,json,re,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('graphics_inputs',ROOT/'scripts/framework-skia-windows-build.py');graphics=importlib.util.module_from_spec(spec);spec.loader.exec_module(graphics)
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def read(p):return json.loads(p.read_text())
def require(value,message):
    if not value:raise ValueError(message)
def selected(file,name):
    text=file.read_text();start=text.index('name: "'+name+'",');body=re.search(r'\bsrcs\s*:\s*\[([^\]]*)\]',text[start:]).group(1)
    return re.findall(r'"([^"\n]+\.(?:c|cc|cpp))"',body)
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['sources','resource-sources','resources','core-build','output']:p.add_argument('--'+name,required=True)
    p.add_argument('--jobs',type=int,default=3);a=p.parse_args();require(1<=a.jobs<=8,'Use one to eight workers')
    sources=Path(a.sources).resolve();native=Path(a.resource_sources).resolve();resources=Path(a.resources).resolve();core=Path(a.core_build).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);objects=out/'objects';objects.mkdir()
    report={'compiled':False,'linked':False,'art_vm_created':False,'java_executed':False,'ui_verified':False,'production_configuration':False,'builder_sha256':sha(Path(__file__)),'sources':[]}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    save()
    try:
        graphics.checked_snapshot(sources,ROOT/'art/framework/graphics-inputs.lock.json');graphics.checked_snapshot(native,ROOT/'art/framework/native-inputs.lock.json')
        r=read(resources/'report.json');b=read(core/'report.json');require(r['compiled'] and r['translation_units']==63 and r['native_source_report_sha256']==sha(native/'report.json') and r['core_build_report_sha256']==sha(core/'report.json') and b['passed'] and b['compiled']==244,'Qualified source/compiler inputs required')
        root=sources/'source';ft=root/'external/freetype';hb=root/'external/harfbuzz_ng'
        ft_names=selected(ft/'Android.bp','libft2_defaults');hb_names=sorted(set(selected(hb/'Android.bp','libharfbuzz_ng')+selected(hb/'Android.bp','libharfbuzz_subset')))
        require(len(ft_names)==26 and len(hb_names)==62,'Original font source selection changed')
        report.update(graphics_source_report_sha256=sha(sources/'report.json'),resource_source_report_sha256=sha(native/'report.json'),resources_report_sha256=sha(resources/'report.json'),core_build_report_sha256=sha(core/'report.json'))
        includes=[ft/'include',hb/'src',core/'extra/source/external/icu/icu4c/source/common',native/'source/external/libpng',resources/'generated']
        flags=b['compiler_flags']+['-std=gnu++20','-O1','-DU_STATIC_IMPLEMENTATION']
        for directory in includes:require(directory.is_dir(),'Missing font include directory');flags+=['-I',str(directory)]
        ft_flags=[f for f in flags if not f.startswith('-std=') and f!='-fsized-deallocation']+['-x','c','-std=gnu11','-DFT2_BUILD_LIBRARY','-DDARWIN_NO_CARBON','-DFT_CONFIG_OPTION_USE_PNG','-DFT_CONFIG_OPTION_USE_ZLIB','-DFT_CONFIG_OPTION_SYSTEM_ZLIB']
        hb_flags=flags+['-DHAVE_PTHREAD','-DHB_NO_PRAGMA_GCC_DIAGNOSTIC','-DHAVE_OT','-DHAVE_ICU','-DHAVE_ICU_BUILTIN']
        entries=[('freetype/'+n,ft/n,ft_flags) for n in ft_names]+[('harfbuzz/'+n,hb/n,hb_flags) for n in hb_names]
        def compile(entry):
            name,file,flags=entry;require(file.is_file() and not file.is_symlink() and file.is_relative_to(root),'Unsafe/missing font unit')
            target=objects/(name.replace('/','_')+'.o');command=flags+['-ferror-limit=3','-c',str(file),'-o',str(target)];result=subprocess.run(command,capture_output=True,text=True,timeout=240);target.with_suffix('.log').write_text(result.stdout+result.stderr)
            row={'file':name,'source_sha256':sha(file),'command':command,'exit':result.returncode,'errors':re.findall(r'(?:fatal )?error: (.*)',result.stderr)[:3]}
            if not result.returncode:row['object_sha256']=sha(target)
            return row
        with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
            for row in pool.map(compile,entries):
                report['sources'].append(row);save()
                if row['exit']:print(json.dumps({k:row[k] for k in ['file','exit','errors']}),flush=True)
        require(all(row['exit']==0 for row in report['sources']),'Original font compilation failed; inspect logs')
        archives=[]
        for prefix in ['freetype','harfbuzz']:
            archive=out/('libandrodos-'+prefix+'-windows.a');paths=[objects/(name.replace('/','_')+'.o') for name,_,_ in entries if name.startswith(prefix+'/')];subprocess.run(['x86_64-w64-mingw32-ar','rcs',str(archive),*map(str,paths)],check=True)
            require(len(subprocess.check_output(['x86_64-w64-mingw32-ar','t',str(archive)],text=True).splitlines())==len(paths),'Font archive coverage mismatch')
            archives.append({'file':archive.name,'bytes':archive.stat().st_size,'sha256':sha(archive),'units':len(paths)})
        report.update(compiled=True,translation_units=len(entries),static_archives=archives)
    except BaseException as error:report['error']=str(error);raise
    finally:save()
    print(json.dumps({k:report[k] for k in ['compiled','linked','translation_units','java_executed','ui_verified']}))
if __name__=='__main__':main()
