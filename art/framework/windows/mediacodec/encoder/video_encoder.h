// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// H.264 pictures for the apps that record (art/framework/CAMERA-HOST.md,
// "Recording video"). No encoder is built into the engine: Windows' own is
// used, through Media Foundation (mf_video_encoder.cpp): the graphics card's
// when it has one that works, else the software encoder of Windows. An
// edition of Windows without either (N, without its Media Feature Pack) has
// no encoder here, and apps are told so.
//
// One thread uses an encoder, from Create to its end. No picture is reordered.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace android {

struct VideoEncoderConfig {
    int width = 0, height = 0;     // even
    double fps = 30;               // what the bit rate and the key frames are planned for
    int bitrate = 0;               // a second
    double keySeconds = 1;         // between key frames; 0: each is one; negative: the first only
    bool constantBitrate = false;
    int profile = 0;               // 66, 77, 100; 0: the encoder's choice (Main or Baseline)
    bool bt709 = false;            // the pictures' matrix (else BT.601); the range is limited
};

struct EncodedPicture {
    std::vector<uint8_t> bytes;    // Annex B, without parameter sets
    int64_t ptsUs = 0;
    bool key = false;
};

class VideoEncoder {
public:
    // Whether Windows lists an encoder at all: asked once, starts none.
    static bool Available();
    // Null, and why, when no encoder takes the configuration.
    static std::unique_ptr<VideoEncoder> Create(const VideoEncoderConfig& config, std::string* why);
    virtual ~VideoEncoder() = default;
    // NV12 of width x height, rows without padding. What is finished is added to out.
    virtual bool encode(const uint8_t* nv12, int64_t ptsUs, bool key, std::vector<EncodedPicture>* out) = 0;
    // What an encoder that works on its own finished since; waits for it no longer than that.
    virtual bool poll(int milliseconds, std::vector<EncodedPicture>* out) = 0;
    // The end: every picture given and not yet finished.
    virtual bool finish(std::vector<EncodedPicture>* out) = 0;
    // Pictures given and not yet finished.
    virtual int pending() const = 0;
    virtual bool setBitrate(int bitrate) = 0;
    // Of the last pictures: empty before the first. Annex B, each with its start code.
    virtual const std::vector<uint8_t>& sps() const = 0;
    virtual const std::vector<uint8_t>& pps() const = 0;
    virtual const std::string& name() const = 0;  // for the engine's log
    virtual bool hardware() const = 0;
};

}  // namespace android
