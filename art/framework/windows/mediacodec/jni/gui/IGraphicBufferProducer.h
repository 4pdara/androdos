#pragma once
// libgui's IGraphicBufferProducer: the producer end of a BufferQueue, which a
// video codec renders into or an encoder reads from. The only producers here
// are the compositor queues of the engine's Surfaces (media milestone 3,
// jni/host_surface.h); the type is the handle the media JNI and the player
// pass around.
#include <utils/RefBase.h>
namespace android {
class IGraphicBufferProducer : public virtual RefBase {
public:
    virtual ~IGraphicBufferProducer() {}
    // True for a producer over a compositor queue (HostSurfaceProducer).
    virtual bool isHostQueue() const { return false; }
};
}  // namespace android
