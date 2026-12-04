"""Compile pinned original JPEG, WebP, Expat and Wuffs for the Windows CPU renderer."""
import argparse,concurrent.futures,hashlib,importlib.util,json,re,shutil,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('graphics_fonts',ROOT/'scripts/framework-fonts-windows-build.py');fonts=importlib.util.module_from_spec(spec);spec.loader.exec_module(fonts)
sha=fonts.sha;read=fonts.read;require=fonts.require
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['sources','core-build','output']:p.add_argument('--'+name,required=True)
    p.add_argument('--jobs',type=int,default=3);a=p.parse_args();require(1<=a.jobs<=8,'Use one to eight workers')
    sources=Path(a.sources).resolve();core=Path(a.core_build).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);objects=out/'objects';objects.mkdir()
    report={'compiled':False,'linked':False,'java_executed':False,'ui_verified':False,'production_configuration':False,'builder_sha256':sha(Path(__file__)),'sources':[]}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    save()
    try:
        fonts.graphics.checked_snapshot(sources,ROOT/'art/framework/graphics-inputs.lock.json');b=read(core/'report.json');require(b['passed'] and b['compiled']==244 and b['failed']==0,'Qualified compiler profile required')
        root=sources/'source/external';jpeg=out/'jpeg';shutil.copytree(root/'libjpeg-turbo',jpeg)
        patch=ROOT/'art/framework/windows-jpeg.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M);require(members==['jconfig.h','jconfigint.h'],'Unexpected JPEG patch files')
        changes=[{'file':name,'original_sha256':sha(jpeg/name)} for name in members]
        for mode in [['--dry-run'],[]]:
            result=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=jpeg,capture_output=True,text=True);(out/('patch-check.log' if mode else 'patch.log')).write_text(result.stdout+result.stderr);require(result.returncode==0,'JPEG host configuration patch failed')
        for row in changes:row['compiled_sha256']=sha(jpeg/row['file'])
        report.update(graphics_source_report_sha256=sha(sources/'report.json'),core_build_report_sha256=sha(core/'report.json'),patches=[{'patch_sha256':sha(patch),'files':changes}])
        jpeg_names=fonts.selected(jpeg/'Android.bp','libjpeg-defaults')+['jsimd_none.c']
        webp=root/'webp';webp_names=sorted(set(fonts.selected(webp/'Android.bp','libwebp-decode')+fonts.selected(webp/'Android.bp','libwebp-encode')))
        expat=root/'expat';expat_names=fonts.selected(expat/'Android.bp','libexpat')
        flags=[f for f in b['compiler_flags'] if not f.startswith('-std=') and f!='-fsized-deallocation']+['-x','c','-std=gnu11','-O1']
        entries=[('jpeg/'+n,jpeg/n,flags+['-I',str(jpeg),'-DNO_GETENV']) for n in jpeg_names]
        entries += [('webp/'+n,webp/n,flags+['-I',str(webp),'-DWEBP_USE_THREAD']) for n in webp_names]
        entries += [('expat/'+n,expat/n,flags+['-I',str(expat),'-I',str(expat/'expat/lib'),'-DHAVE_EXPAT_CONFIG_H','-DXML_STATIC','-UWIN32_LEAN_AND_MEAN','-include','stdio.h']) for n in expat_names]
        wuffs=root/'wuffs-mirror-release-c/release/c/wuffs-v0.3.c';entries.append(('wuffs/wuffs-v0.3.c',wuffs,flags+['-DWUFFS_IMPLEMENTATION']))
        require(len(jpeg_names)==53 and len(expat_names)==3 and len(entries)==len({name for name,_,_ in entries}),'Original codec selection changed')
        def compile(entry):
            name,file,options=entry;require(file.is_file() and not file.is_symlink() and (file.is_relative_to(root) or file.is_relative_to(jpeg)),'Unsafe/missing codec unit')
            target=objects/(name.replace('/','_')+'.o');command=options+['-ferror-limit=3','-c',str(file),'-o',str(target)];result=subprocess.run(command,capture_output=True,text=True,timeout=300);target.with_suffix('.log').write_text(result.stdout+result.stderr)
            row={'file':name,'source_sha256':sha(file),'command':command,'exit':result.returncode,'errors':re.findall(r'(?:fatal )?error: (.*)',result.stderr)[:3]}
            if not result.returncode:row['object_sha256']=sha(target)
            return row
        with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
            for row in pool.map(compile,entries):
                report['sources'].append(row);save()
                if row['exit']:print(json.dumps({k:row[k] for k in ['file','exit','errors']}),flush=True)
        require(all(row['exit']==0 for row in report['sources']),'Original codec compilation failed; inspect logs')
        archive=out/'libandrodos-codecs-windows.a';subprocess.run(['x86_64-w64-mingw32-ar','rcs',str(archive),*[str(objects/(name.replace('/','_')+'.o')) for name,_,_ in entries]],check=True)
        require(len(subprocess.check_output(['x86_64-w64-mingw32-ar','t',str(archive)],text=True).splitlines())==len(entries),'Codec archive coverage mismatch')
        report.update(compiled=True,translation_units=len(entries),static_archive={'file':archive.name,'bytes':archive.stat().st_size,'sha256':sha(archive)})
    except BaseException as error:report['error']=str(error);raise
    finally:save()
    print(json.dumps({k:report[k] for k in ['compiled','linked','translation_units','java_executed','ui_verified']}))
if __name__=='__main__':main()
