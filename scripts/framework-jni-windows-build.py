"""Link original resource JNI into a contained-Windows registration provider.

Building a DLL does not establish that its native methods execute on Windows.
"""
import argparse,concurrent.futures,hashlib,importlib.util,json,re,shutil,subprocess,thread_locks
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
MORE_GRAPHICS=['android_graphics_Color.cpp','Camera.cpp','PathIterator.cpp','BitmapRegionDecoder.cpp','AnimatedImageDrawable.cpp','pdf/PdfDocument.cpp']
DRAWING=['PaintFilter.cpp','YuvToJpegEncoder.h','YuvToJpegEncoder.cpp','android_graphics_Mesh.cpp','MeshSpecification.cpp','RuntimeXfermode.cpp']
CORE=['android_content_res_ObbScanner.cpp','android_text_AndroidCharacter.cpp','android_util_CharsetUtils.cpp','com_android_internal_util_ArrayUtils.cpp']
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def read(p):return json.loads(p.read_text())
def require(v,m):
    if not v:raise ValueError(m)
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for n in ['resources','sources','core-build','core-link','java-native','output']:p.add_argument('--'+n,required=True)
    for n in ['skia','fonts','codecs','graphics-sources','hwui','minikin','hostgraphics','sqlite','skia_gpu','media','media_codec']:p.add_argument('--'+n.replace('_','-'))
    p.add_argument('--app-gl',help='framework-native-sources.py --profile appgl output: the original GL JNI over the app GL layer (EGL and OpenGL ES for apps)')
    p.add_argument('--opensles',help='framework-native-sources.py --profile opensles output: libOpenSLES.so for apps over the host AudioTrack')
    p.add_argument('--system-fonts',action='store_true')
    p.add_argument('--java-fonts',action='store_true')
    p.add_argument('--java-images',action='store_true')
    p.add_argument('--java-graphics',action='store_true');p.add_argument('--framework');p.add_argument('--javap',default='/usr/lib/jvm/java-21-openjdk-amd64/bin/javap')
    p.add_argument('--jobs',type=int,default=3);a=p.parse_args();require(1<=a.jobs<=8,'Use one to eight compilation workers')
    resources=Path(a.resources).resolve();sources=Path(a.sources).resolve();build=Path(a.core_build).resolve();core=Path(a.core_link).resolve();native=Path(a.java_native).resolve();out=Path(a.output).resolve();out.mkdir(parents=True,exist_ok=False);objects=out/'objects';objects.mkdir();runtime=out/'runtime';runtime.mkdir()
    report={'linked':False,'art_vm_created':False,'java_executed':False,'ui_verified':False,'production_configuration':False,'sources':[],'patches':[],'builder_sha256':sha(Path(__file__))}
    def save():(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    save()
    try:
        lock=ROOT/'art/framework/native-inputs.lock.json';s=read(sources/'report.json');require(s['verified'] and s['lock_sha256']==sha(lock),'Original JNI source lock mismatch')
        for row in read(sources/'source-manifest.json'):
            file=sources/row['file'];require(file.is_file() and not file.is_symlink() and sha(file)==row['sha256'],'Changed original JNI source')
        r=read(resources/'report.json');require(r['compiled'] and r['translation_units']==63 and r['builder_sha256']==sha(ROOT/'scripts/framework-resources-windows-build.py'),'Resource build provenance mismatch')
        require(r['native_source_report_sha256']==sha(sources/'report.json') and r['core_build_report_sha256']==sha(build/'report.json'),'Resource inputs changed')
        archive=resources/r['static_archive']['file'];require(sha(archive)==r['static_archive']['sha256'],'Changed resource archive')
        b=read(build/'report.json');linked=read(core/'report.json');require(b['passed'] and b['compiled']==245 and linked['linked'] and linked['build_report_sha256']==sha(build/'report.json'),'Complete original core provenance required')
        admitted={row['file']:row['sha256'] for row in linked['input_objects']}
        for file,digest in admitted.items():require(sha(Path(file))==digest,'Changed original core object')
        n=read(native/'report.json');require(n['linked'],'Linked Java native bundle required')
        for row in n['outputs']:require(sha(native/'runtime'/row['file'])==row['sha256'],'Changed Java native bundle')
        private=out/'jni';shutil.copytree(sources/'source/frameworks/base/core/jni',private)
        patch=ROOT/'art/framework/windows-resource-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)
        require(len(members)==6 and len(set(members))==6,'Unexpected JNI patch members')
        changes=[]
        for name in members:require(not Path(name).is_absolute() and '..' not in Path(name).parts,'Unsafe JNI patch path');changes.append({'file':name,'original_sha256':sha(private/name)})
        for mode in [['--dry-run'],[]]:
            proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=private,capture_output=True,text=True,check=True);(out/('patch-check.log' if mode else 'patch.log')).write_text(proc.stdout+proc.stderr)
        for row in changes:row['compiled_sha256']=sha(private/row['file'])
        report['patches']=[{'patch_sha256':sha(patch),'files':changes}]
        graphics=[]
        require(all([a.skia,a.fonts,a.codecs,a.graphics_sources]) or not any([a.skia,a.fonts,a.codecs,a.graphics_sources]),'Graphics requires its checked sources, Skia, fonts and codecs together')
        if a.skia:
            provenance=None;report['graphics_inputs']=[]
            for name,value in [('skia',a.skia),('fonts',a.fonts),('codecs',a.codecs)]:
                directory=Path(value).resolve();g=read(directory/'report.json')
                require(g['compiled'] and g['builder_sha256']==sha(ROOT/('scripts/framework-'+name+'-windows-build.py')) and g['core_build_report_sha256']==sha(build/'report.json'),'Changed graphics build profile: '+name)
                if provenance is None:provenance=g['graphics_source_report_sha256']
                require(provenance==g['graphics_source_report_sha256'],'Mixed original graphics snapshots')
                archives=g.get('static_archives',[g.get('static_archive')]);require(all(archives),'Missing graphics archive')
                for row in archives:
                    file=directory/row['file'];require(file.is_file() and not file.is_symlink() and sha(file)==row['sha256'],'Changed graphics archive');graphics.append(file)
                report['graphics_inputs'].append({'component':name,'report_sha256':sha(directory/'report.json'),'archives':archives})
            graphics_sources=Path(a.graphics_sources).resolve();g=read(graphics_sources/'report.json')
            require(g['verified'] and g['lock_sha256']==sha(ROOT/'art/framework/graphics-inputs.lock.json') and provenance==sha(graphics_sources/'report.json'),'Changed original graphics sources')
            for row in read(graphics_sources/'source-manifest.json'):
                file=graphics_sources/row['file'];require(file.is_file() and not file.is_symlink() and sha(file)==row['sha256'],'Changed original geometry input')
            graphics_root=graphics_sources/'source';hwui=graphics_root/'frameworks/base/libs/hwui';geometry=out/'geometry-jni';shutil.copytree(hwui/'jni',geometry)
            patch=ROOT/'art/framework/windows-geometry-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M);require(members==['graphics_jni_helpers.h','Graphics.cpp','android_graphics_Matrix.cpp'],'Unexpected geometry patch members')
            changes=[{'file':name,'original_sha256':sha(geometry/name)} for name in members]
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=geometry,capture_output=True,text=True,check=True);(out/('geometry-patch-check.log' if mode else 'geometry-patch.log')).write_text(proc.stdout+proc.stderr)
            for row in changes:row['compiled_sha256']=sha(geometry/row['file'])
            report['patches'].append({'patch_sha256':sha(patch),'files':changes})
        require(not a.java_graphics or (a.skia and a.hwui and a.framework),'Managed Canvas requires complete HWUI and audited Framework classes')
        if a.java_graphics:
            patch=ROOT/'art/framework/windows-canvas-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M);require(members==['Bitmap.cpp','Paint.cpp','android_graphics_Canvas.cpp','android_graphics_ColorSpace.cpp','Gainmap.cpp'],'Unexpected Canvas patch members')
            changes=[{'file':name,'original_sha256':sha(geometry/name)} for name in members]
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=geometry,capture_output=True,text=True,check=True);(out/('canvas-patch-check.log' if mode else 'canvas-patch.log')).write_text(proc.stdout+proc.stderr)
            for row in changes:row['compiled_sha256']=sha(geometry/row['file'])
            report['patches'].append({'patch_sha256':sha(patch),'files':changes})
            spec=importlib.util.spec_from_file_location('canvas_audit',ROOT/'scripts/framework-canvas-jni-audit.py');audit=importlib.util.module_from_spec(spec);spec.loader.exec_module(audit)
            checked=audit.audit(Path(a.framework).resolve(),geometry,Path(a.javap).resolve());(out/'canvas-jni-audit.json').write_text(json.dumps(checked,indent=2)+'\n');report['canvas_jni_audit_sha256']=sha(out/'canvas-jni-audit.json');report['java_graphics_requested']=True
        require(not a.java_images or a.java_graphics,'Managed image decoding requires the checked Canvas profile')
        if a.java_images:
            patch=ROOT/'art/framework/windows-image-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M);require(members==['BitmapFactory.cpp','ImageDecoder.cpp','NinePatch.cpp'],'Unexpected image patch members')
            changes=[{'file':name,'original_sha256':sha(geometry/name)} for name in members]
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=geometry,capture_output=True,text=True,check=True);(out/('image-patch-check.log' if mode else 'image-patch.log')).write_text(proc.stdout+proc.stderr)
            for row in changes:row['compiled_sha256']=sha(geometry/row['file'])
            report['patches'].append({'patch_sha256':sha(patch),'files':changes})
            checked=audit.audit(Path(a.framework).resolve(),geometry,Path(a.javap).resolve(),True);(out/'canvas-jni-audit.json').write_text(json.dumps(checked,indent=2)+'\n');report['canvas_jni_audit_sha256']=sha(out/'canvas-jni-audit.json');report['java_images_requested']=True
        require(not a.java_fonts or a.java_images,'Managed fonts require the checked full image/Canvas profile')
        if a.java_fonts:
            patch=ROOT/'art/framework/windows-font-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M);require(members==['Typeface.cpp','fonts/Font.cpp','fonts/FontFamily.cpp','graphics_jni_helpers.h'],'Unexpected font patch members')
            changes=[{'file':name,'original_sha256':sha(geometry/name)} for name in members]
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=geometry,capture_output=True,text=True,check=True);(out/('font-patch-check.log' if mode else 'font-patch.log')).write_text(proc.stdout+proc.stderr)
            for row in changes:row['compiled_sha256']=sha(geometry/row['file'])
            report['patches'].append({'patch_sha256':sha(patch),'files':changes})
            checked=audit.audit(Path(a.framework).resolve(),geometry,Path(a.javap).resolve(),True,True);(out/'canvas-jni-audit.json').write_text(json.dumps(checked,indent=2)+'\n');report['canvas_jni_audit_sha256']=sha(out/'canvas-jni-audit.json');report['java_fonts_requested']=True
        require(not a.system_fonts or a.java_fonts,'System fonts require the checked Java font profile')
        if a.system_fonts:
            patch=ROOT/'art/framework/windows-system-fonts.patch';require(re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)==['Typeface.cpp'],'Unexpected system font patch members')
            before=sha(geometry/'Typeface.cpp')
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=geometry,capture_output=True,text=True,check=True);(out/('system-font-patch-check.log' if mode else 'system-font-patch.log')).write_text(proc.stdout+proc.stderr)
            report['patches'].append({'patch_sha256':sha(patch),'files':[{'file':'Typeface.cpp','original_sha256':before,'compiled_sha256':sha(geometry/'Typeface.cpp')}]})
            report['system_fonts_requested']=True
        # A5 milestone 2 (art/framework/GPU-HOST.md): an HWUI build with its GL
        # pipeline (framework-hwui-windows-build.py --gpu) brings the original
        # HardwareRenderer JNI (ThreadedRenderer) and its EGL platform.
        hwui_gpu=bool(a.hwui) and bool(read(Path(a.hwui).resolve()/'report.json').get('gpu_profile'))
        require(not hwui_gpu or (a.skia_gpu and a.java_graphics),'The HWUI GPU profile requires Skia Ganesh and the checked Canvas profile')
        if hwui_gpu:
            patch=ROOT/'art/framework/windows-hardware-renderer-jni.patch';require(re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)==['android_graphics_HardwareRenderer.cpp'],'Unexpected HardwareRenderer patch members')
            before=sha(geometry/'android_graphics_HardwareRenderer.cpp')
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=geometry,capture_output=True,text=True,check=True);(out/('hardware-renderer-patch-check.log' if mode else 'hardware-renderer-patch.log')).write_text(proc.stdout+proc.stderr)
            report['patches'].append({'patch_sha256':sha(patch),'files':[{'file':'android_graphics_HardwareRenderer.cpp','original_sha256':before,'compiled_sha256':sha(geometry/'android_graphics_HardwareRenderer.cpp')}]})
        if a.hwui and a.java_graphics:
            # Original RenderNode JNI (View display lists); its table is registered
            # through the nativehelper macros with Java's normal/critical kinds.
            patch=ROOT/'art/framework/windows-rendernode-jni.patch';require(re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)==['android_graphics_RenderNode.cpp'],'Unexpected RenderNode patch members')
            before=sha(geometry/'android_graphics_RenderNode.cpp')
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=geometry,capture_output=True,text=True,check=True);(out/('rendernode-patch-check.log' if mode else 'rendernode-patch.log')).write_text(proc.stdout+proc.stderr)
            report['patches'].append({'patch_sha256':sha(patch),'files':[{'file':'android_graphics_RenderNode.cpp','original_sha256':before,'compiled_sha256':sha(geometry/'android_graphics_RenderNode.cpp')}]})
            # Original RecordingCanvas JNI (RenderNode.beginRecording): HWUI's
            # SkiaRecordingCanvas records into a SkiaDisplayList, no GPU.
            patch=ROOT/'art/framework/windows-recording-canvas-jni.patch';require(re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)==['android_graphics_DisplayListCanvas.cpp'],'Unexpected RecordingCanvas patch members')
            before=sha(geometry/'android_graphics_DisplayListCanvas.cpp')
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=geometry,capture_output=True,text=True,check=True);(out/('recording-canvas-patch-check.log' if mode else 'recording-canvas-patch.log')).write_text(proc.stdout+proc.stderr)
            report['patches'].append({'patch_sha256':sha(patch),'files':[{'file':'android_graphics_DisplayListCanvas.cpp','original_sha256':before,'compiled_sha256':sha(geometry/'android_graphics_DisplayListCanvas.cpp')}]})
            patch=ROOT/'art/framework/windows-view-graphics-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)
            require(members==['CanvasProperty.cpp', 'ColorFilter.cpp', 'Interpolator.cpp', 'MaskFilter.cpp', 'Path.cpp', 'PathEffect.cpp', 'PathMeasure.cpp', 'Region.cpp', 'RenderEffect.cpp', 'Shader.cpp', 'android_graphics_animation_NativeInterpolatorFactory.cpp', 'android_graphics_animation_RenderNodeAnimator.cpp', 'android_graphics_drawable_VectorDrawable.cpp', 'android_util_PathParser.cpp', 'android_graphics_drawable_AnimatedVectorDrawable.cpp'],'Unexpected View graphics patch members')
            changes=[{'file':name,'original_sha256':sha(geometry/name)} for name in members]
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=geometry,capture_output=True,text=True,check=True);(out/('view-graphics-patch-check.log' if mode else 'view-graphics-patch.log')).write_text(proc.stdout+proc.stderr)
            for row in changes:row['compiled_sha256']=sha(geometry/row['file'])
            report['patches'].append({'patch_sha256':sha(patch),'files':changes});report['view_graphics_requested']=True
            # Bitmap, Region and Gainmap in a Parcel (MediaSession's artwork, Bundles): the original's Linux-only code, over the Java Parcel.
            patch=ROOT/'art/framework/windows-parcel-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)
            require(members==['Bitmap.cpp','Gainmap.cpp','Region.cpp','ScopedParcel.h'],'Unexpected Parcel patch members')
            changes=[{'file':name,'original_sha256':sha(geometry/name)} for name in members]
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=geometry,capture_output=True,text=True,check=True);(out/('parcel-patch-check.log' if mode else 'parcel-patch.log')).write_text(proc.stdout+proc.stderr)
            for row in changes:row['compiled_sha256']=sha(geometry/row['file'])
            report['patches'].append({'patch_sha256':sha(patch),'files':changes})
            # Color (HSV), Camera (3D transforms), PathIterator, BitmapRegionDecoder, animated images and PdfDocument: apps use them, no View does.
            patch=ROOT/'art/framework/windows-more-graphics-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)
            require(members==MORE_GRAPHICS,'Unexpected graphics patch members')
            changes=[{'file':name,'original_sha256':sha(geometry/name)} for name in members]
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=geometry,capture_output=True,text=True,check=True);(out/('more-graphics-patch-check.log' if mode else 'more-graphics-patch.log')).write_text(proc.stdout+proc.stderr)
            for row in changes:row['compiled_sha256']=sha(geometry/row['file'])
            report['patches'].append({'patch_sha256':sha(patch),'files':changes})
            # Mesh, RuntimeXfermode, PaintFlagsDrawFilter and YuvImage: public classes that no View uses either.
            patch=ROOT/'art/framework/windows-drawing-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)
            require(members==DRAWING,'Unexpected drawing patch members')
            changes=[{'file':name,'original_sha256':sha(geometry/name)} for name in members]
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=geometry,capture_output=True,text=True,check=True);(out/('drawing-patch-check.log' if mode else 'drawing-patch.log')).write_text(proc.stdout+proc.stderr)
            for row in changes:row['compiled_sha256']=sha(geometry/row['file'])
            report['patches'].append({'patch_sha256':sha(patch),'files':changes})
            # Original text layout JNI (StaticLayout line breaking, measured and shaped text).
            patch=ROOT/'art/framework/windows-text-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)
            require(members==['text/GraphemeBreak.cpp','text/LineBreaker.cpp','text/MeasuredText.cpp','text/TextShaper.cpp'],'Unexpected text patch members')
            changes=[{'file':name,'original_sha256':sha(geometry/name)} for name in members]
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=geometry,capture_output=True,text=True,check=True);(out/('text-patch-check.log' if mode else 'text-patch.log')).write_text(proc.stdout+proc.stderr)
            for row in changes:row['compiled_sha256']=sha(geometry/row['file'])
            report['patches'].append({'patch_sha256':sha(patch),'files':changes})
            # Original core/jni animation setter bridge (ObjectAnimator properties).
            patch=ROOT/'art/framework/windows-animation-jni.patch';require(re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)==['android_animation_PropertyValuesHolder.cpp'],'Unexpected animation patch members')
            before=sha(private/'android_animation_PropertyValuesHolder.cpp')
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=private,capture_output=True,text=True,check=True);(out/('animation-patch-check.log' if mode else 'animation-patch.log')).write_text(proc.stdout+proc.stderr)
            report['patches'].append({'patch_sha256':sha(patch),'files':[{'file':'android_animation_PropertyValuesHolder.cpp','original_sha256':before,'compiled_sha256':sha(private/'android_animation_PropertyValuesHolder.cpp')}]})
            checked=audit.audit(Path(a.framework).resolve(),geometry,Path(a.javap).resolve(),bool(a.java_images),bool(a.java_fonts),True,True,hwui_gpu);(out/'canvas-jni-audit.json').write_text(json.dumps(checked,indent=2)+'\n');report['canvas_jni_audit_sha256']=sha(out/'canvas-jni-audit.json')
            report['render_node_requested']=True
        hwui_flags=[]
        require(all([a.hwui,a.minikin,a.hostgraphics]) or not any([a.hwui,a.minikin,a.hostgraphics]),'HWUI requires Minikin and host graphics together')
        if a.hwui:
            require(a.skia,'HWUI requires the checked CPU graphics profile');report['hwui_inputs']=[]
            for name,value in [('hwui',a.hwui),('minikin',a.minikin),('hostgraphics',a.hostgraphics)]:
                directory=Path(value).resolve();g=read(directory/'report.json')
                require(g['compiled'] and g['builder_sha256']==sha(ROOT/('scripts/framework-'+name+'-windows-build.py')) and g['core_build_report_sha256']==sha(build/'report.json') and g['graphics_source_report_sha256']==provenance,'Changed HWUI build profile: '+name)
                if name=='hwui':
                    require(g['complete_host_target_compiled'] and g['translation_units']==81+len(g.get('gpu_units',[])),'Incomplete HWUI host profile');hwui_flags=g['compiler_flags'];hwui_hash=sha(directory/'report.json')
                if name=='hostgraphics':require(g['hwui_build_report_sha256']==hwui_hash,'Mixed host graphics profile')
                row=g['static_archive'];file=directory/row['file'];require(file.is_file() and not file.is_symlink() and sha(file)==row['sha256'],'Changed HWUI dependency archive');graphics.append(file)
                report['hwui_inputs'].append({'component':name,'report_sha256':sha(directory/'report.json'),'archive':row})
        # A5 (art/framework/GPU-HOST.md): original Skia Ganesh and its GL backend,
        # compiled with SK_GANESH/SK_GL next to the unchanged CPU archive.
        require(not a.skia_gpu or (a.hwui and a.java_graphics),'The GPU profile requires the checked HWUI and Canvas profile')
        if a.skia_gpu:
            directory=Path(a.skia_gpu).resolve();g=read(directory/'report.json')
            require(g['compiled'] and g['builder_sha256']==sha(ROOT/'scripts/framework-skia-gpu-windows-build.py') and g['graphics_source_report_sha256']==provenance and g['skia_cpu_report_sha256']==sha(Path(a.skia).resolve()/'report.json'),'Changed Skia GPU build profile')
            row=g['static_archive'];file=directory/row['file'];require(file.is_file() and not file.is_symlink() and sha(file)==row['sha256'],'Changed Skia GPU archive');graphics.append(file)
            report['skia_gpu_input']={'report_sha256':sha(directory/'report.json'),'archive':row};report['gpu_requested']=True
        sqlite_jni=None
        require(not a.sqlite or a.hwui,'SQLite requires the HWUI profile (its ICU headers and import library)')
        if a.sqlite:
            # A3: original SQLite (external/sqlite) and its Framework JNI
            # (core/jni android_database_*, libs/androidfw CursorWindow).
            sqlite=Path(a.sqlite).resolve();g=read(sqlite/'report.json')
            require(g['verified'] and g['lock_sha256']==sha(ROOT/'art/framework/sqlite-inputs.lock.json'),'Changed original SQLite sources')
            for row in read(sqlite/'source-manifest.json'):
                file=sqlite/row['file'];require(file.is_file() and not file.is_symlink() and sha(file)==row['sha256'],'Changed original SQLite input')
            sqlite_jni=out/'sqlite-jni';shutil.copytree(sqlite/'source/frameworks/base/core/jni',sqlite_jni)
            (sqlite_jni/'androidfw').mkdir();shutil.copyfile(sources/'source/frameworks/base/libs/androidfw/CursorWindow.cpp',sqlite_jni/'androidfw/CursorWindow.cpp')
            patch=ROOT/'art/framework/windows-sqlite-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)
            require(members==['android_database_CursorWindow.cpp','android_database_SQLiteConnection.cpp','android_database_SQLiteDebug.cpp','android_database_SQLiteGlobal.cpp','android_database_SQLiteRawStatement.cpp','androidfw/CursorWindow.cpp'],'Unexpected SQLite patch members')
            changes=[{'file':name,'original_sha256':sha(sqlite_jni/name)} for name in members]
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=sqlite_jni,capture_output=True,text=True,check=True);(out/('sqlite-patch-check.log' if mode else 'sqlite-patch.log')).write_text(proc.stdout+proc.stderr)
            for row in changes:row['compiled_sha256']=sha(sqlite_jni/row['file'])
            report['patches'].append({'patch_sha256':sha(patch),'files':changes});report['sqlite_requested']=True
            report['sqlite_source_report_sha256']=sha(sqlite/'report.json')
            # Small core/jni units of the same sources: AndroidCharacter, CharsetUtils, ObbScanner, ArrayUtils.
            patch=ROOT/'art/framework/windows-core-jni.patch';require(re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)==CORE,'Unexpected core JNI patch members')
            changes=[{'file':name,'original_sha256':sha(sqlite_jni/name)} for name in CORE]
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=sqlite_jni,capture_output=True,text=True,check=True);(out/('core-patch-check.log' if mode else 'core-patch.log')).write_text(proc.stdout+proc.stderr)
            for row in changes:row['compiled_sha256']=sha(sqlite_jni/row['file'])
            report['patches'].append({'patch_sha256':sha(patch),'files':changes})
        media=None;media_jni=None
        require(not a.media or (a.sqlite and graphics),'The audio JNI requires the SQLite profile (its Parcel bridge) and the graphics link (COM)')
        if a.media:
            # Media host (art/framework/MEDIA-HOST.md): the original AudioTrack,
            # AudioRecord and AudioAttributes JNI (core/jni android_media_*) over the
            # host's classes, audio server and microphone (art/framework/windows/audio_*.cpp).
            media=Path(a.media).resolve();g=read(media/'report.json')
            require(g['verified'] and g['lock_sha256']==sha(ROOT/'art/framework/media-inputs.lock.json'),'Changed original audio sources')
            for row in read(media/'source-manifest.json'):
                file=media/row['file'];require(file.is_file() and not file.is_symlink() and sha(file)==row['sha256'],'Changed original audio input')
            media_jni=out/'media-jni';shutil.copytree(media/'source/frameworks/base/core/jni',media_jni)
            for header in sorted((media/'source/frameworks/base/media/jni').iterdir()):shutil.copyfile(header,media_jni/header.name)
            patch=ROOT/'art/framework/windows-audio-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)
            require(members==['android_media_AudioTrack.cpp','android_media_AudioAttributes.h','android_media_AudioRecord.cpp'],'Unexpected audio patch members')
            changes=[{'file':name,'original_sha256':sha(media_jni/name)} for name in members]
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=media_jni,capture_output=True,text=True,check=True);(out/('audio-patch-check.log' if mode else 'audio-patch.log')).write_text(proc.stdout+proc.stderr)
            for row in changes:row['compiled_sha256']=sha(media_jni/row['file'])
            report['patches'].append({'patch_sha256':sha(patch),'files':changes});report['media_requested']=True
            report['media_source_report_sha256']=sha(media/'report.json')
        app_gl=None
        require(not a.app_gl or (hwui_gpu and a.skia_gpu),'The app GL layer requires the HWUI GPU profile (ANGLE and its selection)')
        if a.app_gl:
            # EGL and OpenGL ES for apps (art/windows/NDK-HOST.md, "EGL and OpenGL ES
            # for apps"): the original GL JNI of libandroid_runtime (android.opengl,
            # com.google.android.gles_jni) over the app GL layer (app_gl.cpp), whose
            # table has a slot for every function of the original EGL and GLES
            # headers (scripts/app-gl-names.py).
            app_gl=Path(a.app_gl).resolve();g=read(app_gl/'report.json')
            require(g['verified'] and g['lock_sha256']==sha(ROOT/'art/framework/app-gl-inputs.lock.json'),'Changed original GL JNI sources')
            for row in read(app_gl/'source-manifest.json'):
                file=app_gl/row['file'];require(file.is_file() and not file.is_symlink() and sha(file)==row['sha256'],'Changed original GL JNI input')
            app_gl_jni=out/'app-gl-jni';app_gl_jni.mkdir()
            for row in read(app_gl/'source-manifest.json'):shutil.copyfile(app_gl/row['file'],app_gl_jni/Path(row['file']).name)
            patch=ROOT/'art/framework/windows-app-gl-jni.patch';members=re.findall(r'^--- a/(.+)$',patch.read_text(),re.M)
            gl_units=['android_opengl_EGL14.cpp','android_opengl_EGL15.cpp','android_opengl_EGLExt.cpp','android_opengl_GLES10.cpp','android_opengl_GLES10Ext.cpp',
                      'android_opengl_GLES11.cpp','android_opengl_GLES11Ext.cpp','android_opengl_GLES20.cpp','android_opengl_GLES30.cpp','android_opengl_GLES31.cpp',
                      'android_opengl_GLES31Ext.cpp','android_opengl_GLES32.cpp','com_google_android_gles_jni_EGLImpl.cpp','com_google_android_gles_jni_GLImpl.cpp','util.cpp']
            # GLUtils, ETC1 and Visibility (util.cpp) with their code, unchanged.
            gl_support=['etc1.cpp','etc1.h','poly.h','poly_clip.cpp']
            require(members==gl_units and sorted(p.name for p in app_gl_jni.iterdir())==sorted(gl_units+gl_support),'Unexpected GL JNI patch members')
            changes=[{'file':name,'original_sha256':sha(app_gl_jni/name)} for name in members]
            for mode in [['--dry-run'],[]]:
                proc=subprocess.run(['patch','--batch','--fuzz=0','-p1',*mode,'-i',str(patch)],cwd=app_gl_jni,capture_output=True,text=True,check=True);(out/('app-gl-patch-check.log' if mode else 'app-gl-patch.log')).write_text(proc.stdout+proc.stderr)
            for row in changes:row['compiled_sha256']=sha(app_gl_jni/row['file'])
            (app_gl_jni/'ETC1').mkdir();(app_gl_jni/'etc1.h').rename(app_gl_jni/'ETC1/etc1.h')
            report['patches'].append({'patch_sha256':sha(patch),'files':changes})
            # The slots: every function the original headers HWUI's profile compiles against declare.
            opengl=[Path(hwui_flags[i+1]) for i,f in enumerate(hwui_flags) if f=='-I' and hwui_flags[i+1].endswith('frameworks/native/opengl/include')]
            require(len(opengl)==1 and (opengl[0]/'EGL/egl.h').is_file(),'The HWUI profile has no original EGL and GLES headers')
            spec=importlib.util.spec_from_file_location('app_gl_names',ROOT/'scripts/app-gl-names.py');names=importlib.util.module_from_spec(spec);spec.loader.exec_module(names)
            generated=out/'app-gl-generated';found=names.generate(opengl[0],generated)
            report['app_gl']={'source_report_sha256':sha(app_gl/'report.json'),'functions':len(found),'egl':sum(n.startswith('egl') for n in found),
                              'gles':sum(n.startswith('gl') for n in found),'names_sha256':sha(generated/'app_gl_names.inc')}
        opensles=None
        require(not a.opensles or a.media,'OpenSL ES for apps requires the audio host (the host AudioTrack)')
        if a.opensles:
            # libOpenSLES.so for apps (art/windows/NDK-HOST.md, "libOpenSLES.so"): the
            # original headers and interface ID table of frameworks/wilhelm, and the
            # subset opensles.cpp implements over the host AudioTrack.
            opensles=Path(a.opensles).resolve();g=read(opensles/'report.json')
            require(g['verified'] and g['lock_sha256']==sha(ROOT/'art/framework/opensles-inputs.lock.json'),'Changed original OpenSL ES sources')
            for row in read(opensles/'source-manifest.json'):
                file=opensles/row['file'];require(file.is_file() and not file.is_symlink() and sha(file)==row['sha256'],'Changed original OpenSL ES input')
            wilhelm=opensles/'source/frameworks/wilhelm'
            report['opensles']={'source_report_sha256':sha(opensles/'report.json')}
        media_codec=None
        require(not a.media_codec or a.media,'The media codec host requires the audio host (AudioTrack and the audio server)')
        if a.media_codec:
            # Media host milestone 2 (art/framework/MEDIA-HOST.md): the original
            # Codec2 audio decoders, extractors and the MediaCodec/MediaExtractor/
            # MediaCodecList JNI, built by scripts/media-codec-build.py into one
            # archive, linked here with the audio host they play through.
            media_codec=Path(a.media_codec).resolve();g=read(media_codec/'report.json')
            require(g['target']=='windows' and g['compiled'] and g['linked'] and g['builder_sha256']==sha(ROOT/'scripts/media-codec-build.py'),'Changed media codec build')
            require(g['core_build_report_sha256']==sha(build/'report.json'),'The media codec build belongs to another core build')
            require(sha(media_codec/g['static_archive']['file'])==g['static_archive']['sha256'],'Changed media codec archive')
            report['media_codec']={'report_sha256':sha(media_codec/'report.json'),'archive_sha256':g['static_archive']['sha256'],'jni_natives':g['jni_natives']}
        dirs=[ROOT/'art/windows/java',ROOT/'art/framework/windows',private,private/'include',resources/'source/androidfw/include',resources/'source/androidfw/include_pathutils',resources/'source/incfs/include',sources/'source/frameworks/native/include',build/'dex/source/libnativehelper/include_jni',native/'source/libnativehelper/include',native/'source/libnativehelper/include_platform_header_only',build/'dex/source/system/core/libutils/binder/include',build/'dex/source/system/core/libutils/include']
        flags=b['compiler_flags']+['-std=gnu++2b','-DSTATIC_ANDROIDFW_FOR_TOOLS','-DANDRODOS_ART_CRITICAL_JNI','-DANDRODOS_ANDROID_LIBCORE']
        # The JNI macros must come from the checked Windows bootstrap patch view.
        dirs[dirs.index(build/'dex/source/libnativehelper/include_jni')]=native/'source/libnativehelper/include_jni'
        for directory in dirs:flags+=['-I',str(directory)]
        if a.skia:
            skia_flags=read(Path(a.skia)/'report.json')['compiler_flags'];flags+=['-DANDRODOS_CPU_GRAPHICS','-DSK_R32_SHIFT=0']
            for index,flag in enumerate(skia_flags):
                if flag=='-I':flags+=['-I',skia_flags[index+1]]
            skia=graphics_root/'external/skia'
            for directory in [geometry,hwui,hwui/'platform/host',graphics_root/'frameworks/base/libs/hostgraphics/include',graphics_root/'frameworks/minikin/include',skia/'client_utils/android',skia/'src/core',skia/'src/image',skia/'src/utils',skia/'src/shaders',*sorted((skia/'include').iterdir())]:
                if directory.is_dir():flags+=['-I',str(directory)]
            flags+=['-DHWUI_NULL_GPU','-DNULL_GPU_MAX_TEXTURE_SIZE=4096','-DANDRODOS_GEOMETRY_ONLY','-D__INTRODUCED_IN(n)=']
        if a.hwui:
            flags+=['-DANDRODOS_HWUI_CPU']
            for index,flag in enumerate(hwui_flags):
                if flag=='-I':flags+=['-I',hwui_flags[index+1]]
            # HWUI headers must come from the HWUI build's patched source root
            # (windows-hwui.patch: DisplayListOp layout), ahead of the original
            # tree; JNI sources keep their own patched copies next to them.
            patched_hwui=Path(a.hwui).resolve()/'source'
            require(str(patched_hwui) in hwui_flags and (patched_hwui/'RecordingCanvas.h').is_file(),'Patched HWUI source root required')
            flags=flags[:3]+['-I',str(patched_hwui)]+flags[3:]
        if a.java_graphics:
            flags.remove('-DANDRODOS_GEOMETRY_ONLY');flags+=['-DANDRODOS_JAVA_CANVAS']
        if a.skia_gpu:flags+=['-DANDRODOS_GPU']
        # The HWUI GPU profile's defines for every unit including its headers
        # (CacheManager's GrContext, Ganesh GL, the EGL declarations of hwui_egl.cpp).
        if hwui_gpu:flags+=['-DANDRODOS_HWUI_GPU','-DSK_GANESH','-DSK_GL','-DEGL_NO_PLATFORM_SPECIFIC_TYPES','-DEGLAPI=','-DGL_APICALL=','-DGL_API=','-DEGL_EGLEXT_PROTOTYPES','-DGL_GLEXT_PROTOTYPES']
        if a.java_images:flags+=['-DANDRODOS_JAVA_IMAGES']
        if a.java_fonts:flags+=['-DANDRODOS_JAVA_FONTS']
        if a.system_fonts:flags+=['-DANDRODOS_SYSTEM_FONTS']
        entry_flags={}
        if a.sqlite:
            # Flags of external/sqlite Android.bp (sqlite-minimal-defaults,
            # libsqlite and libsqlite3_android with ICU); the windows target is
            # enabled upstream.
            flags+=['-DANDRODOS_SQLITE']
            amalgamation=sqlite/'source/external/sqlite/dist/sqlite-autoconf-3440300';android_sqlite=sqlite/'source/external/sqlite/android'
            sqlite_defines=['-DNDEBUG=1','-DHAVE_USLEEP=1','-DSQLITE_HAVE_ISNAN','-DSQLITE_DEFAULT_JOURNAL_SIZE_LIMIT=1048576','-DSQLITE_THREADSAFE=2','-DSQLITE_TEMP_STORE=3',
                '-DSQLITE_POWERSAFE_OVERWRITE=1','-DSQLITE_DEFAULT_FILE_FORMAT=4','-DSQLITE_DEFAULT_AUTOVACUUM=1','-DSQLITE_ENABLE_DBSTAT_VTAB','-DSQLITE_ENABLE_MEMORY_MANAGEMENT=1',
                '-DSQLITE_ENABLE_FTS3','-DSQLITE_ENABLE_FTS3_BACKWARDS','-DSQLITE_ENABLE_FTS4','-DSQLITE_OMIT_BUILTIN_TEST','-DSQLITE_OMIT_COMPILEOPTION_DIAGS','-DSQLITE_OMIT_LOAD_EXTENSION',
                '-DSQLITE_DEFAULT_FILE_PERMISSIONS=0600','-DSQLITE_SECURE_DELETE','-DSQLITE_ENABLE_BATCH_ATOMIC_WRITE','-DBIONIC_IOCTL_NO_SIGNEDNESS_OVERLOAD','-DSQLITE_DEFAULT_LEGACY_ALTER_TABLE',
                '-DSQLITE_ALLOW_ROWID_IN_VIEW','-DSQLITE_ENABLE_BYTECODE_VTAB','-Wno-unused-parameter','-ftrivial-auto-var-init=pattern','-DSQLITE_ENABLE_ICU']
            sqlite_dirs=['-I',str(ROOT/'art/framework/windows/sqlite'),'-I',str(sqlite_jni),'-I',str(sqlite_jni/'include'),'-I',str(amalgamation),'-I',str(android_sqlite)]
            c_flags=[f for f in flags if not f.startswith('-std=') and f!='-fsized-deallocation']+['-x','c','-std=gnu11']+sqlite_defines+sqlite_dirs
            entry_flags['sqlite/sqlite3.c']=c_flags
            for name in ['sqlite3_android.cpp','PhoneNumberUtils.cpp','OldPhoneNumberUtils.cpp']:entry_flags['sqlite/'+name]=flags[:3]+sqlite_dirs+flags[3:]+['-DSQLITE_ENABLE_ICU','-DSQLITE_DEFAULT_LEGACY_ALTER_TABLE']
            for name in ['android_database_CursorWindow.cpp','android_database_SQLiteCommon.cpp','android_database_SQLiteConnection.cpp','android_database_SQLiteDebug.cpp','android_database_SQLiteGlobal.cpp','android_database_SQLiteRawStatement.cpp','androidfw/CursorWindow.cpp']:
                entry_flags['sqlite-jni/'+name.replace('/','_')]=flags[:3]+sqlite_dirs+flags[3:]
            entry_flags['windows/sqlite_runtime.cpp']=flags[:3]+sqlite_dirs+flags[3:]
        if a.media:
            # Stand-ins for the libaudioclient/libbinder headers the JNI includes
            # (art/framework/windows/media) come first; the Parcel bridge is SQLite's.
            av=media/'source/frameworks/av/media'
            media_dirs=['-I',str(ROOT/'art/framework/windows/media'),'-I',str(ROOT/'art/framework/windows/sqlite'),'-I',str(media_jni),
                        '-I',str(av/'libaudioclient/include'),'-I',str(av/'libaudioprocessing/include'),'-I',str(av/'libmediahelper/include'),
                        '-I',str(media/'source/system/media/audio/include')]
            flags+=['-DANDRODOS_MEDIA']
            media_flags=flags[:3]+media_dirs+flags[3:]
            for name in ['android_media_AudioTrack.cpp','android_media_AudioRecord.cpp','android_media_AudioAttributes.cpp','android_media_AudioTrackCallback.cpp','android_media_DeviceCallback.cpp','AudioParameter.cpp']:
                entry_flags['media-jni/'+name]=media_flags
            for name in ['audio_track.cpp','audio_record.cpp','audio_runtime.cpp']:entry_flags['windows/'+name]=media_flags
            entry_flags['windows/audio_flinger.cpp']=media_flags+['-UNOGDI','-UNOUSER']  # COM and WASAPI headers
        entries=[('jni/'+name,private/name) for name in ['android_content_res_ApkAssets.cpp','android_util_AssetManager.cpp','android_util_StringBlock.cpp','android_util_XmlBlock.cpp']]
        entries += [('windows/'+name,ROOT/'art/framework/windows'/name) for name in ['resource_runtime.cpp','resource_timers.cpp','resource_check.cpp','native_resource_check.cpp','manifest_check.cpp','resources_check.cpp','resource_diagnostics.cpp','strict_jar.cpp','absent_features.cpp','renderscript.cpp','input_transfer_token.cpp']]
        entries.append(('trace-host.cpp',build/'dex/source/system/core/libcutils/trace-host.cpp'))
        # libandroid.so's NDK asset API for apps' ELF libraries: the original
        # native/android/asset_manager.cpp beside the AssetManager JNI it reads,
        # and its table for the engine's System V forwarders (ndk_assets.cpp).
        entries += [('ndk/asset_manager.cpp',sources/'source/frameworks/base/native/android/asset_manager.cpp'),('windows/ndk_assets.cpp',ROOT/'art/framework/windows/ndk_assets.cpp'),
                    ('windows/ndk_configuration.cpp',ROOT/'art/framework/windows/ndk_configuration.cpp')]  # AConfiguration_* over androidfw's ResTable_config
        if a.skia:
            entries += [('windows/'+name,ROOT/'art/framework/windows'/name) for name in ['graphics_check.cpp','geometry_check.cpp']]
            entries += [('geometry/'+name,geometry/name) for name in ['Graphics.cpp','android_graphics_Matrix.cpp']]
        if a.hwui:entries.append(('windows/hwui_check.cpp',ROOT/'art/framework/windows/hwui_check.cpp'))
        if hwui_gpu:
            # Picture.cpp (the SkPicture wrapper of its picture-capture callback) is
            # built with the Picture JNI below.
            entries += [('hwui-jni/'+name,geometry/name) for name in ['android_graphics_HardwareRenderer.cpp','android_graphics_HardwareRendererObserver.cpp']]
            for name in ['hwui_egl.cpp','hwui_window.cpp']:
                entries.append(('windows/'+name,ROOT/'art/framework/windows'/name))
                entry_flags['windows/'+name]=flags+['-UNOGDI','-UNOUSER']
            report['hwui_gpu_requested']=True
        if opensles:
            sles_dirs=['-I',str(wilhelm/'include'),'-I',str(wilhelm/'src')]
            # The table as wilhelm's libOpenSLES compiles it (Android.bp: ANDROID, LI_API).
            entries.append(('opensles/OpenSLES_IID.cpp',wilhelm/'src/OpenSLES_IID.cpp'))
            entry_flags['opensles/OpenSLES_IID.cpp']=flags[:3]+sles_dirs+flags[3:]+['-DANDROID','-DLI_API=']
            entries.append(('windows/opensles.cpp',ROOT/'art/framework/windows/opensles.cpp'))
            entry_flags['windows/opensles.cpp']=media_flags[:3]+sles_dirs+media_flags[3:]
        if app_gl:
            # Stand-in headers (art/framework/windows/appgl) and the generated slots come first.
            gl_dirs=['-I',str(ROOT/'art/framework/windows/appgl'),'-I',str(generated)]
            for name in gl_units:
                entries.append(('appgl-jni/'+name,app_gl_jni/name))
                entry_flags['appgl-jni/'+name]=flags[:3]+gl_dirs+flags[3:]+['-include',str(ROOT/'art/framework/windows/app_gl_rename.h')]
            entry_flags['appgl-jni/util.cpp']=flags[:3]+gl_dirs+['-I',str(app_gl_jni)]+flags[3:]+['-include',str(ROOT/'art/framework/windows/app_gl_rename.h')]
            for name in ['etc1.cpp','poly_clip.cpp']:
                entries.append(('appgl-jni/'+name,app_gl_jni/name));entry_flags['appgl-jni/'+name]=flags[:3]+['-I',str(app_gl_jni)]+flags[3:]
            entries.append(('windows/app_gl.cpp',ROOT/'art/framework/windows/app_gl.cpp'))
            entry_flags['windows/app_gl.cpp']=flags[:3]+gl_dirs+flags[3:]+['-UNOGDI','-UNOUSER']
            # SurfaceTexture and HWUI's texture layer (TextureView): GPU-HOST.md.
            entries += [('windows/'+name,ROOT/'art/framework/windows'/name) for name in ['surface_texture.cpp','hwui_texture_layer.cpp']]
            entry_flags['windows/surface_texture.cpp']=flags[:3]+gl_dirs+flags[3:]+['-UNOGDI','-UNOUSER']
            entry_flags['windows/hwui_texture_layer.cpp']=flags+['-UNOGDI','-UNOUSER']
            entry_flags['windows/resource_runtime.cpp']=flags+['-DANDRODOS_APP_GL']
        if a.skia_gpu:
            for name in ['gpu_select.cpp','gpu_check.cpp','gpu_present.cpp']:
                entries.append(('windows/'+name,ROOT/'art/framework/windows'/name))
                entry_flags['windows/'+name]=flags+['-DSK_GANESH','-DSK_GL','-UNOGDI','-UNOUSER']
        if a.java_graphics:
            entries += [('canvas/'+name,geometry/name) for name in ['Bitmap.cpp','android_graphics_Canvas.cpp','Paint.cpp','android_graphics_ColorSpace.cpp','Gainmap.cpp','HardwareBufferHelpers.cpp','CreateJavaOutputStreamAdaptor.cpp','android_nio_utils.cpp','Utils.cpp']]
            entries += [('LightRefBase.cpp',build/'dex/source/system/core/libutils/LightRefBase.cpp'),('windows/canvas_check.cpp',ROOT/'art/framework/windows/canvas_check.cpp')]
            # Surface.lockCanvas binding for the engine compositor (A2).
            entries.append(('windows/window_canvas.cpp',ROOT/'art/framework/windows/window_canvas.cpp'))
        if a.java_images:
            entries += [('images/'+name,geometry/name) for name in ['BitmapFactory.cpp','ImageDecoder.cpp','NinePatch.cpp','NinePatchPeeker.cpp','ByteBufferStreamAdaptor.cpp']]
            entries.append(('windows/images_check.cpp',ROOT/'art/framework/windows/images_check.cpp'))
        if a.hwui and a.java_graphics:
            entries.append(('hwui-jni/android_graphics_RenderNode.cpp',geometry/'android_graphics_RenderNode.cpp'))
            entries.append(('hwui-jni/android_graphics_DisplayListCanvas.cpp',geometry/'android_graphics_DisplayListCanvas.cpp'))
            # Original android.graphics.Picture JNI (unpatched upstream table) and
            # its SkPicture/SkPictureRecorder wrapper.
            entries += [('hwui-jni/'+name,geometry/name) for name in ['Picture.cpp','android_graphics_Picture.cpp']]
            entries.append(('windows/rendernode_check.cpp',ROOT/'art/framework/windows/rendernode_check.cpp'))
            entries += [('view-graphics/'+name,geometry/name) for name in ['CanvasProperty.cpp', 'ColorFilter.cpp', 'Interpolator.cpp', 'MaskFilter.cpp', 'Path.cpp', 'PathEffect.cpp', 'PathMeasure.cpp', 'Region.cpp', 'RenderEffect.cpp', 'Shader.cpp', 'android_graphics_animation_NativeInterpolatorFactory.cpp', 'android_graphics_animation_RenderNodeAnimator.cpp', 'android_graphics_drawable_VectorDrawable.cpp', 'android_util_PathParser.cpp', 'android_graphics_drawable_AnimatedVectorDrawable.cpp']]
            entries += [('more-graphics/'+name.split('/')[-1],geometry/name) for name in MORE_GRAPHICS]
            entries += [('more-graphics/'+name,geometry/name) for name in DRAWING if name.endswith('.cpp')]+[('more-graphics/BufferUtils.cpp',geometry/'BufferUtils.cpp')]
            entries.append(('windows/hardware_buffer_renderer.cpp',ROOT/'art/framework/windows/hardware_buffer_renderer.cpp'))
            # Support unit for Shader and ColorFilter runtime effects (no JNI table).
            entries.append(('view-graphics/RuntimeEffectUtils.cpp',geometry/'RuntimeEffectUtils.cpp'))
            entries += [('text-jni/'+name.split('/')[-1],geometry/name) for name in ['text/GraphemeBreak.cpp','text/LineBreaker.cpp','text/MeasuredText.cpp','text/TextShaper.cpp']]
            entries.append(('jni/android_animation_PropertyValuesHolder.cpp',private/'android_animation_PropertyValuesHolder.cpp'))
            entries.append(('windows/refbase_jni.cpp',ROOT/'art/framework/windows/refbase_jni.cpp'))
        if a.java_fonts:
            entries += [('fonts/'+name,geometry/name) for name in ['Typeface.cpp','FontUtils.cpp','fonts/Font.cpp','fonts/FontFamily.cpp']]
            entries.append(('windows/fonts_check.cpp',ROOT/'art/framework/windows/fonts_check.cpp'))
            # libandroid's fonts and libjnigraphics for apps' ELF libraries (NDK-HOST.md).
            entries.append(('windows/ndk_graphics.cpp',ROOT/'art/framework/windows/ndk_graphics.cpp'))
            if app_gl:entry_flags['windows/ndk_graphics.cpp']=flags+['-DANDRODOS_APP_GL']
        if a.sqlite:
            entries.append(('sqlite/sqlite3.c',amalgamation/'sqlite3.c'))
            entries += [('sqlite/'+name,android_sqlite/name) for name in ['sqlite3_android.cpp','PhoneNumberUtils.cpp','OldPhoneNumberUtils.cpp']]
            entries += [('sqlite-jni/'+name.replace('/','_'),sqlite_jni/name) for name in ['android_database_CursorWindow.cpp','android_database_SQLiteCommon.cpp','android_database_SQLiteConnection.cpp','android_database_SQLiteDebug.cpp','android_database_SQLiteGlobal.cpp','android_database_SQLiteRawStatement.cpp','androidfw/CursorWindow.cpp']]
            entries.append(('windows/sqlite_runtime.cpp',ROOT/'art/framework/windows/sqlite_runtime.cpp'))
            entries += [('jni/'+name,sqlite_jni/name) for name in CORE]
        if a.media:
            entries += [('media-jni/'+name,media_jni/name) for name in ['android_media_AudioTrack.cpp','android_media_AudioRecord.cpp','android_media_AudioAttributes.cpp','android_media_AudioTrackCallback.cpp','android_media_DeviceCallback.cpp']]
            entries.append(('media-jni/AudioParameter.cpp',media/'source/frameworks/av/media/libmediahelper/AudioParameter.cpp'))
            entries += [('windows/'+name,ROOT/'art/framework/windows'/name) for name in ['audio_track.cpp','audio_record.cpp','microphone_client.cpp','audio_flinger.cpp','audio_runtime.cpp','camera_runtime.cpp','camera_host.cpp','camera_metadata.cpp','image_reader.cpp']]
            if app_gl:  # libmediandk.so for apps' ELF libraries (NDK-HOST.md)
                entries.append(('windows/ndk_image_reader.cpp',ROOT/'art/framework/windows/ndk_image_reader.cpp'))
                entry_flags['windows/ndk_image_reader.cpp']=flags[:3]+['-DANDRODOS_MEDIA_CODEC']*bool(media_codec)+flags[3:]
            if media_codec:entry_flags['windows/camera_host.cpp']=flags[:3]+['-DANDRODOS_MEDIA_CODEC']+flags[3:]  # the video profiles ask its encoder
        # Hardware buffers of images and bitmaps (GPU-HOST.md, "Hardware buffers"); HWUI's Bitmap.cpp calls the second.
        if a.hwui:entries+=[('windows/'+name,ROOT/'art/framework/windows'/name) for name in ['hardware_buffers.cpp','buffer_bitmap.cpp']]
        def compile(entry):
            name,path=entry;target=objects/(name.replace('/','_')+'.o');cmd=entry_flags.get(name,flags)+['-ferror-limit=5','-c',str(path),'-o',str(target)];proc=subprocess.run(cmd,capture_output=True,text=True,timeout=600);target.with_suffix('.log').write_text(proc.stdout+proc.stderr)
            row={'file':name,'source_sha256':sha(path),'exit':proc.returncode,'command':cmd,'errors':re.findall(r'(?:fatal )?error: (.*)',proc.stderr)[:5]}
            if not proc.returncode:row['object_sha256']=sha(target)
            return row
        with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:
            for row in pool.map(compile,entries):
                report['sources'].append(row);save()
                if row['exit']:print(json.dumps({k:row[k] for k in ['file','exit','errors']}),flush=True)
        require(all(row['exit']==0 for row in report['sources']),'Checked original resource JNI compilation failed')
        support=[]
        for row in read(build/'dex/report.json')['commands']:
            cmd=row['command']
            if '-c' in cmd and '-o' in cmd:
                obj=Path(cmd[cmd.index('-o')+1])
                if obj.name.startswith(('base-','log-','ziparchive-')) or obj.name=='fmt.o':
                    require(str(obj) in admitted and sha(obj)==admitted[str(obj)],'Unverified resource support object');support.append(obj)
        require(support,'Missing original resource support closure')
        helper=native/'runtime/AndroDosNativeHelper.dll.a';report['helper_import_library_sha256']=sha(helper)
        gcc=Path(subprocess.check_output(['x86_64-w64-mingw32-g++','-print-file-name=libstdc++.a'],text=True).strip()).parent
        lld=shutil.which('ld.lld-18') or shutil.which('ld.lld');require(lld,'LLD required')
        dll=runtime/'AndroDosFrameworkResources.dll'
        cmd=flags[:3]+['-fuse-ld='+lld,'-L'+str(gcc),'-static','-pthread','-shared',*thread_locks.link_flags(flags[:3],out),'-Wl,--exclude-all-symbols','-Wl,--dynamicbase,--high-entropy-va,--nxcompat',*[str(objects/(name.replace('/','_')+'.o')) for name,_ in entries],str(archive),*map(str,support),str(helper),str(Path(flags[2].split('=',1)[1])/'lib/libz.a'),'-latomic','-ladvapi32','-lws2_32','-o',str(dll)]
        if a.hwui:
            cmd.insert(cmd.index('-latomic'),str(native/'runtime/AndroDosIcu.dll.a'))
        if media_codec:
            # The media archive, its JNI entries (AndroDosMediaJniOnLoad,
            # AndroDosSoundPoolOnLoad) pulled in.
            cmd.insert(cmd.index(str(archive)),str(media_codec/'libAndroDosMediaCodec.a'))
            cmd[3:3]=['-Wl,-u,AndroDosMediaJniOnLoad','-Wl,-u,AndroDosSoundPoolOnLoad']
        if graphics:
            cmd.insert(3,'-Wl,--gc-sections')
            index=cmd.index(str(archive));cmd[index:index]=['-Wl,--start-group',*map(str,graphics)]
            cmd[cmd.index('-latomic'):cmd.index('-latomic')]=['-Wl,--end-group','-lgdi32','-luser32','-lole32','-loleaut32','-lwindowscodecs','-luuid']
        proc=subprocess.run(cmd,capture_output=True,text=True,timeout=180);(out/'link.log').write_text(proc.stdout+proc.stderr);report['link_command']=cmd;require(proc.returncode==0,'Original resource JNI link failed: '+proc.stderr[-3500:])
        headers=subprocess.check_output(['x86_64-w64-mingw32-objdump','-p',str(dll)],text=True);(out/'pe-headers.txt').write_text(headers)
        require('HIGHLOW' not in headers and all(flag in headers for flag in ['HIGH_ENTROPY_VA','DYNAMIC_BASE','NX_COMPAT']),'Unsafe resource image')
        imports=re.findall(r'DLL Name: ([^\r\n]+)',headers);allowed=['kernel32.dll','msvcrt.dll','advapi32.dll','ws2_32.dll','androdosnativehelper.dll']
        if a.hwui:allowed+=['androdosicu.dll']
        if graphics:allowed+=['gdi32.dll','user32.dll','ole32.dll','oleaut32.dll','windowscodecs.dll']
        require(all(x.lower() in allowed for x in imports),'Unexpected resource DLL import')
        image_base=int(re.search(r'\bImageBase\s+([0-9a-fA-F]+)',headers).group(1),16)
        symbols=subprocess.check_output(['x86_64-w64-mingw32-nm','-n','-C','--defined-only',str(dll)],text=True)
        symbol_report=out/'native-symbols.json';symbol_report.write_text(json.dumps({'module':dll.name,'sha256':sha(dll),'image_base':image_base,'code':[{'rva':int(address,16)-image_base,'name':name} for address,name in re.findall(r'^([0-9a-fA-F]+) [Tt] (.+)$',symbols,re.M) if int(address,16)>=image_base]},indent=2)+'\n')
        report['native_symbols_sha256']=sha(symbol_report)
        if media_codec or a.media:
            # libmedia_jni.so and libsoundpool.so: what System.loadLibrary
            # ("media_jni") and ("soundpool") load; each JNI_OnLoad forwards to
            # its entry of this DLL (stub/media_jni_stub.cpp). With the audio
            # runtime, libaudioeffect_jni.so too (android.media.audiofx).
            stubs=([('media_jni','media_jni','AndroDosMediaJniOnLoad'),('soundpool','soundpool','AndroDosSoundPoolOnLoad')] if media_codec else [])
            stubs+=[('audioeffect_jni','audioeffect_jni','AndroDosAudioEffectOnLoad')] if a.media else []
            for key,library,entry in stubs:
                stub=runtime/('lib'+library+'.so');stub_object=objects/(library+'_stub.o')
                proc=subprocess.run(flags+['-DANDRODOS_MEDIA_ENTRY="'+entry+'"','-c',str(ROOT/'art/framework/windows/mediacodec/stub/media_jni_stub.cpp'),'-o',str(stub_object)],capture_output=True,text=True)
                require(proc.returncode==0,'lib'+library+' stub compile failed: '+proc.stderr[-2000:])
                proc=subprocess.run(flags[:3]+['-fuse-ld='+lld,'-L'+str(gcc),'-static','-shared','-Wl,--dynamicbase,--high-entropy-va,--nxcompat',str(stub_object),'-o',str(stub)],capture_output=True,text=True)
                (out/(library.replace('_','-')+'-link.log')).write_text(proc.stdout+proc.stderr);require(proc.returncode==0,'lib'+library+' link failed: '+proc.stderr[-3000:])
                stub_headers=subprocess.check_output(['x86_64-w64-mingw32-objdump','-p',str(stub)],text=True);(out/(library.replace('_','-')+'-pe-headers.txt')).write_text(stub_headers)
                stub_exports=re.search(r'\[Ordinal/Name Pointer\] Table\n(.*?)\n\n',stub_headers,re.S)
                names=re.findall(r'\]\s+(\S+)',stub_exports.group(1)) if stub_exports else []
                require(names==['JNI_OnLoad'],'lib'+library+'.so must export only JNI_OnLoad: '+repr(names))
                require(all(x.lower() in ['kernel32.dll','msvcrt.dll'] for x in re.findall(r'DLL Name: ([^\r\n]+)',stub_headers)),'Unexpected lib'+library+' import')
                require(entry in headers,'The resource provider does not export '+entry)
                require(entry.encode() in stub.read_bytes(),'lib'+library+'.so does not name '+entry)
                report[key]={'file':'runtime/'+stub.name,'sha256':sha(stub),'exports':names,'entry':entry}
        if app_gl:
            for entry in ['AndroDosAppGlSysvSymbol','AndroDosNdkWindowFunctions','AndroDosAppGlAvailable']:require(entry in headers,'The resource provider does not export '+entry)
        if opensles:require('AndroDosOpenSlesSymbol' in headers,'The resource provider does not export AndroDosOpenSlesSymbol')
        report.update(linked=True,resources_report_sha256=sha(resources/'report.json'),core_link_report_sha256=sha(core/'report.json'),java_native_report_sha256=sha(native/'report.json'),imports=imports,output={'file':'runtime/'+dll.name,'bytes':dll.stat().st_size,'sha256':sha(dll)})
    except BaseException as e:report['error']=str(e);raise
    finally:save()
    print(json.dumps({k:report[k] for k in ['linked','java_executed','ui_verified']}))
if __name__=='__main__':main()
