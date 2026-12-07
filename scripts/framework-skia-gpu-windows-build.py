"""Compile pinned original Skia Ganesh (GPU) and its OpenGL ES backend for Windows (A5).

The selection is Skia's own Android target list of GPU units (Android.bp,
libskia target android), without the Android-only platform units (AHardwareBuffer,
Android codecs/ports, the Vulkan backend) and with Skia's own
GrGLMakeNativeInterface_none.cpp: the GL interface is assembled from ANGLE's
eglGetProcAddress at run time. Units are compiled with SK_GANESH and SK_GL into a
separate archive next to the qualified CPU archive, which is not changed.
No link, GPU or UI execution claim.
"""
import argparse,concurrent.futures,hashlib,importlib.util,json,re,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('skia_cpu',ROOT/'scripts/framework-skia-windows-build.py');cpu=importlib.util.module_from_spec(spec);spec.loader.exec_module(cpu)
sha=cpu.sha;read=cpu.read;require=cpu.require
EXCLUDED_PREFIXES=('src/android/','src/codec/','src/encode/','src/gpu/android/','src/ports/','src/gpu/ganesh/vk/','src/gpu/vk/','src/gpu/ganesh/gl/egl/','src/image/SkImage_AndroidFactories')
def selection(skia):
    text=(skia/'Android.bp').read_text();start=text.index('name: "libskia",');target=text.index('    target:',start)
    segment=text[target:text.index('\n}\n',target)];begin=segment.index('      android: {');end=segment.index('\n      },',begin)
    android=re.findall(r'"([^"\n]+\.(?:cpp|cc|c))"',segment[begin:end]);require(len(android)==330,'Original Skia Android GPU selection changed')
    names=[n for n in android if not n.startswith(EXCLUDED_PREFIXES) and 'AHardwareBuffer' not in n]
    names.append('src/gpu/ganesh/gl/GrGLMakeNativeInterface_none.cpp')
    require(len(names)==len(set(names)),'Duplicate Skia GPU unit')
    return android,names
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['sources','skia','output']:p.add_argument('--'+name,required=True)
    p.add_argument('--jobs',type=int,default=3);a=p.parse_args();require(1<=a.jobs<=8,'Use one to eight workers')
    sources=Path(a.sources).resolve();cpu_build=Path(a.skia).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);objects=out/'objects';objects.mkdir()
    report={'compiled':False,'linked':False,'gpu_executed':False,'java_executed':False,'ui_verified':False,'builder_sha256':sha(Path(__file__)),'sources':[],
            'profile':'Original Skia Ganesh with the OpenGL ES backend (SK_GANESH, SK_GL); GL entry points from the EGL loader at run time'}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    save()
    try:
        cpu.checked_snapshot(sources,ROOT/'art/framework/graphics-inputs.lock.json')
        c=read(cpu_build/'report.json');require(c['compiled'] and c['builder_sha256']==sha(ROOT/'scripts/framework-skia-windows-build.py') and c['graphics_source_report_sha256']==sha(sources/'report.json'),'Checked CPU Skia build required')
        report.update(graphics_source_report_sha256=sha(sources/'report.json'),skia_cpu_report_sha256=sha(cpu_build/'report.json'),core_build_report_sha256=c['core_build_report_sha256'])
        skia=sources/'source/external/skia';android,names=selection(skia)
        report['android_gpu_units']=len(android);report['excluded']=sorted(set(android)-set(names));report['selection_sha256']=hashlib.sha256(json.dumps(names,separators=(',',':')).encode()).hexdigest()
        flags=c['compiler_flags']+['-DSK_GANESH','-DSK_GL','-Wno-unused-parameter']
        report['compiler_flags']=flags
        def compile(name):
            file=skia/name;require(not Path(name).is_absolute() and '..' not in Path(name).parts and file.is_file() and not file.is_symlink(),'Unsafe/missing Skia GPU source')
            target=objects/(name.replace('/','_')+'.o');command=flags+['-ferror-limit=3','-c',str(file),'-o',str(target)];result=subprocess.run(command,capture_output=True,text=True,timeout=300);target.with_suffix('.log').write_text(result.stdout+result.stderr)
            row={'file':name,'source_sha256':sha(file),'command':command,'exit':result.returncode,'errors':re.findall(r'(?:fatal )?error: (.*)',result.stderr)[:3]}
            if not result.returncode:row['object_sha256']=sha(target)
            return row
        with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
            for row in pool.map(compile,names):
                report['sources'].append(row);save()
                if row['exit']:print(json.dumps({k:row[k] for k in ['file','exit','errors']}),flush=True)
        require(all(row['exit']==0 for row in report['sources']),'Original Skia GPU compilation failed; inspect object logs')
        archive=out/'libandrodos-skia-gpu-windows.a';subprocess.run(['x86_64-w64-mingw32-ar','rcs',str(archive),*[str(objects/(name.replace('/','_')+'.o')) for name in names]],check=True)
        require(len(subprocess.check_output(['x86_64-w64-mingw32-ar','t',str(archive)],text=True).splitlines())==len(names),'Skia GPU archive coverage mismatch')
        report.update(compiled=True,translation_units=len(names),static_archive={'file':archive.name,'bytes':archive.stat().st_size,'sha256':sha(archive)})
    except BaseException as error:report['error']=str(error);raise
    finally:save()
    print(json.dumps({k:report[k] for k in ['compiled','linked','translation_units','gpu_executed','ui_verified']}))
if __name__=='__main__':main()
