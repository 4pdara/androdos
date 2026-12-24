// Signed Java draws using the original Bitmap/Canvas/Paint JNI. Independently
// decode its PNG with original Skia and compare every pixel with the model.
#include <jni.h>
#include <cstdio>
#include <vector>
#include "GraphicsJNI.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkData.h"
#include "include/codec/SkCodec.h"
int register_android_graphics_Bitmap(JNIEnv*);
int register_android_graphics_CreateJavaOutputStreamAdaptor(JNIEnv*);
int register_android_graphics_BitmapRegionDecoder(JNIEnv*);  // outside the namespace, as its file has it
int register_android_graphics_RuntimeXfermode(JNIEnv*);  // global in the original
namespace android {
int register_android_graphics_Canvas(JNIEnv*);
int register_android_graphics_Paint(JNIEnv*);
int register_android_graphics_ColorSpace(JNIEnv*);
int register_android_graphics_Gainmap(JNIEnv*);
#if defined(ANDRODOS_HWUI_CPU)
int register_android_view_RenderNode(JNIEnv*);
int register_android_graphics_CanvasProperty(JNIEnv*);
int register_android_graphics_ColorFilter(JNIEnv*);
int register_android_graphics_Path(JNIEnv*);
int register_android_graphics_PathMeasure(JNIEnv*);
int register_android_graphics_Region(JNIEnv*);
int register_android_graphics_animation_NativeInterpolatorFactory(JNIEnv*);
int register_android_graphics_animation_RenderNodeAnimator(JNIEnv*);
int register_android_graphics_drawable_VectorDrawable(JNIEnv*);
int register_android_util_PathParser(JNIEnv*);
int register_android_graphics_drawable_AnimatedVectorDrawable(JNIEnv*);
int register_android_animation_PropertyValuesHolder(JNIEnv*);
int register_android_graphics_text_GraphemeBreak(JNIEnv*);
int register_android_graphics_text_LineBreaker(JNIEnv*);
int register_android_graphics_text_MeasuredText(JNIEnv*);
int register_android_graphics_text_TextShaper(JNIEnv*);
int register_android_graphics_Picture(JNIEnv*);
int register_android_graphics_Color(JNIEnv*);
int register_android_graphics_PathIterator(JNIEnv*);
int register_android_graphics_pdf_PdfDocument(JNIEnv*);
int register_android_graphics_Mesh(JNIEnv*);
int register_android_graphics_MeshSpecification(JNIEnv*);
int register_android_graphics_DrawFilter(JNIEnv*);
#endif
#if defined(ANDRODOS_HWUI_GPU)
int register_android_graphics_HardwareRendererObserver(JNIEnv*);
#endif
#if defined(ANDRODOS_SQLITE)  // core/jni of the same pinned sources
int register_android_text_AndroidCharacter(JNIEnv*);
int register_android_util_CharsetUtils(JNIEnv*);
int register_android_content_res_ObbScanner(JNIEnv*);
int register_com_android_internal_util_ArrayUtils(JNIEnv*);
#endif
}
#if defined(ANDRODOS_HWUI_CPU)
int register_android_graphics_Interpolator(JNIEnv*);
int register_android_graphics_MaskFilter(JNIEnv*);
int register_android_graphics_PathEffect(JNIEnv*);
int register_android_graphics_RenderEffect(JNIEnv*);
int register_android_graphics_Shader(JNIEnv*);
int register_android_graphics_Camera(JNIEnv*);
int register_android_graphics_drawable_AnimatedImageDrawable(JNIEnv*);
int register_android_graphics_YuvImage(JNIEnv*);
bool AndroDosRegisterHardwareBufferRenderer(JNIEnv*);
#endif
#if defined(ANDRODOS_HWUI_CPU)
bool AndroDosRegisterVirtualRefBasePtr(JNIEnv*);
bool AndroDosRegisterRecordingCanvas(JNIEnv*);
bool AndroDosCheckRenderNode(JNIEnv*);
#endif
#if defined(ANDRODOS_JAVA_IMAGES)
bool AndroDosRegisterImages(JNIEnv*);
bool AndroDosCheckImages(JNIEnv*,jbyteArray,jint,jint);
#endif
#if defined(ANDRODOS_JAVA_FONTS)
bool AndroDosRegisterFonts(JNIEnv*);
#endif
bool AndroDosRegisterCanvas(JNIEnv* env) {
    JavaVM* vm=nullptr;if(env->GetJavaVM(&vm)!=JNI_OK || !vm)return false;
    GraphicsJNI::setJavaVM(vm);
    // Bind before Graphics.cpp obtains field/method IDs that may initialize
    // Canvas and ColorSpace. Keep original class initializers and native code.
    const bool registered=android::register_android_graphics_ColorSpace(env)==JNI_OK && !env->ExceptionCheck()
        && register_android_graphics_Bitmap(env)==JNI_OK && !env->ExceptionCheck()
        && android::register_android_graphics_Canvas(env)==JNI_OK && !env->ExceptionCheck()
        && android::register_android_graphics_Paint(env)==JNI_OK && !env->ExceptionCheck()
        && android::register_android_graphics_Gainmap(env)==JNI_OK && !env->ExceptionCheck()
        && register_android_graphics_CreateJavaOutputStreamAdaptor(env)==JNI_OK && !env->ExceptionCheck();
    if(!registered)return false;
#if defined(ANDRODOS_HWUI_CPU)
    // Original View display-list nodes (RenderNode JNI over the HWUI host build).
    if(android::register_android_view_RenderNode(env)!=JNI_OK || env->ExceptionCheck())return false;
    // Original RecordingCanvas JNI: RenderNode.beginRecording records into a
    // SkiaDisplayList (rendernode_check.cpp).
    if(!AndroDosRegisterRecordingCanvas(env))return false;
    // Original View/Drawable graphics JNI: paths, regions, shaders, filters,
    // effects, interpolators, RenderNode animators and vector drawables.
    if(register_android_graphics_Interpolator(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(register_android_graphics_MaskFilter(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(register_android_graphics_PathEffect(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(register_android_graphics_RenderEffect(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(register_android_graphics_Shader(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(android::register_android_graphics_CanvasProperty(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(!AndroDosRegisterVirtualRefBasePtr(env))return false;
#if defined(ANDRODOS_HWUI_GPU)
    // A window's frame metrics listener makes its observer also when the window
    // draws in software (View.addFrameMetricsListener keeps it until there is a
    // hardware renderer); Chromium asks for one before its first screen.
    if(android::register_android_graphics_HardwareRendererObserver(env)<0 || env->ExceptionCheck())return false;
#endif
    if(android::register_android_graphics_ColorFilter(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(android::register_android_graphics_Path(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(android::register_android_graphics_PathMeasure(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(android::register_android_graphics_Region(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(android::register_android_graphics_animation_NativeInterpolatorFactory(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(android::register_android_graphics_animation_RenderNodeAnimator(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(android::register_android_graphics_drawable_VectorDrawable(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(android::register_android_util_PathParser(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(android::register_android_graphics_drawable_AnimatedVectorDrawable(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(android::register_android_animation_PropertyValuesHolder(env)!=JNI_OK || env->ExceptionCheck())return false;
    // Not used by any View, but by apps: Color (HSV), Camera, PathIterator and
    // BitmapRegionDecoder (Telegram ended at Color.nativeRGBToHSV).
    if(android::register_android_graphics_Color(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(register_android_graphics_Camera(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(android::register_android_graphics_PathIterator(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(::register_android_graphics_BitmapRegionDecoder(env)!=JNI_OK || env->ExceptionCheck())return false;
    // Animated GIF and WebP (ImageDecoder), and writing PDF files.
    if(::register_android_graphics_drawable_AnimatedImageDrawable(env)!=JNI_OK || env->ExceptionCheck())return false;
    if(android::register_android_graphics_pdf_PdfDocument(env)!=JNI_OK || env->ExceptionCheck())return false;
    // Mesh, runtime xfermodes, PaintFlagsDrawFilter, YuvImage (JPEG of a camera picture) and HardwareBufferRenderer.
    if(android::register_android_graphics_MeshSpecification(env)<0 || env->ExceptionCheck())return false;
    if(android::register_android_graphics_Mesh(env)<0 || env->ExceptionCheck())return false;
    if(::register_android_graphics_RuntimeXfermode(env)<0 || env->ExceptionCheck())return false;
    if(android::register_android_graphics_DrawFilter(env)<0 || env->ExceptionCheck())return false;
    if(::register_android_graphics_YuvImage(env)<0 || env->ExceptionCheck())return false;
    if(!AndroDosRegisterHardwareBufferRenderer(env))return false;
#if defined(ANDRODOS_SQLITE)
    // AndroidCharacter (Bank Hapoalim ended at getMirror), CharsetUtils, ObbScanner and ArrayUtils.zeroize.
    if(android::register_android_text_AndroidCharacter(env)<0 || env->ExceptionCheck())return false;
    if(android::register_android_util_CharsetUtils(env)<0 || env->ExceptionCheck())return false;
    if(android::register_android_content_res_ObbScanner(env)<0 || env->ExceptionCheck())return false;
    if(android::register_com_android_internal_util_ArrayUtils(env)<0 || env->ExceptionCheck())return false;
#endif
    if(android::register_android_graphics_text_GraphemeBreak(env)<0 || env->ExceptionCheck())return false;
    if(android::register_android_graphics_text_LineBreaker(env)<0 || env->ExceptionCheck())return false;
    if(android::register_android_graphics_text_MeasuredText(env)<0 || env->ExceptionCheck())return false;
    if(android::register_android_graphics_text_TextShaper(env)<0 || env->ExceptionCheck())return false;
    // Original Picture JNI (android_graphics_Picture.cpp over Picture.cpp's SkPicture recorder).
    if(android::register_android_graphics_Picture(env)<0 || env->ExceptionCheck())return false;
#endif
#if defined(ANDRODOS_JAVA_IMAGES)
    if(!AndroDosRegisterImages(env))return false;
#endif
#if defined(ANDRODOS_JAVA_FONTS)
    if(!AndroDosRegisterFonts(env))return false;
#endif
    return true;
}
bool AndroDosCheckCanvas(JNIEnv* env) {
#define CHECK_CANVAS(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_CANVAS_FAILURE_LINE=%d\n",__LINE__);std::fflush(stderr);return false;}}while(false)
    auto type=env->FindClass("com/androdos/resourcefixture/CanvasProbe");CHECK_CANVAS(type && !env->ExceptionCheck());
    auto method=env->GetStaticMethodID(type,"run","(III)[B");CHECK_CANVAS(method && !env->ExceptionCheck());
    constexpr SkColor red=0xffd92531,blue=0xff175ab7;constexpr int offset=16;
    jvalue args[3]{};args[0].i=static_cast<jint>(red);args[1].i=static_cast<jint>(blue);args[2].i=offset;
    auto encoded=static_cast<jbyteArray>(env->CallStaticObjectMethodA(type,method,args));CHECK_CANVAS(encoded && !env->ExceptionCheck());
    const auto size=env->GetArrayLength(encoded);CHECK_CANVAS(size>32 && size<16384);
    std::vector<jbyte> bytes(size);env->GetByteArrayRegion(encoded,0,size,bytes.data());CHECK_CANVAS(!env->ExceptionCheck());
    auto codec=SkCodec::MakeFromData(SkData::MakeWithCopy(bytes.data(),bytes.size()));CHECK_CANVAS(codec && codec->dimensions()==SkISize::Make(32,32));
    SkBitmap pixels;CHECK_CANVAS(pixels.tryAllocN32Pixels(32,32));
    CHECK_CANVAS(codec->getPixels(pixels.info(),pixels.getPixels(),pixels.rowBytes())==SkCodec::kSuccess);
    for(int y=0;y<32;++y)for(int x=0;x<32;++x) {
        SkColor expected=SK_ColorWHITE;
        if(x>=4 && x<12 && y>=4 && y<12)expected=red;
        if(x>=offset && x<offset+4 && y<4)expected=blue;
        if(x>=24 && x<28 && y>=24 && y<28)expected=0xff7f7f7f;
        CHECK_CANVAS(pixels.getColor(x,y)==expected);
    }
#if defined(ANDRODOS_HWUI_CPU)
    CHECK_CANVAS(AndroDosCheckRenderNode(env));
#endif
#if defined(ANDRODOS_JAVA_IMAGES)
    CHECK_CANVAS(AndroDosCheckImages(env,encoded,static_cast<jint>(red),static_cast<jint>(blue)));
#endif
    env->DeleteLocalRef(encoded);env->DeleteLocalRef(type);
    std::fputs("ANDRODOS_FRAMEWORK_GRAPHICS=signed-Java-Bitmap-Canvas-Paint-and-PNG-all-pixels\n",stderr);std::fflush(stderr);
    return true;
#undef CHECK_CANVAS
}
