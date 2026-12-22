// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What android.media.MediaRecorder makes of the microphone's sound
// (art/framework/MEDIA-HOST.md, "The microphone"): 16-bit PCM through the FDK
// AAC encoder (external/aac, the encoder C2SoftAacEnc.cpp uses) into an MP4 or
// 3GP file (the original MediaMuxer and MPEG4Writer) or an ADTS stream. Used
// by the MediaRecorder service (jni/media_recorder.cpp) and, without Java or a
// microphone, by the reference tool (reference.cpp --record-tone).
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#include <media/stagefright/foundation/ABase.h>
#include <utils/Errors.h>
#include <utils/StrongPointer.h>

struct AACENCODER;

namespace android {

struct MediaMuxer;

class RecorderWriter {
public:
    enum File { MPEG_4, THREE_GPP, ADTS };
    enum Profile { LC = 2, HE = 5, ELD = 39 };  // MPEG-4 audio object types
    struct Config {
        File file = MPEG_4;
        Profile profile = LC;
        int rate = 8000, channels = 1, bitrate = 0;
        int latitudex10000 = -3600000, longitudex10000 = -3600000;  // the app's own values; none
    };
    // fd: a descriptor of this C library, open for writing; duplicated. Null
    // when the encoder does not take the configuration or the file is refused.
    static std::unique_ptr<RecorderWriter> Create(int fd, const Config& config);
    ~RecorderWriter();
    // Interleaved samples, any number of frames.
    status_t write(const int16_t* samples, size_t frames);
    // The rest of the sound and the file's end; an error when nothing was written.
    status_t stop();
    int64_t bytes() const { return mBytes; }            // of encoded sound
    int64_t durationUs() const { return mFrames * 1000000 / mConfig.rate; }

private:
    explicit RecorderWriter(const Config& config);
    status_t open(int fd);
    status_t encode(const int16_t* samples, int count);  // count < 0: the encoder's rest
    status_t put(const uint8_t* data, size_t size);
    Config mConfig;
    AACENCODER* mEncoder = nullptr;
    sp<MediaMuxer> mMuxer;
    ssize_t mTrack = -1;
    int mFd = -1;  // ADTS
    std::vector<int16_t> mPending;
    std::vector<uint8_t> mOut;
    size_t mFrameLength = 1024;
    int64_t mFrames = 0, mEncoded = 0, mBytes = 0;
    bool mStopped = false;
};

}  // namespace android
