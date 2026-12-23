// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// See encoder_thread.h.
#include "encoder/encoder_thread.h"
#include <jni.h>
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

extern "C" JavaVM* AndroDosMediaJavaVm();

namespace android {

VideoEncoderThread::VideoEncoderThread(const VideoEncoderConfig& config, sp<VideoInput> input, const Options& options)
    : mConfig(config), mInput(std::move(input)), mOptions(options) {}

VideoEncoderThread::~VideoEncoderThread() { stop(); }

bool VideoEncoderThread::open(std::string* why) {
    if (!mInput->attach(mConfig.width, mConfig.height, mConfig.bt709)) {
        *why = "the input surface is another encoder's or was released";
        return false;
    }
    std::unique_lock<std::mutex> guard(mLock);
    mThread = std::thread([this] { run(); });
    mChanged.wait(guard, [this] { return mMade != MAKING; });
    if (mMade == READY) return true;
    *why = mWhy;
    guard.unlock();
    mThread.join();
    mInput->detach();
    return false;
}

void VideoEncoderThread::start(Sink* sink) {
    std::lock_guard<std::mutex> guard(mLock);
    mSink = sink;
    mChanged.notify_all();
}

void VideoEncoderThread::flush() {
    std::unique_lock<std::mutex> guard(mLock);
    if (!mThread.joinable() || !mSink || mGone) return;
    mFlushed = false;
    mFlush = true;
    mChanged.notify_all();
    mChanged.wait(guard, [this] { return mFlushed || mStop || mGone; });
}

void VideoEncoderThread::stop() {
    {
        std::lock_guard<std::mutex> guard(mLock);
        mStop = true;
        mChanged.notify_all();
    }
    if (!mThread.joinable()) return;
    mInput->detach();  // wakes the thread, and a producer that waits
    mThread.join();
}

void VideoEncoderThread::run() {
    JavaVM* vm = AndroDosMediaJavaVm();
    JNIEnv* env = nullptr;
    JavaVMAttachArgs args{JNI_VERSION_1_4, const_cast<char*>("video-encoder"), nullptr};
    const bool attached = vm && vm->AttachCurrentThreadAsDaemon(&env, &args) == JNI_OK;
    std::string why;
    std::unique_ptr<VideoEncoder> encoder = VideoEncoder::Create(mConfig, &why);
    std::fprintf(stderr, "ANDRODOS_VIDEO_ENCODER open=%d size=%dx%d fps=%.3f bitrate=%d encoder=%s hardware=%d%s%s\n", encoder ? 1 : 0, mConfig.width,
                 mConfig.height, mConfig.fps, mConfig.bitrate, encoder ? encoder->name().c_str() : "none", encoder && encoder->hardware() ? 1 : 0,
                 encoder ? "" : " why=", encoder ? "" : why.c_str());
    std::fflush(stderr);
    {
        std::unique_lock<std::mutex> guard(mLock);
        mMade = encoder ? READY : REFUSED;
        mWhy = why;
        if (encoder) {
            mName = encoder->name();
            mHardware = encoder->hardware();
        }
        mChanged.notify_all();
        if (encoder) mChanged.wait(guard, [this] { return mSink || mStop; });
    }
    bool good = encoder != nullptr, over = false;
    uint64_t pictures = 0;
    int64_t idleUs = 0;
    std::unique_ptr<VideoFrame> last;  // to be repeated
    int repeats = 0;
    using Clock = std::chrono::steady_clock;
    Clock::time_point came = Clock::now();
    while (good && !mStop) {
        if (mFlush) {
            mInput->discard();
            std::vector<EncodedPicture> dropped;
            encoder->finish(&dropped);
            // After its end an encoder starts anew: a new one is the sure way.
            encoder.reset();
            encoder = VideoEncoder::Create(mConfig, &why);
            good = encoder != nullptr;
            over = false;
            mTimes.clear();
            mLastGiven = -1;
            mCaptureLast = mNextUs = INT64_MIN;
            last.reset();
            std::lock_guard<std::mutex> guard(mLock);
            mFlush = false;
            mFlushed = true;
            mChanged.notify_all();
            continue;
        }
        if (over) {
            std::unique_lock<std::mutex> guard(mLock);
            mChanged.wait(guard, [this] { return mFlush || mStop; });
            continue;
        }
        if (const int bitrate = mBitrate.exchange(0)) encoder->setBitrate(bitrate);
        if (!mSink->hasRoom()) {
            Sleep(2);
            continue;
        }
        std::vector<EncodedPicture> done;
        std::unique_ptr<VideoFrame> frame = mInput->take(encoder->pending() ? 5 : 50);
        if (!frame) {
            if (mInput->ended()) {
                over = true;
                good = encoder->finish(&done);
                deliver(*encoder, &done);
                if (good && !mStop) mSink->onEnd(false);
                continue;
            }
            good = encoder->poll(0, &done);
            deliver(*encoder, &done);
            idleUs = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - came).count();
            // GraphicBufferSource repeats a picture ten times at most.
            if (good && last && mOptions.repeatAfterUs > 0 && repeats < 10 && idleUs >= mOptions.repeatAfterUs) {
                ++repeats;
                came = Clock::now();
                last->timeNs += mOptions.repeatAfterUs * 1000;
                good = give(*encoder, *last, last->timeNs / 1000 + mOffsetUs);
            }
            continue;
        }
        came = Clock::now();
        repeats = 0;
        ++pictures;
        if (mOptions.repeatAfterUs > 0) {
            if (!last) last = std::make_unique<VideoFrame>();
            last->nv12 = frame->nv12;
            last->timeNs = frame->timeNs;
        }
        good = picture(*encoder, std::move(frame));
    }
    const VideoInput::Counts counts = mInput->counts();
    if (mSink) {
        std::fprintf(stderr, "ANDRODOS_VIDEO_ENCODER close=%s pictures=%llu refused=%llu late=%llu\n", good ? (over ? "ended" : "stopped") : "failed",
                     static_cast<unsigned long long>(pictures), static_cast<unsigned long long>(counts.refused), static_cast<unsigned long long>(counts.late));
        std::fflush(stderr);
    }
    encoder.reset();
    if (!good && !mStop && mSink) mSink->onEnd(true);
    {
        std::lock_guard<std::mutex> guard(mLock);
        mGone = true;
        mChanged.notify_all();
    }
    if (attached) vm->DetachCurrentThread();
}

// Which pictures are encoded, and when they are shown.
bool VideoEncoderThread::picture(VideoEncoder& encoder, std::unique_ptr<VideoFrame> frame) {
    int64_t timeUs = frame->timeNs / 1000 + mOffsetUs;
    const int slot = frame->slot;
    bool wanted = true;
    if (mOptions.captureFps > 0) {
        // GraphicBufferSource::calculateCodecTimestamp_l: a picture for every
        // 1 / captureFps, shown 1 / fps after the one before.
        if (mCaptureLast == INT64_MIN) {
            mCaptureLast = mPlayed = timeUs;
        } else {
            const int64_t steps = static_cast<int64_t>(std::floor(static_cast<double>(timeUs - mCaptureLast) * mOptions.captureFps / 1e6 + 0.5));
            if (steps > 0) {
                mCaptureLast += std::llround(static_cast<double>(steps) * 1e6 / mOptions.captureFps);
                mPlayed += std::llround(1e6 / mConfig.fps);
            } else {
                wanted = false;
            }
        }
        timeUs = mPlayed;
    } else if (mOptions.mostFps > 0) {
        const int64_t interval = std::llround(1e6 / mOptions.mostFps);
        if (mNextUs != INT64_MIN && timeUs < mNextUs - interval / 4) wanted = false;
        else mNextUs = (mNextUs == INT64_MIN || timeUs - mNextUs > interval ? timeUs : mNextUs) + interval;
    }
    const bool good = !wanted || give(encoder, *frame, timeUs);
    mInput->recycle(std::move(frame));
    if (slot >= 0) mSink->onConsumed(slot);
    return good;
}

bool VideoEncoderThread::give(VideoEncoder& encoder, const VideoFrame& frame, int64_t timeUs) {
    // An encoder needs times that rise; the client gets its own back.
    const int64_t given = std::max(timeUs, mLastGiven + 1000);
    mLastGiven = given;
    mTimes.push_back({given, timeUs});
    std::vector<EncodedPicture> done;
    const bool good = encoder.encode(frame.nv12.data(), given, mKey.exchange(false), &done);
    deliver(encoder, &done);
    return good;
}

void VideoEncoderThread::deliver(VideoEncoder& encoder, std::vector<EncodedPicture>* pictures) {
    for (EncodedPicture& picture : *pictures) {
        while (mTimes.size() > 1 && std::llabs(mTimes[1].given - picture.ptsUs) <= std::llabs(mTimes[0].given - picture.ptsUs)) mTimes.pop_front();
        if (!mTimes.empty()) {
            picture.ptsUs = mTimes.front().wanted;
            mTimes.pop_front();
        }
        if (mStop) return;
        if (encoder.sps() != mSps || encoder.pps() != mPps) {
            mSps = encoder.sps();
            mPps = encoder.pps();
            mSink->onParameterSets(mSps, mPps);
        }
        mSink->onPicture(std::move(picture));
    }
    pictures->clear();
}

}  // namespace android
