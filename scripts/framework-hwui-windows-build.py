"""Compile pinned original HWUI CPU-host units; compilation is not JNI/UI qualification."""
import argparse,concurrent.futures,hashlib,importlib.util,json,re,shutil,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('graphics_sources',ROOT/'scripts/framework-skia-windows-build.py');graphics=importlib.util.module_from_spec(spec);spec.loader.exec_module(graphics)
sha=graphics.sha;read=graphics.read;require=graphics.require
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['sources','dependencies','resource-sources','resources','core-build','java-native','output']:p.add_argument('--'+name,required=True)
    p.add_argument('--sysprop');p.add_argument('--only',nargs='+')
    # A5 milestone 2 (art/framework/GPU-HOST.md): HWUI's own GL pipeline
    # (RenderThread, EglManager, SkiaOpenGLPipeline) over EGL.
    p.add_argument('--gpu',action='store_true');p.add_argument('--jobs',type=int,default=3);a=p.parse_args();require(1<=a.jobs<=8,'Use one to eight workers')
    sources=Path(a.sources).resolve();deps=Path(a.dependencies).resolve();resources=Path(a.resources).resolve();resource_sources=Path(a.resource_sources).resolve();core=Path(a.core_build).resolve();native=Path(a.java_native).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);objects=out/'objects';objects.mkdir()
    report={'compiled':False,'complete_host_target_compiled':False,'linked':False,'java_executed':False,'ui_verified':False,'production_configuration':False,'builder_sha256':sha(Path(__file__)),'sources':[]}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    save()
    try:
        graphics.checked_snapshot(sources,ROOT/'art/framework/graphics-inputs.lock.json');graphics.checked_snapshot(deps,ROOT/'art/framework/hwui-inputs.lock.json');graphics.checked_snapshot(resource_sources,ROOT/'art/framework/native-inputs.lock.json')
        b=read(core/'report.json');r=read(resources/'report.json');n=read(native/'report.json')
        require(b['passed'] and b['compiled']==245 and r['compiled'] and r['core_build_report_sha256']==sha(core/'report.json') and r['native_source_report_sha256']==sha(resource_sources/'report.json') and n['linked'],'Checked compiler/resource/native profile required')
        root=sources/'source';hwui=out/'source';shutil.copytree(root/'frameworks/base/libs/hwui',hwui)
        patch=ROOT/'art/framework/windows-hwui.patch';require(re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)==['RecordingCanvas.h','FrameInfo.h','AnimatorManager.h','hwui/Bitmap.cpp'],'Unexpected HWUI patch members')
        changes=[{'file':name,'original_sha256':sha(hwui/name)} for name in ['RecordingCanvas.h','FrameInfo.h','AnimatorManager.h','hwui/Bitmap.cpp']]
        for mode in [['--dry-run'],[]]:
            result=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=hwui,capture_output=True,text=True,check=True);(out/('patch-check.log' if mode else 'patch.log')).write_text(result.stdout+result.stderr)
        for row in changes:row['compiled_sha256']=sha(hwui/row['file'])
        report['patches']=[{'patch_sha256':sha(patch),'files':changes}]
        gpu_names=[]
        if a.gpu:
            # Device GL units from libhwui's android srcs, and the Windows GPU
            # patch: Vulkan refused, the GL parts of the device RenderThread and
            # CacheManager on the host files, no AHardwareBuffer, sync files or
            # GPU stats; texture layers take sRGB frames (hwui_texture_layer.cpp).
            patch=ROOT/'art/framework/windows-hwui-gpu.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)
            require(members==['pipeline/skia/SkiaGpuPipeline.cpp','pipeline/skia/SkiaOpenGLPipeline.cpp','platform/host/renderthread/CacheManager.cpp','platform/host/renderthread/RenderThread.cpp','renderthread/CacheManager.h','renderthread/CanvasContext.cpp','renderthread/EglManager.cpp','renderthread/DrawFrameTask.cpp','renderthread/RenderProxy.cpp','pipeline/skia/SkiaRecordingCanvas.cpp','pipeline/skia/LayerDrawable.cpp'],'Unexpected HWUI GPU patch members')
            changes=[{'file':name,'original_sha256':sha(hwui/name)} for name in members]
            for mode in [['--dry-run'],[]]:
                result=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=hwui,capture_output=True,text=True,check=True);(out/('gpu-patch-check.log' if mode else 'gpu-patch.log')).write_text(result.stdout+result.stderr)
            for row in changes:row['compiled_sha256']=sha(hwui/row['file'])
            report['patches'].append({'patch_sha256':sha(patch),'files':changes})
            text=(hwui/'Android.bp').read_text();start=text.index('name: "libhwui_defaults"');start=text.index('        android: {',start);end=text.index('        host: {',start)
            android=re.findall(r'"([^"\n]+\.cpp)"',text[start:end])
            gpu_names=['renderthread/EglManager.cpp','pipeline/skia/SkiaGpuPipeline.cpp','pipeline/skia/SkiaOpenGLPipeline.cpp','pipeline/skia/SkiaProfileRenderer.cpp','pipeline/skia/LayerDrawable.cpp','utils/GLUtils.cpp']
            require(all(name in android for name in gpu_names),'Original HWUI device GL selection changed')
            # The device pipeline headers (platform/android) ahead of the host
            # stubs; the host thread base (no Looper) stays.
            staged=out/'gpu-include/pipeline/skia';staged.mkdir(parents=True)
            for name in ['SkiaOpenGLPipeline.h','SkiaGpuPipeline.h']:shutil.copyfile(hwui/'platform/android/pipeline/skia'/name,staged/name)
            report['gpu_units']=gpu_names
        text=(hwui/'Android.bp').read_text();start=text.index('name: "libhwui_defaults"');end=text.index('    proto:',start);baseline=re.findall(r'"([^"\n]+\.cpp)"',text[start:end]);start=text.index('        host: {',end);end=text.index('            cflags:',start);host=re.findall(r'"([^"\n]+\.cpp)"',text[start:end]);require(len(baseline)==73 and len(host)==7,'Original HWUI host selection changed')
        generated_name='generated/HWUIProperties.sysprop.cpp';full=baseline+host+[generated_name]+gpu_names;names=a.only or full;require(len(set(names))==len(names) and all(name in full for name in names),'Invalid/duplicate HWUI selection')
        require(a.sysprop or not any(name in names for name in ['Properties.cpp',generated_name]),'Original sysprop generation required for property implementation')
        sysprop=None
        if a.sysprop:
            sysprop=Path(a.sysprop).resolve();g=read(sysprop/'report.json')
            require(g['built'] and g['generator_executed'] and g['builder_sha256']==sha(ROOT/'scripts/framework-sysprop-host-build.py') and g['graphics_source_report_sha256']==sha(sources/'report.json') and g['dependency_source_report_sha256']==sha(deps/'report.json') and g['schema_sha256']==sha(hwui/'HWUIProperties.sysprop'),'Changed original sysprop generation')
            require({row['file'] for row in g['outputs']}=={'hwui/HWUIProperties.sysprop.cpp','hwui/HWUIProperties.sysprop.h'},'Unexpected generated HWUI output')
            for row in g['outputs']:
                file=sysprop/row['file'];require(file.is_file() and not file.is_symlink() and sha(file)==row['sha256'],'Changed generated HWUI source')
            report['sysprop_build_report_sha256']=sha(sysprop/'report.json')
        flags=b['compiler_flags']+['-std=gnu++2b','-O1','-fexceptions','-fms-extensions','-UNOGDI','-UNOUSER','-DSK_ENABLE_OPTIMIZE_SIZE','-DSK_R32_SHIFT=0','-DLOG_TAG="HWUI"','-DATRACE_TAG=ATRACE_TAG_VIEW','-DEGL_EGLEXT_PROTOTYPES','-DGL_GLEXT_PROTOTYPES','-DHWUI_NULL_GPU','-DNULL_GPU_MAX_TEXTURE_SIZE=4096','-D__INTRODUCED_IN(n)=']
        # GPU profile: Ganesh GL, and EGL/GLES declarations for the EGL
        # platform in the resource module (hwui_egl.cpp): no dllimport, and
        # EGLNativeWindowType is the ANativeWindow pointer HWUI passes.
        if a.gpu:flags+=['-DANDRODOS_HWUI_GPU','-DSK_GANESH','-DSK_GL','-DEGL_NO_PLATFORM_SPECIFIC_TYPES','-DEGLAPI=','-DGL_APICALL=','-DGL_API=']
        skia=root/'external/skia';libs=deps/'source/frameworks/native/libs'
        directories=[hwui,hwui/'jni',*([out/'gpu-include'] if a.gpu else []),hwui/'platform/host',root/'frameworks/base/libs/hostgraphics/include',root/'frameworks/minikin/include',root/'external/harfbuzz_ng/src',root/'external/freetype/include',skia/'win',skia,skia/'client_utils/android',skia/'src/core',skia/'src/image',skia/'src/utils',skia/'src/shaders',*sorted(x for x in (skia/'include').iterdir() if x.is_dir()),libs/'ui/include_types',libs/'gui/include',deps/'source/frameworks/native/include',deps/'source/frameworks/native/include/private',deps/'source/hardware/libhardware/include_all',*[libs/name/'include' for name in ['ui','math','nativewindow','nativebase','nativedisplay','arect']],deps/'source/frameworks/native/opengl/include',deps/'source/external/vulkan-headers/include',resources/'source/androidfw/include',resources/'source/incfs/include',resource_sources/'source/frameworks/native/include',core/'dex/source/system/core/libutils/binder/include',core/'extra/source/external/icu/icu4c/source/common',core/'extra/source/external/icu/icu4c/source/i18n',native/'source/libnativehelper/include',native/'source/libnativehelper/include_platform_header_only',native/'source/libnativehelper/header_only_include']
        # GPU profile: the media NDK image headers the HardwareRenderer JNI includes.
        if a.gpu:directories.append(deps/'source/frameworks/av/media/ndk/include')
        for directory in directories:require(directory.is_dir(),'Missing HWUI include: '+str(directory));flags+=['-I',str(directory)]
        if sysprop:flags+=['-I',str(sysprop/'hwui')]
        flags=flags[:3]+['-I',str(native/'source/libnativehelper/include_jni')]+flags[3:]
        report.update(compiler_flags=flags,declared_host_target_units=len(full),selected_units=names,graphics_source_report_sha256=sha(sources/'report.json'),dependency_source_report_sha256=sha(deps/'report.json'),resources_report_sha256=sha(resources/'report.json'),core_build_report_sha256=sha(core/'report.json'),java_native_report_sha256=sha(native/'report.json'))
        def compile(name):
            file=sysprop/'hwui/HWUIProperties.sysprop.cpp' if name==generated_name else hwui/name;require(file.is_file() and not file.is_symlink() and '..' not in Path(name).parts,'Unsafe HWUI unit')
            target=objects/(name.replace('/','_')+'.o');command=flags+['-ferror-limit=3','-c',str(file),'-o',str(target)];result=subprocess.run(command,capture_output=True,text=True,timeout=240);target.with_suffix('.log').write_text(result.stdout+result.stderr)
            row={'file':name,'source_sha256':sha(file),'command':command,'exit':result.returncode,'errors':re.findall(r'(?:fatal )?error: (.*)',result.stderr)[:3]}
            if not result.returncode:row['object_sha256']=sha(target)
            return row
        with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
            for row in pool.map(compile,names):
                report['sources'].append(row);save()
                if row['exit']:print(json.dumps({k:row[k] for k in ['file','exit','errors']}),flush=True)
        require(all(row['exit']==0 for row in report['sources']),'Original HWUI compilation failed; inspect logs')
        archive=out/'libandrodos-hwui-host-windows.a';subprocess.run(['x86_64-w64-mingw32-ar','rcs',str(archive),*[str(objects/(name.replace('/','_')+'.o')) for name in names]],check=True)
        require(len(subprocess.check_output(['x86_64-w64-mingw32-ar','t',str(archive)],text=True).splitlines())==len(names),'HWUI archive coverage mismatch')
        report.update(compiled=True,complete_host_target_compiled=set(names)==set(full),gpu_profile=bool(a.gpu),translation_units=len(names),static_archive={'file':archive.name,'bytes':archive.stat().st_size,'sha256':sha(archive)})
    except BaseException as error:report['error']=str(error);raise
    finally:save()
    print(json.dumps({k:report[k] for k in ['compiled','complete_host_target_compiled','linked','translation_units','java_executed','ui_verified']}))
if __name__=='__main__':main()
