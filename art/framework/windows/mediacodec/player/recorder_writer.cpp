// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// See recorder_writer.h.
#include "recorder_writer.h"

#include "aac_encoder.h"
#include <media/stagefright/MediaCodec.h>
#include <media/stagefright/MediaCodecConstants.h>
#include <media/stagefright/MediaMuxer.h>
#include <media/stagefright/foundation/ABuffer.h>
#include <media/stagefright/foundation/AMessage.h>
#include <unistd.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
extern "C" void AndroDosMediaHostDescriptors(bool host);  // jni/guest_fd.cpp: a descriptor of this C library
#endif

namespace android {

std::unique_ptr<RecorderWriter> RecorderWriter::Create(int fd, const Config& config) {
    std::unique_ptr<RecorderWriter> writer(new RecorderWriter(config));
    return writer->open(fd) == OK ? std::move(writer) : nullptr;
}

RecorderWriter::RecorderWriter(const Config& config) : mConfig(config) {}

RecorderWriter::~RecorderWriter() {
    if (!mStopped && (mFrames > 0 || mPictures > 0)) stop();
    mMuxer.clear();
    if (mFd >= 0) close(mFd);
}

status_t RecorderWriter::open(int fd) {
    if (mConfig.sound) {
        AacEncoder::Config sound;
        sound.profile = mConfig.profile;
        sound.rate = mConfig.rate;
        sound.channels = mConfig.channels;
        sound.bitrate = mConfig.bitrate;
        sound.adts = mConfig.file == ADTS;
        status_t error = OK;
        mEncoder = AacEncoder::Create(sound, &error);
        if (mEncoder == nullptr) return error;
    }
    if (mConfig.file == ADTS) {
        if (!mConfig.sound || mConfig.video.width) return BAD_VALUE;
        mFd = dup(fd);
        return mFd >= 0 ? OK : UNKNOWN_ERROR;
    }
#ifdef _WIN32
    AndroDosMediaHostDescriptors(true);
#endif
    mMuxer = MediaMuxer::create(fd, mConfig.file == THREE_GPP ? MediaMuxer::OUTPUT_FORMAT_THREE_GPP : MediaMuxer::OUTPUT_FORMAT_MPEG_4);
#ifdef _WIN32
    AndroDosMediaHostDescriptors(false);
#endif
    if (mMuxer == nullptr) return UNKNOWN_ERROR;
    if (mConfig.sound) {
        sp<AMessage> format = new AMessage;
        format->setString("mime", "audio/mp4a-latm");
        format->setInt32("channel-count", mConfig.channels);
        format->setInt32("sample-rate", mConfig.rate);
        format->setInt32("bitrate", mEncoder->bitrate());
        format->setInt32("max-input-size", static_cast<int32_t>(mEncoder->mostBytes()));
        const std::vector<uint8_t>& specific = mEncoder->specificConfig();
        format->setBuffer("csd-0", ABuffer::CreateAsCopy(specific.data(), specific.size()));
        mTrack = mMuxer->addTrack(format);
        if (mTrack < 0) return static_cast<status_t>(mTrack);
    }
    if (mConfig.latitudex10000 != -3600000 && mConfig.longitudex10000 != -3600000) {
        mMuxer->setLocation(mConfig.latitudex10000, mConfig.longitudex10000);
    }
    if (mConfig.video.width) return mMuxer->setOrientationHint(mConfig.video.rotation);
    return begin();
}

status_t RecorderWriter::begin() {
    const status_t started = mMuxer->start();
    mBegun = started == OK;
    return started;
}

status_t RecorderWriter::setVideoHeader(const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) {
    std::lock_guard<std::mutex> guard(mLock);
    if (!mConfig.video.width || mStopped) return INVALID_OPERATION;
    if (mBegun) return OK;  // the file has one description: an encoder does not change its own midway
    const Video& video = mConfig.video;
    sp<AMessage> format = new AMessage;
    format->setString("mime", "video/avc");
    format->setInt32("width", video.width);
    format->setInt32("height", video.height);
    format->setInt32("bitrate", video.bitrate);
    format->setInt32("max-bitrate", video.bitrate);
    format->setInt32("frame-rate", static_cast<int32_t>(std::lround(video.fps)));
    if (video.captureFps > 0) format->setFloat("time-lapse-fps", static_cast<float>(video.captureFps));
    format->setInt32("max-input-size", video.width * video.height * 3 / 2);
    format->setInt32(KEY_COLOR_STANDARD, video.bt709 ? COLOR_STANDARD_BT709 : COLOR_STANDARD_BT601_NTSC);
    format->setInt32(KEY_COLOR_RANGE, COLOR_RANGE_LIMITED);
    format->setInt32(KEY_COLOR_TRANSFER, COLOR_TRANSFER_SDR_VIDEO);
    format->setBuffer("csd-0", ABuffer::CreateAsCopy(sps.data(), sps.size()));
    format->setBuffer("csd-1", ABuffer::CreateAsCopy(pps.data(), pps.size()));
    mVideoTrack = mMuxer->addTrack(format);
    if (mVideoTrack < 0) return static_cast<status_t>(mVideoTrack);
    status_t result = begin();
    for (const Unit& unit : mWaiting) {
        if (result == OK) result = mMuxer->writeSampleData(unit.buffer, static_cast<size_t>(mTrack), unit.timeUs, MediaCodec::BUFFER_FLAG_SYNCFRAME);
    }
    mWaiting.clear();
    return result;
}

status_t RecorderWriter::writeVideo(const uint8_t* data, size_t size, int64_t timeUs, bool key) {
    sp<ABuffer> buffer = ABuffer::CreateAsCopy(data, size);
    {
        std::lock_guard<std::mutex> guard(mLock);
        if (!mBegun || mStopped) return INVALID_OPERATION;
        if (mPictures++ == 0) mFirstPicture = timeUs;
        mLastPicture = timeUs;
        mBytes += static_cast<int64_t>(size);
    }
    return mMuxer->writeSampleData(buffer, static_cast<size_t>(mVideoTrack), timeUs, key ? static_cast<uint32_t>(MediaCodec::BUFFER_FLAG_SYNCFRAME) : 0u);
}

status_t RecorderWriter::put(const uint8_t* data, size_t size) {
    int64_t samples = mEncoded;
    mEncoded += static_cast<int64_t>(mEncoder->frameLength());
    if (mConfig.file == ADTS) {
        mBytes += static_cast<int64_t>(size);
        while (size) {
            const ssize_t count = ::write(mFd, data, static_cast<unsigned>(size));
            if (count <= 0) return ERROR_IO;
            data += count;
            size -= static_cast<size_t>(count);
        }
        return OK;
    }
    // A buffer the muxer's thread writes later: its own copy.
    sp<ABuffer> buffer = ABuffer::CreateAsCopy(data, size);
    int64_t timeUs = samples * 1000000 / mConfig.rate;
    if (mConfig.video.width) {
        // What the encoder puts before the sound does not delay it against the pictures.
        timeUs = mSoundStart + (samples - static_cast<int64_t>(mEncoder->delay())) * 1000000 / mConfig.rate;
    }
    {
        std::lock_guard<std::mutex> guard(mLock);
        mBytes += static_cast<int64_t>(size);
        ++mUnits;
        if (!mBegun) {
            mWaiting.push_back({buffer, timeUs});
            return OK;
        }
    }
    return mMuxer->writeSampleData(buffer, static_cast<size_t>(mTrack), timeUs, MediaCodec::BUFFER_FLAG_SYNCFRAME);
}

status_t RecorderWriter::write(const int16_t* samples, size_t frames) {
    if (mStopped || mEncoder == nullptr) return INVALID_OPERATION;
    mFrames += static_cast<int64_t>(frames);
    // Whole encoder frames: one access unit each.
    const size_t unit = mEncoder->frameLength() * static_cast<size_t>(mConfig.channels);
    mPending.insert(mPending.end(), samples, samples + frames * static_cast<size_t>(mConfig.channels));
    size_t done = 0;
    status_t result = OK;
    while (result == OK && mPending.size() - done >= unit) {
        result = mEncoder->encode(mPending.data() + done, unit, [this](const uint8_t* data, size_t size) { return put(data, size); });
        done += unit;
    }
    mPending.erase(mPending.begin(), mPending.begin() + static_cast<ptrdiff_t>(done));
    return result;
}

status_t RecorderWriter::stop() {
    if (mStopped) return INVALID_OPERATION;
    status_t result = OK;
    if ((mConfig.sound && mFrames == 0) || (mConfig.video.width && mPictures == 0)) {
        result = ERROR_END_OF_STREAM;  // MPEG4Writer: stop() called and track is not started
    } else if (mConfig.sound) {
        const auto sink = [this](const uint8_t* data, size_t size) { return put(data, size); };
        if (!mPending.empty()) result = mEncoder->encode(mPending.data(), mPending.size(), sink);
        if (result == OK) result = mEncoder->finish(sink);
    }
    {
        std::lock_guard<std::mutex> guard(mLock);
        mStopped = true;
    }
    if (mMuxer != nullptr) {
        const status_t stopped = mBegun ? mMuxer->stop() : static_cast<status_t>(OK);
        if (result == OK) result = stopped;
        mMuxer.clear();
    }
    if (mFd >= 0) {
        if (close(mFd) != 0 && result == OK) result = ERROR_IO;
        mFd = -1;
    }
    return result;
}

int64_t RecorderWriter::bytes() const {
    std::lock_guard<std::mutex> guard(mLock);
    return mBytes;
}
int64_t RecorderWriter::pictures() const {
    std::lock_guard<std::mutex> guard(mLock);
    return mPictures;
}
int64_t RecorderWriter::indexBytes() const {
    std::lock_guard<std::mutex> guard(mLock);
    return mConfig.video.width ? (mUnits + mPictures) * 16 : 0;
}
int64_t RecorderWriter::durationUs() const {
    std::lock_guard<std::mutex> guard(mLock);
    const int64_t shown = mPictures ? mLastPicture - mFirstPicture + std::llround(1e6 / mConfig.video.fps) : 0;
    return std::max(mConfig.sound ? soundUs() : 0, shown);
}

}  // namespace android
