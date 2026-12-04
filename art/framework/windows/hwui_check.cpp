// Original HWUI CPU bitmap/canvas component. No display or Java API claim.
#include <cstdio>
#include <memory>
#include <hwui/Bitmap.h>
#include <hwui/Canvas.h>
#include <hwui/Paint.h>
bool AndroDosResourceIsContained();
bool AndroDosCheckHwuiRaster() {
    if(!AndroDosResourceIsContained())return false;
#define CHECK_HWUI(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_HWUI_FAILURE_LINE=%d\n",__LINE__);std::fflush(stderr);return false;}}while(false)
    auto bitmap=android::Bitmap::allocateHeapBitmap(SkImageInfo::MakeN32Premul(32,32));CHECK_HWUI(bitmap);
    auto pixels=bitmap->getSkBitmap();
    std::unique_ptr<android::Canvas> canvas(android::Canvas::create_canvas(pixels));CHECK_HWUI(canvas);
    canvas->drawColor(SK_ColorWHITE,SkBlendMode::kSrc);
    android::Paint paint;paint.setColor(SK_ColorRED);
    canvas->drawRect(4,4,12,12,paint);
    CHECK_HWUI(pixels.getColor(5,5)==SK_ColorRED && pixels.getColor(0,0)==SK_ColorWHITE);
    const auto saved=canvas->save(android::SaveFlags::MatrixClip);
    canvas->translate(16,0);canvas->clipRect(0,0,4,4,SkClipOp::kIntersect);
    paint.setColor(SK_ColorBLUE);canvas->drawRect(0,0,8,8,paint);canvas->restoreToCount(saved);
    CHECK_HWUI(pixels.getColor(17,1)==SK_ColorBLUE && pixels.getColor(21,1)==SK_ColorWHITE && pixels.getColor(1,1)==SK_ColorWHITE);
    paint.setColor(SkColorSetARGB(128,0,0,0));canvas->drawRect(24,24,28,28,paint);
    auto blend=pixels.getColor(25,25);CHECK_HWUI(SkColorGetA(blend)==255 && SkColorGetR(blend)==127 && SkColorGetG(blend)==127 && SkColorGetB(blend)==127);
    std::fputs("ANDRODOS_FRAMEWORK_GRAPHICS=HWUI-native-Bitmap-Canvas-pixels-clip-transform-alpha\n",stderr);std::fflush(stderr);
    return true;
#undef CHECK_HWUI
}
