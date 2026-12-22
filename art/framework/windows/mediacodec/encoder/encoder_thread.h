// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The thread between the pictures an encoder is given (video_input.h) and
// the encoder (video_encoder.h), for MediaCodec (host_encoder.cpp) and
// MediaRecorder (jni/media_recorder.cpp): what GraphicBufferSource does with a
// surface's pictures on Android (time lapse, a limit of pictures a second,
// the last one repeated, the time moved) and their times.
#pragma once
#include <utils/Errors.h>
#include <utils/StrongPointer.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "encoder/video_encoder.h"
#include "encoder/video_input.h"

namespace android {

class VideoEncoderThread {
public:
    // All on the encoder's thread, which is attached to the VM.
    class Sink {
    public:
        virtual ~Sink() = default;
        // Before the first picture, and when they change (Annex B).
        virtual void onParameterSets(const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) = 0;
        virtual void onPicture(EncodedPicture&& picture) = 0;
        virtual void onConsumed(int slot) { (void)slot; }  // a byte buffer's picture was given to the encoder
        // Whether more can be taken; asked before each picture.
        virtual bool hasRoom() { return true; }
        // After the last picture of an input that ended (then flush begins anew), or after a failure.
        virtual void onEnd(bool failed) = 0;
    };
    struct Options {
        double captureFps = 0;        // pictures a second to take, played at the encoder's rate
        double mostFps = 0;           // 0: no limit
        int64_t repeatAfterUs = 0;    // 0: the last picture is not repeated
    };

    VideoEncoderThread(const VideoEncoderConfig& config, sp<VideoInput> input, const Options& options);
    ~VideoEncoderThread();  // stop
    // Makes the encoder and attaches the input: false, and why, without either.
    bool open(std::string* why);
    // The pictures from now on go to the sink. Again after stop: false.
    void start(Sink* sink);
    void requestKey() { mKey = true; }
    void setBitrate(int bitrate) { mBitrate = bitrate; }
    void setTimeOffset(int64_t us) { mOffsetUs = us; }
    // Drops what waits and what the encoder has; the next picture is a key.
    void flush();
    // At once: no further call to the sink once it returned.
    void stop();
    const sp<VideoInput>& input() const { return mInput; }
    std::string name() const { return mName; }
    bool hardware() const { return mHardware; }

private:
    void run();
    bool picture(VideoEncoder& encoder, std::unique_ptr<VideoFrame> frame);
    bool give(VideoEncoder& encoder, const VideoFrame& frame, int64_t timeUs);
    void deliver(VideoEncoder& encoder, std::vector<EncodedPicture>* pictures);
    const VideoEncoderConfig mConfig;
    const sp<VideoInput> mInput;
    const Options mOptions;
    std::string mName;
    bool mHardware = false;

    std::mutex mLock;
    std::condition_variable mChanged;
    std::thread mThread;
    std::string mWhy;
    enum { MAKING, REFUSED, READY } mMade = MAKING;
    Sink* mSink = nullptr;
    bool mFlushed = true, mGone = false;
    std::atomic<bool> mStop{false}, mFlush{false}, mKey{false};
    std::atomic<int> mBitrate{0};
    std::atomic<int64_t> mOffsetUs{0};

    // The thread's own.
    struct Time { int64_t given, wanted; };
    std::deque<Time> mTimes;
    int64_t mLastGiven = -1;
    std::vector<uint8_t> mSps, mPps;
    int64_t mCaptureLast = INT64_MIN, mPlayed = 0, mNextUs = INT64_MIN;
};

}  // namespace android
