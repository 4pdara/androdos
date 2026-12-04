// Native CPU raster acceptance. This is not Android Canvas, a Window or an Activity UI.
#include <cstdio>
#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkPaint.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/codec/SkCodec.h"
#include "include/encode/SkPngEncoder.h"
bool AndroDosResourceIsContained();
bool AndroDosCheckCpuRaster() {
    if(!AndroDosResourceIsContained())return false;
#define CHECK_RASTER(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_RASTER_FAILURE_LINE=%d\n",__LINE__);std::fflush(stderr);return false;}}while(false)
    SkBitmap bitmap;CHECK_RASTER(bitmap.tryAllocN32Pixels(32,32));
    auto surface=SkSurfaces::WrapPixels(bitmap.pixmap());CHECK_RASTER(surface);
    auto canvas=surface->getCanvas();canvas->clear(SK_ColorWHITE);
    SkPaint paint;paint.setColor(SK_ColorRED);
    canvas->drawRect(SkRect::MakeXYWH(4,4,8,8),paint);
    CHECK_RASTER(bitmap.getColor(5,5)==SK_ColorRED && bitmap.getColor(0,0)==SK_ColorWHITE);
    canvas->save();canvas->translate(16,0);canvas->clipRect(SkRect::MakeXYWH(0,0,4,4));
    paint.setColor(SK_ColorBLUE);canvas->drawRect(SkRect::MakeWH(8,8),paint);canvas->restore();
    CHECK_RASTER(bitmap.getColor(17,1)==SK_ColorBLUE && bitmap.getColor(21,1)==SK_ColorWHITE && bitmap.getColor(1,1)==SK_ColorWHITE);
    paint.setColor(SkColorSetARGB(128,0,0,0));canvas->drawRect(SkRect::MakeXYWH(24,24,4,4),paint);
    auto blend=bitmap.getColor(25,25);CHECK_RASTER(SkColorGetA(blend)==255 && SkColorGetR(blend)==127 && SkColorGetG(blend)==127 && SkColorGetB(blend)==127);
    SkDynamicMemoryWStream stream;CHECK_RASTER(SkPngEncoder::Encode(&stream,bitmap.pixmap(),{}));
    auto encoded=stream.detachAsData();CHECK_RASTER(encoded && encoded->size()>32 && encoded->size()<16384);
    auto codec=SkCodec::MakeFromData(encoded);CHECK_RASTER(codec && codec->dimensions()==SkISize::Make(32,32));
    SkBitmap decoded;CHECK_RASTER(decoded.tryAllocN32Pixels(32,32));
    CHECK_RASTER(codec->getPixels(decoded.info(),decoded.getPixels(),decoded.rowBytes())==SkCodec::kSuccess);
    for(int y=0;y<32;++y)for(int x=0;x<32;++x)CHECK_RASTER(bitmap.getColor(x,y)==decoded.getColor(x,y));
    const char bad[]="AndroDos malformed image";CHECK_RASTER(!SkCodec::MakeFromData(SkData::MakeWithCopy(bad,sizeof(bad))));
    std::fputs("ANDRODOS_FRAMEWORK_GRAPHICS=Skia-CPU-pixels-clip-transform-alpha-PNG-roundtrip\n",stderr);std::fflush(stderr);
    return true;
#undef CHECK_RASTER
}
