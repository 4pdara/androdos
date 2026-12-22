// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The encoders of the host MediaCodec (jni/media_codec.cpp), beside its
// Codec2 decoders: H.264 pictures through Windows' own encoder
// (encoder_thread.h) and AAC sound through the FDK encoder
// (player/aac_encoder.h). The codec's side of their life (states, slots, the
// client) is MediaCodec::Host's. The reference tool on Linux has none.
#pragma once
#include <gui/IGraphicBufferProducer.h>
#include <media/stagefright/foundation/ABuffer.h>
#include <media/stagefright/foundation/AMessage.h>
#include <utils/Errors.h>
#include <utils/StrongPointer.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace android {

class HostEncoder {
public:
    // Never called with the codec's lock held, nor holding one the codec's calls take.
    class Client {
    public:
        virtual ~Client() = default;
        virtual void onEncoderFormat(const sp<AMessage>& format, const std::vector<uint8_t>& config) = 0;
        virtual void onEncoderOutput(const uint8_t* data, size_t size, int64_t timeUs, uint32_t flags) = 0;
        virtual void onEncoderConsumed(int slot) = 0;
        virtual void onEncoderError() = 0;
        virtual bool encoderHasRoom() = 0;  // the client reads its output
    };
    struct Setup {
        sp<AMessage> inputFormat, outputFormat;
        size_t inputSize = 0;
        sp<ABuffer> image;  // the layout of an input picture (MediaImage2)
    };
    virtual ~HostEncoder() = default;
    virtual status_t configure(const sp<AMessage>& format, Setup* setup) = 0;
    // Configured, before start: the surface pictures come from.
    virtual status_t createInputSurface(sp<IGraphicBufferProducer>*) { return INVALID_OPERATION; }
    virtual status_t setInputSurface(const sp<IGraphicBufferProducer>&) { return INVALID_OPERATION; }
    virtual bool hasInputSurface() const { return false; }
    virtual status_t start(Client* client) = 0;
    virtual status_t queue(int slot, const uint8_t* data, size_t size, int64_t timeUs, uint32_t flags) = 0;
    virtual status_t signalEndOfInputStream() { return INVALID_OPERATION; }
    virtual status_t setParameters(const sp<AMessage>&) { return OK; }
    virtual void flush() = 0;
    virtual void stop() = 0;     // no call to the client once it returned
    virtual void release() = 0;  // and the surface it made is gone
};

struct HostEncoderInfo {
    const char *name, *alias, *mediaType;
    bool video;
    uint32_t rank;
};
constexpr int kEncoderMostSide = 1920, kEncoderLeastSide = 64;
#ifdef _WIN32
// What is there: the AAC encoder always, H.264 when Windows has one.
std::vector<HostEncoderInfo> HostEncoders();
std::unique_ptr<HostEncoder> CreateHostEncoder(const char* name);  // or its alias
sp<IGraphicBufferProducer> CreatePersistentEncoderInput();         // null without an H.264 encoder
#else
inline std::vector<HostEncoderInfo> HostEncoders() { return {}; }
inline std::unique_ptr<HostEncoder> CreateHostEncoder(const char*) { return nullptr; }
inline sp<IGraphicBufferProducer> CreatePersistentEncoderInput() { return nullptr; }
#endif

}  // namespace android
