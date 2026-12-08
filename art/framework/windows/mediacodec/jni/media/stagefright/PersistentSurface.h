#pragma once
// libstagefright's PersistentSurface: an encoder input surface that outlives
// its codec (a BufferQueue, HIDL or AIDL graphic buffer source). Encoders and
// input surfaces are not part of this milestone; MediaCodec cannot make one
// (MediaCodec::CreatePersistentInputSurface returns none).
#include <gui/IGraphicBufferProducer.h>
#include <utils/RefBase.h>
namespace android {
struct PersistentSurface : public RefBase {
    PersistentSurface() {}
    const sp<IGraphicBufferProducer>& getBufferProducer() const { return mBufferProducer; }
private:
    sp<IGraphicBufferProducer> mBufferProducer;
};
}  // namespace android
