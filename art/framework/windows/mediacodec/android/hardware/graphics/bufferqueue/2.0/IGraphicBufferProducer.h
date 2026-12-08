#pragma once
// HIDL android.hardware.graphics.bufferqueue@2.0::IGraphicBufferProducer:
// the producer end of a Surface handed to a codec HAL for video output.
// Audio milestone: no output surfaces (C2BufferQueueBlockPool is the host
// stub of mediacodec/c2_graphic.cpp); only the interface type remains.
#include <utils/RefBase.h>
namespace android {
class GraphicBuffer;
namespace hardware::graphics::bufferqueue::V2_0 {
struct IGraphicBufferProducer : public virtual RefBase {
    virtual ~IGraphicBufferProducer() {}
};
}  // namespace hardware::graphics::bufferqueue::V2_0
}  // namespace android
