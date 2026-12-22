// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The pictures an encoder is given (art/framework/CAMERA-HOST.md, "Recording
// video"): from its input Surface (a queue of the compositor like
// ImageReader's, which the camera, OpenGL ES and a Canvas fill) or from the
// byte buffers of MediaCodec. Each becomes NV12 of the encoder's size.
//
// Nothing is kept while no encoder is attached (a persistent Surface before
// its first use, or between two). Full, the queue refuses the camera's
// picture, as a phone's camera drops one without a free buffer; another
// producer waits, which is what paces OpenGL ES on a phone.
#pragma once
#include <gui/IGraphicBufferProducer.h>
#include <utils/StrongPointer.h>
#include <cstdint>
#include <memory>
#include <vector>

namespace android {

struct VideoFrame {
    std::vector<uint8_t> nv12;
    int64_t timeNs = 0;
    int slot = -1;  // the byte buffer it came in
};

class VideoInput : public IGraphicBufferProducer {
public:
    // With a queue a Java Surface can be made of; null when there is no compositor.
    static sp<VideoInput> WithSurface(int width, int height);
    static sp<VideoInput> WithoutSurface();
    ~VideoInput() override;
    void* hostQueue() const override { return mQueue; }

    // ---- The encoder's side.
    // Pictures are kept from here on, in this size and matrix. False when another encoder has it.
    bool attach(int width, int height, bool bt709);
    void detach();
    // The next picture, or null after so long, or when the end was reached.
    std::unique_ptr<VideoFrame> take(int milliseconds);
    void recycle(std::unique_ptr<VideoFrame> frame);
    void suspend(bool on);  // pictures are dropped while it is on
    // Pictures again, those from this time on, each shown so much later.
    void resume(int64_t fromNs, int64_t shiftNs);
    void discard();         // what waits
    // No more pictures: take gives what waits, then ended is true.
    void end();
    bool ended() const;
    // The Surface is no longer good for anything.
    void abandon();
    // A byte buffer's picture: planes as MediaCodec's client filled them (Image or a whole NV12/I420 buffer).
    struct Planes {
        const uint8_t *y, *u, *v;
        int yStride, chromaStride, chromaStep;
    };
    bool push(const Planes& planes, int64_t timeNs, int slot);
    struct Counts { uint64_t taken = 0, refused = 0, late = 0; };
    Counts counts() const;

    struct State;

private:
    VideoInput();
    std::shared_ptr<State> mState;
    void* mQueue = nullptr;
};

}  // namespace android
