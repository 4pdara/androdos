"""Compile the original Windows Minikin C++ profile; no text/JNI execution claim."""
import argparse,concurrent.futures,hashlib,importlib.util,json,re,shutil,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('graphics_sources',ROOT/'scripts/framework-skia-windows-build.py');graphics=importlib.util.module_from_spec(spec);spec.loader.exec_module(graphics)
sha=graphics.sha;read=graphics.read;require=graphics.require
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['sources','core-build','output']:p.add_argument('--'+name,required=True)
    p.add_argument('--jobs',type=int,default=3);a=p.parse_args();require(1<=a.jobs<=8,'Use one to eight workers')
    sources=Path(a.sources).resolve();core=Path(a.core_build).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);objects=out/'objects';objects.mkdir()
    report={'compiled':False,'linked':False,'java_executed':False,'text_shaping_verified':False,'ui_verified':False,'builder_sha256':sha(Path(__file__)),'sources':[]}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    save()
    try:
        graphics.checked_snapshot(sources,ROOT/'art/framework/graphics-inputs.lock.json');b=read(core/'report.json');require(b['passed'] and b['compiled']==244 and b['failed']==0,'Qualified core/compiler profile required')
        gtest=core/'dex/include/gtest/gtest_prod.h';require(sha(gtest)==read(core/'dex/report.json')['gtest_production_header_sha256'],'Changed production friend-test header')
        root=sources/'source';minikin=out/'source';shutil.copytree(root/'frameworks/minikin',minikin)
        patch=ROOT/'art/framework/windows-minikin.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M);require(len(members)==6 and len(set(members))==6,'Unexpected Minikin patch members')
        for name in members:require(not Path(name).is_absolute() and '..' not in Path(name).parts,'Unsafe Minikin patch')
        changes=[{'file':name,'original_sha256':sha(minikin/name)} for name in members]
        for mode in [['--dry-run'],[]]:
            result=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=minikin,capture_output=True,text=True,check=True);(out/('patch-check.log' if mode else 'patch.log')).write_text(result.stdout+result.stderr)
        for row in changes:row['compiled_sha256']=sha(minikin/row['file'])
        report['patches']=[{'patch_sha256':sha(patch),'files':changes}]
        text=(minikin/'libs/minikin/Android.bp').read_text();start=text.index('name: "libminikin",');body=re.search(r'\bsrcs\s*:\s*\[([^\]]*)\]',text[start:]).group(1);names=re.findall(r'"([^"\n]+\.cpp)"',body);require(len(names)==31 and len(set(names))==31,'Original Minikin production selection changed')
        flags=b['compiler_flags']+['-std=gnu++20','-O1','-fexceptions','-DU_STATIC_IMPLEMENTATION','-DLOG_TAG="Minikin"','-Wno-ignored-attributes','-Wno-thread-safety']
        for directory in [minikin/'include',minikin/'libs/minikin',root/'external/harfbuzz_ng/src',core/'extra/source/external/icu/icu4c/source/common',core/'extra/source/external/icu/icu4c/source/i18n',core/'dex/source/system/core/libutils/binder/include']:
            require(directory.is_dir(),'Missing Minikin include directory');flags+=['-I',str(directory)]
        report.update(graphics_source_report_sha256=sha(sources/'report.json'),core_build_report_sha256=sha(core/'report.json'),gtest_production_header_sha256=sha(gtest),compiler_flags=flags,profile='Original Windows C++ hyphenation branch; Linux-only Rust branch excluded by upstream guards')
        def compile(name):
            file=minikin/'libs/minikin'/name;require(file.is_file() and not file.is_symlink() and '..' not in Path(name).parts,'Unsafe Minikin source');target=objects/(name+'.o');command=flags+['-ferror-limit=3','-c',str(file),'-o',str(target)];result=subprocess.run(command,capture_output=True,text=True,timeout=240);target.with_suffix('.log').write_text(result.stdout+result.stderr)
            row={'file':name,'source_sha256':sha(file),'command':command,'exit':result.returncode,'errors':re.findall(r'(?:fatal )?error: (.*)',result.stderr)[:3]}
            if not result.returncode:row['object_sha256']=sha(target)
            return row
        with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
            for row in pool.map(compile,names):
                report['sources'].append(row);save()
                if row['exit']:print(json.dumps({k:row[k] for k in ['file','exit','errors']}),flush=True)
        require(all(row['exit']==0 for row in report['sources']),'Original Minikin compilation failed; inspect logs')
        archive=out/'libandrodos-minikin-windows.a';subprocess.run(['x86_64-w64-mingw32-ar','rcs',str(archive),*[str(objects/(name+'.o')) for name in names]],check=True)
        require(len(subprocess.check_output(['x86_64-w64-mingw32-ar','t',str(archive)],text=True).splitlines())==len(names),'Minikin archive coverage mismatch')
        report.update(compiled=True,translation_units=len(names),static_archive={'file':archive.name,'bytes':archive.stat().st_size,'sha256':sha(archive)})
    except BaseException as error:report['error']=str(error);raise
    finally:save()
    print(json.dumps({k:report[k] for k in ['compiled','linked','translation_units','java_executed','text_shaping_verified','ui_verified']}))
if __name__=='__main__':main()
