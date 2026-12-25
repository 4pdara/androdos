// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// A codec's output Surface (art/framework/MEDIA-HOST.md, milestone 3). On
// Android an android.view.Surface is the producer end of a BufferQueue
// (libgui's Surface over IGraphicBufferProducer); a video decoder renders
// into it and SurfaceFlinger composes the queued buffer. Here the Surface's
// queue is the compositor's (art/windows/java/framework_surface.cpp: the
// BLASTBufferQueue behind a SurfaceView or a window); the producer below
// holds a reference to it through the compositor's native-window bridge (the
// one HWUI's RenderThread queues its frames through) and queues 32-bit BGRA
// frames of the queue's size, which the compositor presents (CPU: GDI; GPU:
// the D3D11 presenter).
#pragma once
#include <gui/IGraphicBufferProducer.h>
#include <gui/Surface.h>
#include <jni.h>
#include <cstdint>

namespace android {

class HostSurfaceProducer : public IGraphicBufferProducer {
public:
    // A producer for a Java Surface, or null if it has no compositor queue
    // (released, or not a compositor Surface).
    static sp<HostSurfaceProducer> FromJava(JNIEnv* env, jobject surface);
    // The same for a reference to a compositor queue, which it takes (null: null).
    static sp<HostSurfaceProducer> FromQueue(void* queue);
    ~HostSurfaceProducer() override;
    // The size pictures are scaled to; false where they keep their own (an
    // ImageReader's queue), and once the queue is abandoned.
    bool size(int* width, int* height) const;
    // Queues one frame (top-down BGRA, premultiplied; the calling thread is
    // attached to the VM, as the compositor's commit calls Java listeners).
    bool post(const uint32_t* bgra, int width, int height) const;
    bool isHostQueue() const override { return true; }
    void* hostQueue() const override { return mWindow; }

private:
    HostSurfaceProducer(const void* bridge, void* window) : mBridge(bridge), mWindow(window) {}
    const void* mBridge;
    void* mWindow;
};

// The producer of a native Surface the media code was given (null if the
// Surface is not over a compositor queue).
inline sp<HostSurfaceProducer> HostProducerOf(const sp<Surface>& surface) {
    if (surface == nullptr) return nullptr;
    sp<IGraphicBufferProducer> producer = surface->getIGraphicBufferProducer();
    return producer != nullptr && producer->isHostQueue() ? static_cast<HostSurfaceProducer*>(producer.get()) : nullptr;
}

}  // namespace android

// The VM of the app (media_jni.cpp): render threads attach to it.
extern "C" JavaVM* AndroDosMediaJavaVm();
