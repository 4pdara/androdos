"""Compare every Canvas-profile native descriptor/annotation with pinned classes.

Uses the JDK class disassembler, not a guessed source annotation or Java stub.
The C++ build separately checks each function signature and SysV ABI bridge.
"""
import argparse,hashlib,json,re,subprocess,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
TABLES=[('Bitmap','Bitmap.cpp','gBitmapMethods',46),('Canvas','android_graphics_Canvas.cpp','gMethods',33),('BaseCanvas','android_graphics_Canvas.cpp','gDrawMethods',32),('BaseRecordingCanvas','android_graphics_Canvas.cpp','gRecordingDrawMethods',32),('Paint','Paint.cpp','methods',90),('ColorSpace$Rgb$Native','android_graphics_ColorSpace.cpp','gColorSpaceRgbMethods',2),('Gainmap','Gainmap.cpp','gGainmapMethods',24)]
def sha(file):return hashlib.sha256(file.read_bytes()).hexdigest()
def require(value,message):
    if not value:raise ValueError(message)
IMAGE_TABLES=[('BitmapFactory','BitmapFactory.cpp','gMethods',5),('ImageDecoder','ImageDecoder.cpp','gImageDecoderMethods',11),('NinePatch','NinePatch.cpp','gNinePatchMethods',4)]
FONT_TABLES=[('Typeface','Typeface.cpp','gTypefaceMethods',18),('fonts.Font$Builder','fonts/Font.cpp','gFontBuilderMethods',4),('fonts.Font','fonts/Font.cpp','gFontMethods',15),('fonts.FontFileUtil','fonts/Font.cpp','gFontFileUtilMethods',3),('fonts.FontFamily$Builder','fonts/FontFamily.cpp','gFontFamilyBuilderMethods',4),('fonts.FontFamily','fonts/FontFamily.cpp','gFontFamilyMethods',4)]
RENDER_NODE_TABLES=[('RenderNode','android_graphics_RenderNode.cpp','gMethods',90),('RecordingCanvas','android_graphics_DisplayListCanvas.cpp','gMethods',12)]
# View/Drawable graphics JNI (windows-view-graphics-jni.patch); a table registered
# for two classes is checked against each class.
VIEW_TABLES=[('Path','Path.cpp','methods',43),('PathMeasure','PathMeasure.cpp','methods',9),('Region','Region.cpp','gRegionMethods',23),('RegionIterator','Region.cpp','gRegionIterMethods',3),('RuntimeShader','Shader.cpp','gRuntimeShaderMethods',11),('ComposeShader','Shader.cpp','gComposeShaderMethods',1),('SweepGradient','Shader.cpp','gSweepGradientMethods',1),('RadialGradient','Shader.cpp','gRadialGradientMethods',1),('LinearGradient','Shader.cpp','gLinearGradientMethods',1),('BitmapShader','Shader.cpp','gBitmapShaderMethods',1),('Shader','Shader.cpp','gShaderMethods',1),('RuntimeColorFilter','ColorFilter.cpp','runtime_color_filter_methods',7),('ColorMatrixColorFilter','ColorFilter.cpp','colormatrix_methods',2),('LightingColorFilter','ColorFilter.cpp','lighting_methods',3),('PorterDuffColorFilter','ColorFilter.cpp','blendmode_methods',1),('BlendModeColorFilter','ColorFilter.cpp','blendmode_methods',1),('ColorFilter','ColorFilter.cpp','colorfilter_methods',1),('DiscretePathEffect','PathEffect.cpp','gDiscretePathEffectMethods',1),('CornerPathEffect','PathEffect.cpp','gCornerPathEffectMethods',1),('PathDashPathEffect','PathEffect.cpp','gPathDashPathEffectMethods',1),('DashPathEffect','PathEffect.cpp','gDashPathEffectMethods',1),('SumPathEffect','PathEffect.cpp','gSumPathEffectMethods',1),('ComposePathEffect','PathEffect.cpp','gComposePathEffectMethods',1),('PathEffect','PathEffect.cpp','gPathEffectMethods',1),('TableMaskFilter','MaskFilter.cpp','gTableMaskFilterMethods',3),('EmbossMaskFilter','MaskFilter.cpp','gEmbossMaskFilterMethods',1),('BlurMaskFilter','MaskFilter.cpp','gBlurMaskFilterMethods',1),('MaskFilter','MaskFilter.cpp','gMaskFilterMethods',1),('Interpolator','Interpolator.cpp','gInterpolatorMethods',6),('RenderEffect','RenderEffect.cpp','gRenderEffectMethods',9),('CanvasProperty','CanvasProperty.cpp','gMethods',2),('animation.RenderNodeAnimator','android_graphics_animation_RenderNodeAnimator.cpp','gMethods',13),('animation.NativeInterpolatorFactory','android_graphics_animation_NativeInterpolatorFactory.cpp','gMethods',11),('drawable.VectorDrawable','android_graphics_drawable_VectorDrawable.cpp','gMethods',54),('android.util.PathParser','android_util_PathParser.cpp','gMethods',9),('drawable.AnimatedVectorDrawable','android_graphics_drawable_AnimatedVectorDrawable.cpp','gMethods',14),('text.GraphemeBreak','text/GraphemeBreak.cpp','gMethods',1),('text.LineBreaker','text/LineBreaker.cpp','gMethods',10),('text.MeasuredText','text/MeasuredText.cpp','gMTMethods',6),('text.MeasuredText$Builder','text/MeasuredText.cpp','gMTBuilderMethods',5),('text.PositionedGlyphs','text/TextShaper.cpp','gResultMethods',16),('text.TextRunShaper','text/TextShaper.cpp','gMethods',2),('Picture','android_graphics_Picture.cpp','gMethods',9),
    # windows-more-graphics-jni.patch
    ('Color','android_graphics_Color.cpp','gColorMethods',2),('Camera','Camera.cpp','gCameraMethods',16),('PathIterator','PathIterator.cpp','methods',5),('BitmapRegionDecoder','BitmapRegionDecoder.cpp','gBitmapRegionDecoderMethods',8),
    ('drawable.AnimatedImageDrawable','AnimatedImageDrawable.cpp','gAnimatedImageDrawableMethods',17),('pdf.PdfDocument','pdf/PdfDocument.cpp','gPdfDocument_Methods',5),
    # windows-drawing-jni.patch
    ('DrawFilter','PaintFilter.cpp','drawfilter_methods',1),('PaintFlagsDrawFilter','PaintFilter.cpp','paintflags_methods',1),('YuvImage','YuvToJpegEncoder.cpp','gYuvImageMethods',2),
    ('Mesh','android_graphics_Mesh.cpp','gMeshMethods',7),('MeshSpecification','MeshSpecification.cpp','gMeshSpecificationMethods',4),('RuntimeXfermode','RuntimeXfermode.cpp','gRuntimeXfermodeMethods',9)]
# A5 milestone 2 (windows-hardware-renderer-jni.patch): the original
# HardwareRenderer JNI (ThreadedRenderer) and its frame-metrics observer.
HARDWARE_RENDERER_TABLES=[('HardwareRenderer','android_graphics_HardwareRenderer.cpp','gMethods',73),('HardwareRendererObserver','android_graphics_HardwareRendererObserver.cpp','gMethods',2)]
def native_methods(images=False,fonts=False,render_node=False,view_graphics=False,hardware_renderer=False):
    """How many natives the audit must have checked (also required by framework-windows-tests.py)."""
    return (279 if images else 259)+(48 if fonts else 0)+(102 if render_node else 0)+(367 if view_graphics else 0)+(75 if hardware_renderer else 0)
def audit(framework,jni,javap,images=False,fonts=False,render_node=False,view_graphics=False,hardware_renderer=False):
    f=json.loads((framework/'report.json').read_text());jar=framework/'framework.classes.jar'
    require(f['status']=='built' and f['framework_dex_built'] and f['lock_sha256']==sha(ROOT/'art/framework/inputs.lock.json') and sha(jar)==f['class_jar_sha256'],'Changed audited Framework classes')
    report={'passed':False,'java_executed':False,'ui_verified':False,'framework_build_report_sha256':sha(framework/'report.json'),'class_jar_sha256':sha(jar),'classes':[]}
    with zipfile.ZipFile(jar) as archive:
        for clazz,file,table,count in TABLES+(IMAGE_TABLES if images else [])+(FONT_TABLES if fonts else [])+(RENDER_NODE_TABLES if render_node else [])+(VIEW_TABLES if view_graphics else [])+(HARDWARE_RENDERER_TABLES if hardware_renderer else []):
            # A table is a JNINativeMethod array or (HardwareRendererObserver) a std::array.
            source=jni/file;text=source.read_text();body=re.search(r'static const (?:JNINativeMethod '+table+r'\[\]|std::array '+table+r') = \{(.*?)\n\};',text,re.S)
            require(body,'Missing checked native table: '+table)
            rows=re.findall(r'MAKE_JNI_(?:(FAST|CRITICAL)_)?NATIVE_METHOD\("([^"]+)",\s*"([^"]+)",\s*([\w:]+)\)',body[1])
            require(len(rows)==count and '(void*)' not in body[1],'Unchecked or missing native bridge: '+table)
            expected={name+descriptor:kind or 'NORMAL' for kind,name,descriptor,_ in rows};require(len(expected)==count,'Duplicate native descriptor')
            full=clazz if clazz.startswith('android.util.') else 'android.graphics.'+clazz  # PathParser is android.util
            command=[str(javap),'-p','-v','-cp',str(jar),full]
            process=subprocess.run(command,capture_output=True,text=True,timeout=45);require(process.returncode==0,'Class disassembly failed: '+clazz)
            actual={}
            for block in re.findall(r'^  (?! )[\s\S]*?(?=^  (?! )|\Z)',process.stdout,re.M):
                declaration=block.splitlines()[0]
                if not re.match(r'  .*\bnative\s+\S+\s+\w+\(',declaration):continue
                name=re.search(r'([\w$]+)\(',declaration)[1];descriptor=re.search(r'    descriptor: (\S+)',block)[1]
                annotations=re.findall(r'dalvik.annotation.optimization.(FastNative|CriticalNative)',block)
                require(len(annotations)<=1,'Ambiguous native annotations')
                actual[name+descriptor]={'FastNative':'FAST','CriticalNative':'CRITICAL'}.get(annotations[0] if annotations else '', 'NORMAL')
            require(actual==expected,'Native descriptors/annotations differ from candidate: '+clazz)
            data=archive.read(full.replace('.','/')+'.class')
            report['classes'].append({'class':full.replace('.','/'),'class_sha256':hashlib.sha256(data).hexdigest(),'native_source_sha256':sha(source),'table':table,'methods':[{'name':name,'descriptor':descriptor,'kind':kind or 'NORMAL','implementation':implementation} for kind,name,descriptor,implementation in rows]})
    report.update(passed=True,native_methods=sum(len(c['methods']) for c in report['classes']))
    require(report['native_methods']==native_methods(images,fonts,render_node,view_graphics,hardware_renderer),'Incomplete Canvas native audit')
    return report
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['framework','jni','output']:p.add_argument('--'+name,required=True)
    p.add_argument('--fonts',action='store_true')
    p.add_argument('--images',action='store_true')
    p.add_argument('--render-node',action='store_true')
    p.add_argument('--view-graphics',action='store_true')
    p.add_argument('--javap',default='/usr/lib/jvm/java-21-openjdk-amd64/bin/javap');a=p.parse_args()
    result=audit(Path(a.framework).resolve(),Path(a.jni).resolve(),Path(a.javap).resolve(),a.images,a.fonts,a.render_node,a.view_graphics);Path(a.output).write_text(json.dumps(result,indent=2)+'\n');print(json.dumps({k:result[k] for k in ['passed','native_methods','java_executed','ui_verified']}))
if __name__=='__main__':main()
