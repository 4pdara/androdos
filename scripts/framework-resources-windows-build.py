"""Compile original resource dependencies into a Windows static archive.

This is neither a linked JNI implementation nor Windows execution evidence.
"""
import argparse,concurrent.futures,hashlib,importlib.util,json,re,shutil,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def require(value,message):
    if not value:raise ValueError(message)
def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['sources','snapshot','core-build','output']:p.add_argument('--'+name,required=True)
    p.add_argument('--jobs',type=int,default=3);a=p.parse_args();require(1<=a.jobs<=8,'Use one to eight workers')
    sources=Path(a.sources).resolve();snapshot=Path(a.snapshot).resolve();core=Path(a.core_build).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False)
    objects=out/'objects';objects.mkdir();private=out/'source';private.mkdir();generated=out/'generated';generated.mkdir()
    report={'compiled':False,'linked':False,'art_vm_created':False,'java_executed':False,'ui_verified':False,'production_configuration':False,'sources':[],'patches':[],'builder_sha256':sha(Path(__file__))}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    save()
    try:
        source_report=json.loads((sources/'report.json').read_text());lock=ROOT/'art/framework/native-inputs.lock.json'
        require(source_report['verified'] and source_report['lock_sha256']==sha(lock),'Unverified native resource sources')
        for row in json.loads((sources/'source-manifest.json').read_text()):
            file=sources/row['file'];require(file.is_file() and not file.is_symlink() and sha(file)==row['sha256'],'Changed native source: '+row['file'])
        spec=importlib.util.spec_from_file_location('original_vm_build',ROOT/'scripts/art-vm-build.py');host=importlib.util.module_from_spec(spec);spec.loader.exec_module(host)
        original=json.loads((ROOT/'art/vm/manifest-lock.json').read_text());host.snapshot(snapshot,original['base'])
        build=json.loads((core/'report.json').read_text());require(build['passed'] and build['compiled']==245 and build['failed']==0,'Complete Windows ART build profile required')
        report['core_build_report_sha256']=sha(core/'report.json');report['native_source_report_sha256']=sha(sources/'report.json')
        roots=sources/'source';androidfw=private/'androidfw';incfs=private/'incfs'
        shutil.copytree(roots/'frameworks/base/libs/androidfw',androidfw);shutil.copytree(roots/'system/incremental_delivery/incfs/util',incfs)
        # libutils' Threads.cpp drops a thread's priority on Windows; its patch applies it (NuPlayer's loopers).
        utils=snapshot/'source/system/core/libutils';threads=private/'libutils';threads.mkdir();shutil.copyfile(utils/'Threads.cpp',threads/'Threads.cpp')
        for folder,patch_name in [(androidfw,'windows-resources.patch'),(incfs,'windows-incfs.patch'),(threads,'windows-threads.patch')]:
            patch=ROOT/'art/framework'/patch_name
            members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M);require(members and len(set(members))==len(members),'Invalid native patch members')
            changes=[]
            for name in members:
                path=Path(name);require(not path.is_absolute() and '..' not in path.parts,'Unsafe native patch path');changes.append({'file':name,'original_sha256':sha(folder/path)})
            for mode in [['--dry-run'],[]]:
                r=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=folder,capture_output=True,text=True,check=True)
                (out/(patch_name+('.check.log' if mode else '.log'))).write_text(r.stdout+r.stderr)
            for change in changes:change['compiled_sha256']=sha(folder/change['file'])
            report['patches'].append({'patch':patch_name,'sha256':sha(patch),'files':changes})
        png=roots/'external/libpng';shutil.copyfile(png/'scripts/pnglibconf.h.prebuilt',generated/'pnglibconf.h')
        dirs=[androidfw/'include',androidfw/'include_pathutils',incfs/'include',roots/'frameworks/native/include',png,generated,utils/'binder/include',utils/'include']
        flags=build['compiler_flags']+['-std=gnu++2b','-DSTATIC_ANDROIDFW_FOR_TOOLS']
        for directory in dirs:flags+=['-I',str(directory)]
        # Exact production source list, including the separate pathutils target.
        body=re.search(r'srcs: \[(.*?)\n    \],',(androidfw/'Android.bp').read_text(),re.S).group(1)
        names=re.findall(r'"([^\"]+\.cpp)"',body)+['PathUtils.cpp'];require(len(names)==35,'Original resource source selection changed')
        entries=[('androidfw/'+name,androidfw/name,flags) for name in names]
        utils_names=['Errors.cpp','RefBase.cpp','SharedBuffer.cpp','String16.cpp','String8.cpp','StrongPointer.cpp','Unicode.cpp','VectorImpl.cpp']
        entries += [('utils/'+n,utils/'binder'/n,flags) for n in utils_names]
        entries += [('utils/'+n,(threads if n=='Threads.cpp' else utils)/n,flags) for n in ['FileMap.cpp','JenkinsHash.cpp','Threads.cpp','misc.cpp']]
        entries.append(('incfs/map_ptr.cpp',incfs/'map_ptr.cpp',flags))
        c_flags=[f for f in flags if not f.startswith('-std=') and f!='-fsized-deallocation']+['-x','c','-std=gnu89','-DPNG_ARM_NEON_OPT=0','-DPNG_INTEL_SSE_OPT=0','-DPNG_POWERPC_VSX_OPT=0']
        png_names=sorted(f.name for f in png.glob('*.c') if f.name not in ['example.c','pngtest.c']);require(len(png_names)==15,'Original PNG source selection changed')
        entries += [('png/'+n,png/n,c_flags) for n in png_names]
        def compile(entry):
            name,path,options=entry;target=objects/(name.replace('/','_')+'.o');cmd=options+['-ferror-limit=4','-c',str(path),'-o',str(target)]
            proc=subprocess.run(cmd,capture_output=True,text=True,timeout=180);target.with_suffix('.log').write_text(proc.stdout+proc.stderr)
            row={'file':name,'source_sha256':sha(path),'exit':proc.returncode,'command':cmd,'errors':re.findall(r'(?:fatal )?error: (.*)',proc.stderr)[:4]}
            if not proc.returncode:row['object_sha256']=sha(target)
            return row
        with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
            for row in pool.map(compile,entries):
                report['sources'].append(row);save()
                if row['exit']:print(json.dumps({k:row[k] for k in ['file','exit','errors']}),flush=True)
        require(all(row['exit']==0 for row in report['sources']),'Original resource compilation failed')
        library=out/'libAndroDosFrameworkResources.a'
        subprocess.run(['x86_64-w64-mingw32-ar','rcs',str(library),*[str(objects/(name.replace('/','_')+'.o')) for name,_,_ in entries]],check=True)
        report.update(compiled=True,translation_units=len(entries),static_archive={'file':library.name,'bytes':library.stat().st_size,'sha256':sha(library)})
    except BaseException as e:report['error']=str(e);raise
    finally:save()
    print(json.dumps({k:report[k] for k in ['compiled','translation_units','linked','java_executed','ui_verified']}))
if __name__=='__main__':main()
