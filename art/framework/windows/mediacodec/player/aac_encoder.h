// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// 16-bit PCM through the FDK AAC encoder (external/aac, the encoder
// C2SoftAacEnc.cpp uses), for MediaRecorder's files (recorder_writer.cpp) and
// MediaCodec's audio/mp4a-latm encoder (encoder/host_encoder.cpp). The
// settings are C2SoftAacEnc.cpp's; a bit rate the encoder does not support is
// adjusted by it, as there.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>
#include <utils/Errors.h>

struct AACENCODER;

namespace android {

class AacEncoder {
public:
    struct Config {
        int profile = 2;  // the MPEG-4 audio object type: 2 LC, 5 HE, 39 ELD
        int rate = 8000, channels = 1, bitrate = 0;
        bool adts = false;
    };
    // One access unit; the bytes are good during the call.
    using Put = std::function<status_t(const uint8_t* data, size_t size)>;
    static std::unique_ptr<AacEncoder> Create(const Config& config, status_t* error);
    ~AacEncoder();
    // Interleaved samples, any number (of all channels together).
    status_t encode(const int16_t* samples, size_t count, const Put& put);
    status_t finish(const Put& put);
    size_t frameLength() const { return mFrameLength; }                      // a channel's samples in a unit
    size_t delay() const { return mDelay; }                                  // samples before the first given one
    size_t mostBytes() const { return mOut.size(); }                         // of a unit
    int bitrate() const;                                                     // as the encoder adjusted it
    const std::vector<uint8_t>& specificConfig() const { return mSpecific; }  // csd-0

private:
    AacEncoder() = default;
    status_t open(const Config& config);
    status_t run(const int16_t* samples, int count, const Put& put);  // count < 0: the encoder's rest
    AACENCODER* mEncoder = nullptr;
    std::vector<uint8_t> mOut, mSpecific;
    size_t mFrameLength = 1024, mDelay = 0;
};

}  // namespace android
