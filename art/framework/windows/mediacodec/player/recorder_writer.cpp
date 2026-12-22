// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// See recorder_writer.h. The encoder's settings are C2SoftAacEnc.cpp's; the
// bit rate it does not support is adjusted by the encoder, as there.
#include "recorder_writer.h"

#include <aacenc_lib.h>
#include <media/stagefright/MediaCodec.h>
#include <media/stagefright/MediaMuxer.h>
#include <media/stagefright/foundation/ABuffer.h>
#include <media/stagefright/foundation/AMessage.h>
#include <unistd.h>
#include <algorithm>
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
    if (!mStopped && mFrames > 0) stop();
    mMuxer.clear();
    if (mEncoder) aacEncClose(&mEncoder);
    if (mFd >= 0) close(mFd);
}

status_t RecorderWriter::open(int fd) {
    if (aacEncOpen(&mEncoder, 0, static_cast<UINT>(mConfig.channels)) != AACENC_OK) return NO_INIT;
    const auto set = [this](AACENC_PARAM what, int value) { return aacEncoder_SetParam(mEncoder, what, static_cast<UINT>(value)) == AACENC_OK; };
    if (!set(AACENC_AOT, mConfig.profile) || !set(AACENC_SAMPLERATE, mConfig.rate) || !set(AACENC_BITRATE, mConfig.bitrate) ||
        !set(AACENC_CHANNELMODE, mConfig.channels == 1 ? MODE_1 : MODE_2) ||
        !set(AACENC_TRANSMUX, mConfig.file == ADTS ? TT_MP4_ADTS : TT_MP4_RAW) ||
        aacEncEncode(mEncoder, nullptr, nullptr, nullptr, nullptr) != AACENC_OK) {
        return BAD_VALUE;
    }
    AACENC_InfoStruct info{};
    if (aacEncInfo(mEncoder, &info) != AACENC_OK) return UNKNOWN_ERROR;
    mFrameLength = info.frameLength;
    mOut.resize(std::max<size_t>(info.maxOutBufBytes, 8192));
    if (mConfig.file == ADTS) {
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
    sp<AMessage> format = new AMessage;
    format->setString("mime", "audio/mp4a-latm");
    format->setInt32("channel-count", mConfig.channels);
    format->setInt32("sample-rate", mConfig.rate);
    format->setInt32("bitrate", static_cast<int32_t>(aacEncoder_GetParam(mEncoder, AACENC_BITRATE)));
    format->setInt32("max-input-size", static_cast<int32_t>(mOut.size()));
    sp<ABuffer> csd = new ABuffer(info.confSize);
    std::memcpy(csd->data(), info.confBuf, info.confSize);
    format->setBuffer("csd-0", csd);
    mTrack = mMuxer->addTrack(format);
    if (mTrack < 0) return static_cast<status_t>(mTrack);
    if (mConfig.latitudex10000 != -3600000 && mConfig.longitudex10000 != -3600000) {
        mMuxer->setLocation(mConfig.latitudex10000, mConfig.longitudex10000);
    }
    return mMuxer->start();
}

status_t RecorderWriter::put(const uint8_t* data, size_t size) {
    mBytes += static_cast<int64_t>(size);
    if (mConfig.file == ADTS) {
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
    return mMuxer->writeSampleData(buffer, static_cast<size_t>(mTrack), mEncoded * 1000000 / mConfig.rate, MediaCodec::BUFFER_FLAG_SYNCFRAME);
}

status_t RecorderWriter::encode(const int16_t* samples, int count) {
    AACENC_InArgs in{};
    in.numInSamples = count;
    for (;;) {
        void* inBuffer = const_cast<int16_t*>(samples);
        void* outBuffer = mOut.data();
        INT inId = IN_AUDIO_DATA, inSize = std::max(in.numInSamples, 0) * 2, inElement = 2;
        INT outId = OUT_BITSTREAM_DATA, outSize = static_cast<INT>(mOut.size()), outElement = 1;
        AACENC_BufDesc input{1, &inBuffer, &inId, &inSize, &inElement};
        AACENC_BufDesc output{1, &outBuffer, &outId, &outSize, &outElement};
        AACENC_OutArgs out{};
        const AACENC_ERROR error = aacEncEncode(mEncoder, &input, &output, &in, &out);
        if (error == AACENC_ENCODE_EOF) return OK;
        if (error != AACENC_OK) return UNKNOWN_ERROR;
        if (out.numOutBytes > 0) {
            const status_t written = put(mOut.data(), static_cast<size_t>(out.numOutBytes));
            if (written != OK) return written;
            mEncoded += static_cast<int64_t>(mFrameLength);
        }
        if (in.numInSamples < 0) continue;  // until the encoder's end of file
        samples += out.numInSamples;
        in.numInSamples -= out.numInSamples;
        if (in.numInSamples <= 0) return OK;
        if (out.numInSamples == 0 && out.numOutBytes == 0) return UNKNOWN_ERROR;
    }
}

status_t RecorderWriter::write(const int16_t* samples, size_t frames) {
    if (mStopped) return INVALID_OPERATION;
    mFrames += static_cast<int64_t>(frames);
    // Whole encoder frames: one access unit each.
    const size_t unit = mFrameLength * static_cast<size_t>(mConfig.channels);
    mPending.insert(mPending.end(), samples, samples + frames * static_cast<size_t>(mConfig.channels));
    size_t done = 0;
    status_t result = OK;
    while (result == OK && mPending.size() - done >= unit) {
        result = encode(mPending.data() + done, static_cast<int>(unit));
        done += unit;
    }
    mPending.erase(mPending.begin(), mPending.begin() + static_cast<ptrdiff_t>(done));
    return result;
}

status_t RecorderWriter::stop() {
    if (mStopped) return INVALID_OPERATION;
    mStopped = true;
    status_t result = OK;
    if (mFrames == 0) {
        result = ERROR_END_OF_STREAM;  // MPEG4Writer: stop() called and track is not started
    } else {
        if (!mPending.empty()) result = encode(mPending.data(), static_cast<int>(mPending.size()));
        if (result == OK) result = encode(nullptr, -1);
    }
    if (mMuxer != nullptr) {
        const status_t stopped = mMuxer->stop();
        if (result == OK) result = stopped;
        mMuxer.clear();
    }
    if (mFd >= 0) {
        if (close(mFd) != 0 && result == OK) result = ERROR_IO;
        mFd = -1;
    }
    return result;
}

}  // namespace android
