// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// See host_encoder.h.
#include "encoder/host_encoder.h"
#include <media/hardware/VideoAPI.h>
#include <media/stagefright/MediaCodec.h>
#include <media/stagefright/MediaCodecConstants.h>
#include <media/stagefright/foundation/AString.h>
#include <media/stagefright/foundation/MediaDefs.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include "aac_encoder.h"
#include "encoder/encoder_thread.h"
#include "encoder/video_input.h"

namespace android {
namespace {

constexpr HostEncoderInfo kAac{"c2.android.aac.encoder", "OMX.google.aac.encoder", "audio/mp4a-latm", false, 8};
constexpr HostEncoderInfo kAvc{"c2.androdos.avc.encoder", "", "video/avc", true, 256};
constexpr int kMostBitrate = 50000000;

// A number the client gave as an int or as a float.
bool number(const sp<AMessage>& format, const char* key, double* value) {
    int32_t whole = 0;
    float real = 0;
    int64_t large = 0;
    if (format->findInt32(key, &whole)) *value = whole;
    else if (format->findFloat(key, &real)) *value = real;
    else if (format->findInt64(key, &large)) *value = static_cast<double>(large);
    else return false;
    return true;
}
status_t refused(const char* codec, const char* what, status_t result = BAD_VALUE) {
    std::fprintf(stderr, "ANDRODOS_MEDIA_ENCODER refused=%s codec=%s\n", what, codec);
    std::fflush(stderr);
    return result;
}

class AvcEncoder final : public HostEncoder, private VideoEncoderThread::Sink {
public:
    ~AvcEncoder() override { release(); }

    status_t configure(const sp<AMessage>& format, Setup* setup) override {
        mThread.reset();
        mInput.clear();
        mConfig = {};
        mOptions = {};
        int32_t width = 0, height = 0, value = 0;
        double rate = 0;
        if (!format->findInt32(KEY_WIDTH, &width) || !format->findInt32(KEY_HEIGHT, &height)) return refused(kAvc.name, "no-size");
        if (width < kEncoderLeastSide || height < kEncoderLeastSide || width > kEncoderMostSide || height > kEncoderMostSide || width % 2 || height % 2)
            return refused(kAvc.name, "size");
        mConfig.width = width;
        mConfig.height = height;
        int32_t mode = BITRATE_MODE_VBR;
        format->findInt32(KEY_BITRATE_MODE, &mode);
        if (mode != BITRATE_MODE_VBR && mode != BITRATE_MODE_CBR) return refused(kAvc.name, "bitrate-mode");
        mConfig.constantBitrate = mode == BITRATE_MODE_CBR;
        if (!format->findInt32(KEY_BIT_RATE, &value) || value <= 0) return refused(kAvc.name, "no-bitrate");
        mConfig.bitrate = std::min(value, kMostBitrate);
        if (number(format, KEY_FRAME_RATE, &rate) && rate > 0) mConfig.fps = std::clamp(rate, 1.0, 120.0);
        if (number(format, KEY_I_FRAME_INTERVAL, &rate)) mConfig.keySeconds = rate;
        if (format->findInt32(KEY_PROFILE, &value)) {
            switch (value) {
                case AVCProfileBaseline: case AVCProfileConstrainedBaseline: mConfig.profile = 66; break;
                case AVCProfileMain: mConfig.profile = 77; break;
                case AVCProfileHigh: case AVCProfileConstrainedHigh: mConfig.profile = 100; break;
                default: return refused(kAvc.name, "profile");
            }
        }
        mColor = COLOR_FormatYUV420Flexible;
        format->findInt32(KEY_COLOR_FORMAT, &mColor);
        const bool planar = mColor == COLOR_FormatYUV420Planar || mColor == COLOR_FormatYUV420PackedPlanar;
        if (!planar && mColor != COLOR_FormatSurface && mColor != COLOR_FormatYUV420Flexible && mColor != COLOR_FormatYUV420SemiPlanar &&
            mColor != COLOR_FormatYUV420PackedSemiPlanar)
            return refused(kAvc.name, "color-format");
        // The matrix the client names, else the usual one of the size.
        mConfig.bt709 = width > 720 || height > 720 || width * height > 720 * 576;
        if (format->findInt32(KEY_COLOR_STANDARD, &value)) mConfig.bt709 = value == COLOR_STANDARD_BT709;
        mPrepend = format->findInt32(KEY_PREPEND_HEADER_TO_SYNC_FRAMES, &value) && value;
        if (number(format, KEY_CAPTURE_RATE, &rate) && rate > 0) mOptions.captureFps = rate;
        if (number(format, KEY_MAX_FPS_TO_ENCODER, &rate) && rate > 0) mOptions.mostFps = rate;
        if (number(format, KEY_REPEAT_PREVIOUS_FRAME_AFTER, &rate) && rate > 0) mOptions.repeatAfterUs = std::llround(rate);
        mSuspended = format->findInt32(KEY_CREATE_INPUT_SURFACE_SUSPENDED, &value) && value;

        sp<AMessage> in = format->dup();
        in->setString(KEY_MIME, "video/raw");
        in->setInt32(KEY_WIDTH, width);
        in->setInt32(KEY_HEIGHT, height);
        in->setInt32(KEY_STRIDE, width);
        in->setInt32(KEY_SLICE_HEIGHT, height);
        in->setInt32(KEY_COLOR_FORMAT, mColor);
        in->setRect("crop", 0, 0, width - 1, height - 1);
        MediaImage2 image{};
        image.mType = MediaImage2::MEDIA_IMAGE_TYPE_YUV;
        image.mNumPlanes = 3;
        image.mWidth = static_cast<uint32_t>(width);
        image.mHeight = static_cast<uint32_t>(height);
        image.mBitDepth = image.mBitDepthAllocated = 8;
        const uint32_t luma = static_cast<uint32_t>(width) * static_cast<uint32_t>(height);
        mStep = planar ? 1 : 2;
        mChromaStride = planar ? width / 2 : width;
        mU = luma;
        mV = planar ? luma + luma / 4 : luma + 1;
        image.mPlane[0] = {0, 1, width, 1, 1};
        image.mPlane[1] = {static_cast<uint32_t>(mU), mStep, mChromaStride, 2, 2};
        image.mPlane[2] = {static_cast<uint32_t>(mV), mStep, mChromaStride, 2, 2};
        setup->inputFormat = in;
        setup->inputSize = mColor == COLOR_FormatSurface ? 1 : luma * 3 / 2;
        if (mColor != COLOR_FormatSurface) setup->image = ABuffer::CreateAsCopy(&image, sizeof(image));
        setup->outputFormat = mOutput = outputFormat();
        // The encoder is made now: a configuration it does not take is the app's to know here.
        mThread = std::make_unique<VideoEncoderThread>(mConfig, mInput = VideoInput::WithoutSurface(), mOptions);
        if (mColor == COLOR_FormatSurface) return trial();
        std::string why;
        return mThread->open(&why) ? static_cast<status_t>(OK) : refused(kAvc.name, "encoder", UNKNOWN_ERROR);
    }

    status_t createInputSurface(sp<IGraphicBufferProducer>* producer) override {
        if (mColor != COLOR_FormatSurface || mSurface) return INVALID_OPERATION;
        sp<VideoInput> input = VideoInput::WithSurface(mConfig.width, mConfig.height);
        if (input == nullptr) return UNKNOWN_ERROR;
        const status_t result = use(input);
        if (result != OK) return result;
        mOwned = input;
        *producer = input;
        return OK;
    }
    status_t setInputSurface(const sp<IGraphicBufferProducer>& producer) override {
        if (mColor != COLOR_FormatSurface || mSurface) return INVALID_OPERATION;
        if (producer == nullptr || producer->hostQueue() == nullptr || producer->isHostQueue()) return BAD_VALUE;  // another encoder's input only
        return use(static_cast<VideoInput*>(producer.get()));
    }
    bool hasInputSurface() const override { return mColor == COLOR_FormatSurface; }

    status_t start(Client* client) override {
        if (mThread == nullptr || (mColor == COLOR_FormatSurface && !mSurface)) return refused(kAvc.name, "no-input-surface", INVALID_OPERATION);
        mClient = client;
        mInput->suspend(mSurface && mSuspended);
        mThread->start(this);
        return OK;
    }
    status_t queue(int slot, const uint8_t* data, size_t size, int64_t timeUs, uint32_t flags) override {
        if (mSurface) return INVALID_OPERATION;
        const size_t whole = static_cast<size_t>(mConfig.width) * mConfig.height * 3 / 2;
        if (size >= whole) {
            const VideoInput::Planes planes{data, data + mU, data + mV, mConfig.width, mChromaStride, mStep};
            if (!mInput->push(planes, timeUs * 1000, slot)) return UNKNOWN_ERROR;
        } else if (size) {
            return refused(kAvc.name, "input-size");
        }
        if (flags & MediaCodec::BUFFER_FLAG_EOS) mInput->end();
        if (!size) mClient->onEncoderConsumed(slot);
        return OK;
    }
    status_t signalEndOfInputStream() override {
        if (!mSurface) return INVALID_OPERATION;
        mInput->end();
        return OK;
    }
    status_t setParameters(const sp<AMessage>& parameters) override {
        int32_t value = 0;
        int64_t time = 0;
        if (mThread == nullptr) return INVALID_OPERATION;
        if (parameters->findInt32(PARAMETER_KEY_REQUEST_SYNC_FRAME, &value)) mThread->requestKey();
        if (parameters->findInt32(PARAMETER_KEY_VIDEO_BITRATE, &value) && value > 0) mThread->setBitrate(std::min(value, kMostBitrate));
        if (parameters->findInt32(PARAMETER_KEY_SUSPEND, &value) && mSurface) mInput->suspend(value != 0);
        if (parameters->findInt64(PARAMETER_KEY_OFFSET_TIME, &time)) mThread->setTimeOffset(time);
        return OK;
    }
    void flush() override {
        if (mThread) mThread->flush();
    }
    void stop() override {
        if (mThread) mThread->stop();
        mThread.reset();
        mSurface = false;
        mAnnounced = false;
    }
    void release() override {
        stop();
        if (mOwned != nullptr) mOwned->abandon();
        mOwned.clear();
        mInput.clear();
    }

private:
    // With a surface the input comes after configure: whether there is an
    // encoder for the format is asked with one that is closed again.
    status_t trial() {
        std::string why;
        const bool open = mThread->open(&why);
        mThread->stop();
        mThread.reset();
        mInput.clear();
        return open ? static_cast<status_t>(OK) : refused(kAvc.name, "encoder", UNKNOWN_ERROR);
    }
    status_t use(const sp<VideoInput>& input) {
        auto thread = std::make_unique<VideoEncoderThread>(mConfig, input, mOptions);
        std::string why;
        if (!thread->open(&why)) return refused(kAvc.name, "input-surface", UNKNOWN_ERROR);
        input->suspend(true);  // until start
        mInput = input;
        mThread = std::move(thread);
        mSurface = true;
        return OK;
    }
    sp<AMessage> outputFormat() const {
        sp<AMessage> format = new AMessage;
        format->setString(KEY_MIME, kAvc.mediaType);
        format->setInt32(KEY_WIDTH, mConfig.width);
        format->setInt32(KEY_HEIGHT, mConfig.height);
        format->setRect("crop", 0, 0, mConfig.width - 1, mConfig.height - 1);
        format->setInt32(KEY_BIT_RATE, mConfig.bitrate);
        format->setInt32("max-bitrate", mConfig.bitrate);
        format->setInt32(KEY_FRAME_RATE, static_cast<int32_t>(std::lround(mConfig.fps)));
        if (mOptions.captureFps > 0) format->setInt32(KEY_CAPTURE_RATE, static_cast<int32_t>(std::lround(mOptions.captureFps)));
        format->setInt32(KEY_COLOR_STANDARD, mConfig.bt709 ? COLOR_STANDARD_BT709 : COLOR_STANDARD_BT601_NTSC);
        format->setInt32(KEY_COLOR_RANGE, COLOR_RANGE_LIMITED);
        format->setInt32(KEY_COLOR_TRANSFER, COLOR_TRANSFER_SDR_VIDEO);
        return format;
    }

    // ---- VideoEncoderThread::Sink.
    void onParameterSets(const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) override {
        mHeader = sps;
        mHeader.insert(mHeader.end(), pps.begin(), pps.end());
        if (mAnnounced) return;  // the same after a flush
        mAnnounced = true;
        sp<AMessage> format = outputFormat();
        format->setBuffer("csd-0", ABuffer::CreateAsCopy(sps.data(), sps.size()));
        format->setBuffer("csd-1", ABuffer::CreateAsCopy(pps.data(), pps.size()));
        mClient->onEncoderFormat(format, mHeader);
    }
    void onPicture(EncodedPicture&& picture) override {
        if (mPrepend && picture.key) picture.bytes.insert(picture.bytes.begin(), mHeader.begin(), mHeader.end());
        mLastUs = picture.ptsUs;
        mClient->onEncoderOutput(picture.bytes.data(), picture.bytes.size(), picture.ptsUs, picture.key ? static_cast<uint32_t>(MediaCodec::BUFFER_FLAG_SYNCFRAME) : 0u);
    }
    void onConsumed(int slot) override { mClient->onEncoderConsumed(slot); }
    bool hasRoom() override { return mClient->encoderHasRoom(); }
    void onEnd(bool failed) override {
        if (failed) mClient->onEncoderError();
        else mClient->onEncoderOutput(nullptr, 0, mLastUs, MediaCodec::BUFFER_FLAG_EOS);
    }

    VideoEncoderConfig mConfig;
    VideoEncoderThread::Options mOptions;
    int32_t mColor = 0;
    int mStep = 2, mChromaStride = 0;
    size_t mU = 0, mV = 0;
    bool mPrepend = false, mSuspended = false, mSurface = false, mAnnounced = false;
    sp<AMessage> mOutput;
    sp<VideoInput> mInput, mOwned;
    std::unique_ptr<VideoEncoderThread> mThread;
    std::vector<uint8_t> mHeader;
    int64_t mLastUs = 0;
    Client* mClient = nullptr;
};

class AacCodec final : public HostEncoder {
public:
    status_t configure(const sp<AMessage>& format, Setup* setup) override {
        int32_t rate = 0, channels = 0, bitrate = 0, value = 0;
        if (!format->findInt32(KEY_SAMPLE_RATE, &rate) || !format->findInt32(KEY_CHANNEL_COUNT, &channels) || !format->findInt32(KEY_BIT_RATE, &bitrate))
            return refused(kAac.name, "no-format");
        static constexpr int kRates[] = {8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000};
        if (std::find(std::begin(kRates), std::end(kRates), rate) == std::end(kRates) || channels < 1 || channels > 2 || bitrate <= 0)
            return refused(kAac.name, "format");
        if (format->findInt32(KEY_PCM_ENCODING, &value) && value != kAudioEncodingPcm16bit) return refused(kAac.name, "pcm-encoding");
        int32_t profile = AACObjectLC;
        if (!format->findInt32(KEY_AAC_PROFILE, &profile)) format->findInt32(KEY_PROFILE, &profile);
        if (profile != AACObjectLC && profile != AACObjectHE && profile != AACObjectELD) return refused(kAac.name, "profile");
        if (format->findInt32(KEY_IS_ADTS, &value) && value) return refused(kAac.name, "adts");
        mConfig = {profile, rate, channels, bitrate, false};
        const status_t made = make();
        if (made != OK) return refused(kAac.name, "encoder", made);
        sp<AMessage> in = format->dup();
        in->setString(KEY_MIME, "audio/raw");
        in->setInt32(KEY_SAMPLE_RATE, rate);
        in->setInt32(KEY_CHANNEL_COUNT, channels);
        in->setInt32(KEY_PCM_ENCODING, kAudioEncodingPcm16bit);
        setup->inputFormat = in;
        setup->inputSize = static_cast<size_t>(1024 * 2 * 2 * channels);
        setup->outputFormat = outputFormat();
        return OK;
    }
    status_t start(Client* client) override {
        mClient = client;
        mAnnounced = false;
        return mEncoder != nullptr ? static_cast<status_t>(OK) : make();
    }
    // On the client's thread: the sound of one buffer is encoded in less than a millisecond.
    status_t queue(int slot, const uint8_t* data, size_t size, int64_t timeUs, uint32_t flags) override {
        if (!mAnnounced) {
            mAnnounced = true;
            mClient->onEncoderFormat(outputFormat(), mEncoder->specificConfig());
        }
        const size_t channels = static_cast<size_t>(mConfig.channels), count = size / 2 / channels * channels;
        const auto put = [this](const uint8_t* bytes, size_t length) {
            mClient->onEncoderOutput(bytes, length, time(mUnits * static_cast<int64_t>(mEncoder->frameLength())), 0);
            ++mUnits;
            return static_cast<status_t>(OK);
        };
        status_t result = OK;
        if (count) {
            // C2SoftAacEnc: a buffer that begins before the end of the last one follows it.
            const int64_t expected = mTimes.empty() ? INT64_MIN : time(mFrames);
            mTimes.push_back({mFrames, std::max(timeUs, expected)});
            std::vector<int16_t> samples(count);
            std::memcpy(samples.data(), data, count * 2);
            mFrames += static_cast<int64_t>(count / channels);
            result = mEncoder->encode(samples.data(), count, put);
        }
        if (result == OK && (flags & MediaCodec::BUFFER_FLAG_EOS)) {
            if (mFrames) result = mEncoder->finish(put);
            if (result == OK) mClient->onEncoderOutput(nullptr, 0, mFrames ? time(mFrames) : timeUs, MediaCodec::BUFFER_FLAG_EOS);
        }
        mClient->onEncoderConsumed(slot);
        if (result != OK) mClient->onEncoderError();
        return result;
    }
    void flush() override { make(); }
    void stop() override { mEncoder.reset(); }
    void release() override { mEncoder.reset(); }

private:
    struct Time { int64_t frame, us; };
    status_t make() {
        status_t error = OK;
        mEncoder = AacEncoder::Create(mConfig, &error);
        mTimes.clear();
        mFrames = mUnits = 0;
        return error;
    }
    // Of a frame of sound, by the buffer it came in.
    int64_t time(int64_t frame) {
        while (mTimes.size() > 1 && mTimes[1].frame <= frame) mTimes.pop_front();
        return mTimes.empty() ? 0 : mTimes.front().us + (frame - mTimes.front().frame) * 1000000 / mConfig.rate;
    }
    sp<AMessage> outputFormat() const {
        sp<AMessage> format = new AMessage;
        format->setString(KEY_MIME, kAac.mediaType);
        format->setInt32(KEY_SAMPLE_RATE, mConfig.rate);
        format->setInt32(KEY_CHANNEL_COUNT, mConfig.channels);
        format->setInt32(KEY_BIT_RATE, mEncoder->bitrate());
        format->setInt32("max-bitrate", mEncoder->bitrate());
        format->setInt32(KEY_AAC_PROFILE, mConfig.profile);
        const std::vector<uint8_t>& specific = mEncoder->specificConfig();
        format->setBuffer("csd-0", ABuffer::CreateAsCopy(specific.data(), specific.size()));
        return format;
    }
    AacEncoder::Config mConfig;
    std::unique_ptr<AacEncoder> mEncoder;
    std::deque<Time> mTimes;
    int64_t mFrames = 0, mUnits = 0;
    bool mAnnounced = false;
    Client* mClient = nullptr;
};

}  // namespace

std::vector<HostEncoderInfo> HostEncoders() {
    std::vector<HostEncoderInfo> list{kAac};
    if (VideoEncoder::Available()) list.push_back(kAvc);
    return list;
}

std::unique_ptr<HostEncoder> CreateHostEncoder(const char* name) {
    if (!std::strcmp(name, kAac.name) || !std::strcmp(name, kAac.alias)) return std::make_unique<AacCodec>();
    if (!std::strcmp(name, kAvc.name) && VideoEncoder::Available()) return std::make_unique<AvcEncoder>();
    return nullptr;
}

sp<IGraphicBufferProducer> CreatePersistentEncoderInput() {
    // An encoder gives it its size.
    return VideoEncoder::Available() ? sp<IGraphicBufferProducer>(VideoInput::WithSurface(1, 1)) : nullptr;
}

}  // namespace android
