#pragma once
// libgui's IGraphicBufferProducer: the producer end of a BufferQueue, which a
// video codec renders into or an encoder reads from. Video is media
// milestone 3; only the type exists here.
#include <utils/RefBase.h>
namespace android {
class IGraphicBufferProducer : public virtual RefBase {
public:
    virtual ~IGraphicBufferProducer() {}
};
}  // namespace android
