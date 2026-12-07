// Signed Java records a RenderNode through the original RecordingCanvas JNI
// (RenderNodeProbe.record: beginRecording, drawRect, endRecording). HWUI's
// own RenderNodeDrawable then draws that node into a Skia raster canvas, the
// CPU drawing SkiaCpuPipeline does on host builds, and every pixel is compared.
#include <jni.h>
#include <cstdio>
#include "RenderNode.h"
#include "pipeline/skia/RenderNodeDrawable.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"

namespace android {
int register_android_view_DisplayListCanvas(JNIEnv*);
namespace uirenderer {
// HWUI's test hook (RenderNode.h declares "friend class TestUtils" for it).
// The body is the original tests/common/TestUtils.h
// syncHierarchyPropertiesAndDisplayListImpl: staging properties and the
// staging display list become the ones drawn, as RenderNode::prepareTree does
// on the render thread, which this CPU profile does not run.
class TestUtils {
public:
    static void syncHierarchyPropertiesAndDisplayListImpl(RenderNode* node) {
        MarkAndSweepRemoved observer(nullptr);
        node->syncProperties();
        if (node->mNeedsDisplayListSync) {
            node->mNeedsDisplayListSync = false;
            node->syncDisplayList(observer, nullptr);
        }
        auto& displayList = node->getDisplayList();
        if (displayList) {
            displayList.updateChildren([](RenderNode* child) {
                syncHierarchyPropertiesAndDisplayListImpl(child);
            });
        }
    }
};
}  // namespace uirenderer
}  // namespace android

bool AndroDosRegisterRecordingCanvas(JNIEnv* env) {
    return android::register_android_view_DisplayListCanvas(env)==JNI_OK && !env->ExceptionCheck();
}

bool AndroDosCheckRenderNode(JNIEnv* env) {
#define CHECK_NODE(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_RENDERNODE_FAILURE_LINE=%d\n",__LINE__);std::fflush(stderr);return false;}}while(false)
    using android::uirenderer::RenderNode;
    auto type=env->FindClass("com/androdos/resourcefixture/RenderNodeProbe");CHECK_NODE(type && !env->ExceptionCheck());
    auto method=env->GetStaticMethodID(type,"record","(I)Landroid/graphics/RenderNode;");CHECK_NODE(method && !env->ExceptionCheck());
    constexpr SkColor red=0xffd92531;
    jvalue args[1]{};args[0].i=static_cast<jint>(red);
    auto node=env->CallStaticObjectMethodA(type,method,args);CHECK_NODE(node && !env->ExceptionCheck());
    auto node_type=env->FindClass("android/graphics/RenderNode");CHECK_NODE(node_type && !env->ExceptionCheck());
    auto field=env->GetFieldID(node_type,"mNativeRenderNode","J");CHECK_NODE(field && !env->ExceptionCheck());
    auto native=reinterpret_cast<RenderNode*>(static_cast<intptr_t>(env->GetLongField(node,field)));CHECK_NODE(native && !env->ExceptionCheck());
    // Recorded, not yet drawn: the display list is still the staging one.
    CHECK_NODE(native->isValid() && !native->isRenderable());
    android::uirenderer::TestUtils::syncHierarchyPropertiesAndDisplayListImpl(native);
    CHECK_NODE(native->isRenderable() && native->getWidth()==32 && native->getHeight()==32);
    SkBitmap pixels;CHECK_NODE(pixels.tryAllocN32Pixels(32,32));
    SkCanvas canvas(pixels);canvas.clear(SK_ColorWHITE);
    {
        android::uirenderer::skiapipeline::RenderNodeDrawable drawable(native,&canvas);
        canvas.drawDrawable(&drawable);
    }
    for(int y=0;y<32;++y)for(int x=0;x<32;++x) {
        const SkColor expected=(x>=4 && x<12 && y>=4 && y<12) ? red : SK_ColorWHITE;
        CHECK_NODE(pixels.getColor(x,y)==expected);
    }
    env->DeleteLocalRef(node);env->DeleteLocalRef(node_type);env->DeleteLocalRef(type);
    std::fputs("ANDRODOS_FRAMEWORK_GRAPHICS=signed-Java-RenderNode-recording-HWUI-RenderNodeDrawable-raster-all-pixels\n",stderr);std::fflush(stderr);
    return true;
#undef CHECK_NODE
}
