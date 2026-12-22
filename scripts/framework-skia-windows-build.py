"""Compile pinned original Skia CPU/Windows units; no link or UI execution claim."""
import argparse,concurrent.futures,hashlib,json,re,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def read(p):return json.loads(p.read_text())
def require(value,message):
    if not value:raise ValueError(message)
def checked_snapshot(directory,lock):
    report=read(directory/'report.json');require(report['verified'] and report['lock_sha256']==sha(lock),'Changed original source profile')
    for row in read(directory/'source-manifest.json'):
        file=directory/row['file'];require(file.is_file() and not file.is_symlink() and sha(file)==row['sha256'],'Changed original graphics input: '+row['file'])
    return report
# A 32-bit bitmap is R, G, B, A in memory, as on Android (Skia's Windows default
# is B, G, R, A): apps read and write those bytes themselves. Every unit that
# includes Skia's headers needs the same.
SK_N32='-DSK_R32_SHIFT=0'
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['sources','resource-sources','resources','core-build','output']:p.add_argument('--'+name,required=True)
    p.add_argument('--jobs',type=int,default=3);a=p.parse_args();require(1<=a.jobs<=8,'Use one to eight workers')
    sources=Path(a.sources).resolve();native=Path(a.resource_sources).resolve();resources=Path(a.resources).resolve();core=Path(a.core_build).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);objects=out/'objects';objects.mkdir()
    report={'compiled':False,'linked':False,'art_vm_created':False,'java_executed':False,'ui_verified':False,'production_configuration':False,'builder_sha256':sha(Path(__file__)),'sources':[],'profile':'Original CPU Skia, Windows ports, upstream optimize-size mode; no GPU/JNI'}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    save()
    try:
        checked_snapshot(sources,ROOT/'art/framework/graphics-inputs.lock.json');checked_snapshot(native,ROOT/'art/framework/native-inputs.lock.json')
        r=read(resources/'report.json');b=read(core/'report.json')
        require(r['compiled'] and r['translation_units']==63 and r['native_source_report_sha256']==sha(native/'report.json'),'Original PNG/resource build required')
        require(b['passed'] and b['compiled']==245 and b['failed']==0 and r['core_build_report_sha256']==sha(core/'report.json'),'Qualified compiler profile required')
        report.update(graphics_source_report_sha256=sha(sources/'report.json'),resource_source_report_sha256=sha(native/'report.json'),resources_report_sha256=sha(resources/'report.json'),core_build_report_sha256=sha(core/'report.json'))
        root=sources/'source';skia=root/'external/skia';text=(skia/'Android.bp').read_text()
        start=text.index('name: "libskia",');target=text.index('    target:',start)
        baseline=re.findall(r'"([^"\n]+\.(?:cpp|cc|c))"',text[start:target]);require(len(baseline)==556,'Original Skia baseline selection changed')
        windows=text.index('      windows:',target);end=text.index('    defaults:',windows)
        ports=re.findall(r'"([^"\n]+\.(?:cpp|cc|c))"',text[windows:end]);require(len(ports)==3,'Original Windows Skia selection changed')
        names=baseline+ports;require(len(names)==len(set(names)),'Duplicate Skia implementation unit')
        directories=[skia/'win',skia,skia/'modules/skcms',skia/'include/config',root/'external/freetype/include',root/'external/harfbuzz_ng/src',root/'external/libjpeg-turbo',root/'external/webp/src',root/'external/expat/expat/lib',root/'external/expat',root/'external/wuffs-mirror-release-c/release/c',native/'source/external/libpng',resources/'generated',native/'source/frameworks/native/include']
        flags=b['compiler_flags']+['-std=gnu++20','-O1','-fexceptions','-fms-extensions','-UNOGDI','-UNOUSER','-DSKIA_IMPLEMENTATION=1','-DSKIA_DLL','-DSK_ENABLE_OPTIMIZE_SIZE','-DSKCMS_DISABLE_HSW','-DSKCMS_DISABLE_SKX','-DSK_PDF_USE_HARFBUZZ_SUBSET',SK_N32]
        for directory in directories:require(directory.is_dir(),'Missing graphics include directory: '+str(directory));flags+=['-I',str(directory)]
        report['compiler_flags']=flags;report['selection_sha256']=hashlib.sha256(json.dumps(names,separators=(',',':')).encode()).hexdigest()
        def compile(name):
            file=skia/name;require(not Path(name).is_absolute() and '..' not in Path(name).parts and file.is_file() and not file.is_symlink(),'Unsafe/missing Skia source')
            target=objects/(name.replace('/','_')+'.o');command=flags+['-ferror-limit=3','-c',str(file),'-o',str(target)];result=subprocess.run(command,capture_output=True,text=True,timeout=240);target.with_suffix('.log').write_text(result.stdout+result.stderr)
            row={'file':name,'source_sha256':sha(file),'command':command,'exit':result.returncode,'errors':re.findall(r'(?:fatal )?error: (.*)',result.stderr)[:3]}
            if not result.returncode:row['object_sha256']=sha(target)
            return row
        failures=0
        with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
            pending={pool.submit(compile,name):name for name in names}
            for future in concurrent.futures.as_completed(pending):
                row=future.result();report['sources'].append(row);save()
                if row['exit']:
                    failures+=1;print(json.dumps({k:row[k] for k in ['file','exit','errors']}),flush=True)
                    if failures>=10:
                        for other in pending:other.cancel()
                        break
        require(len(report['sources'])==len(names) and not failures,'Original Skia compilation failed; inspect object logs')
        archive=out/'libandrodos-skia-windows.a';subprocess.run(['x86_64-w64-mingw32-ar','rcs',str(archive),*[str(objects/(name.replace('/','_')+'.o')) for name in names]],check=True)
        members=subprocess.check_output(['x86_64-w64-mingw32-ar','t',str(archive)],text=True).splitlines();require(len(members)==len(names),'Skia archive coverage mismatch')
        report.update(compiled=True,translation_units=len(names),static_archive={'file':archive.name,'bytes':archive.stat().st_size,'sha256':sha(archive)})
    except BaseException as error:report['error']=str(error);raise
    finally:save()
    print(json.dumps({k:report[k] for k in ['compiled','linked','translation_units','java_executed','ui_verified']}))
if __name__=='__main__':main()
