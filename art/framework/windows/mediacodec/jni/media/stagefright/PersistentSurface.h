#pragma once
// libstagefright's PersistentSurface: an encoder input surface that outlives
// its codec. Here its producer is a VideoInput (encoder/video_input.h), whose
// queue the Java Surface is made of.
#include <gui/IGraphicBufferProducer.h>
#include <utils/RefBase.h>
namespace android {
struct PersistentSurface : public RefBase {
    PersistentSurface() {}
    explicit PersistentSurface(const sp<IGraphicBufferProducer>& producer) : mBufferProducer(producer) {}
    const sp<IGraphicBufferProducer>& getBufferProducer() const { return mBufferProducer; }
private:
    sp<IGraphicBufferProducer> mBufferProducer;
};
}  // namespace android
