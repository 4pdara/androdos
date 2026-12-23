// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What android.media.MediaRecorder makes of the microphone's sound and the
// camera's pictures (art/framework/MEDIA-HOST.md, "The microphone";
// CAMERA-HOST.md, "Recording video"): 16-bit PCM through the FDK AAC encoder
// (aac_encoder.cpp) and H.264 pictures that are encoded already, into an MP4
// or 3GP file (the original MediaMuxer and MPEG4Writer), or sound alone into
// an ADTS stream. Used by the MediaRecorder service (jni/media_recorder.cpp)
// and, without Java or a microphone, by the reference tool (reference.cpp
// --record-tone).
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>
#include <media/stagefright/foundation/ABase.h>
#include <utils/Errors.h>
#include <utils/StrongPointer.h>

namespace android {

class AacEncoder;
struct ABuffer;
struct MediaMuxer;

class RecorderWriter {
public:
    enum File { MPEG_4, THREE_GPP, ADTS };
    enum Profile { LC = 2, HE = 5, ELD = 39 };  // MPEG-4 audio object types
    struct Video {
        int width = 0, height = 0;  // 0: no pictures
        int bitrate = 0;
        double fps = 30, captureFps = 0;
        int rotation = 0;           // degrees clockwise a player turns the pictures by
        bool bt709 = false;
    };
    struct Config {
        File file = MPEG_4;
        Profile profile = LC;
        int rate = 8000, channels = 1, bitrate = 0;
        int latitudex10000 = -3600000, longitudex10000 = -3600000;  // the app's own values; none
        bool sound = true;
        Video video{};
    };
    // fd: a descriptor of this C library, open for writing; duplicated. Null
    // when the encoder does not take the configuration or the file is refused.
    static std::unique_ptr<RecorderWriter> Create(int fd, const Config& config);
    ~RecorderWriter();
    // Interleaved samples, any number of frames.
    status_t write(const int16_t* samples, size_t frames);
    // With pictures: the time of the first frame of sound ever written, on the pictures' clock.
    void setSoundStart(int64_t timeUs) { mSoundStart = timeUs; }
    // The pictures' parameter sets (Annex B), before the first picture; then
    // the pictures (Annex B). From another thread than the sound's.
    status_t setVideoHeader(const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps);
    status_t writeVideo(const uint8_t* data, size_t size, int64_t timeUs, bool key);
    // The rest of the sound and the file's end; an error when nothing was
    // written, or no picture where there should be some.
    status_t stop();
    int64_t bytes() const;              // of encoded sound and pictures
    int64_t durationUs() const;         // of the longer of the two
    int64_t soundUs() const { return mFrames * 1000000 / mConfig.rate; }
    int64_t indexBytes() const;         // about what the file says of its samples
    int64_t pictures() const;

private:
    explicit RecorderWriter(const Config& config);
    status_t open(int fd);
    status_t begin();  // the muxer, once every track is known
    status_t put(const uint8_t* data, size_t size);
    const Config mConfig;
    std::unique_ptr<AacEncoder> mEncoder;
    sp<MediaMuxer> mMuxer;
    ssize_t mTrack = -1, mVideoTrack = -1;
    int mFd = -1;  // ADTS
    std::vector<int16_t> mPending;
    int64_t mFrames = 0, mEncoded = 0, mSoundStart = 0;
    bool mStopped = false;
    // The sound's and the pictures' thread.
    mutable std::mutex mLock;
    bool mBegun = false;
    struct Unit { sp<ABuffer> buffer; int64_t timeUs; };
    std::vector<Unit> mWaiting;  // sound before the muxer began
    int64_t mBytes = 0, mUnits = 0, mPictures = 0, mFirstPicture = 0, mLastPicture = 0;
};

}  // namespace android
