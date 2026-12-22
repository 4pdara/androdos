// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The media.player service's recorder in the app's process
// (art/framework/MEDIA-HOST.md, "The microphone"). On Android,
// android.media.MediaRecorder's JNI drives libmedia's MediaRecorder client
// (mediarecorder.cpp), which asks mediaserver for an IMediaRecorder
// (MediaRecorderClient over StagefrightRecorder). Here the original client
// runs over this one, which plays both roles for sound: the host AudioRecord
// (audio_record.cpp), the AAC encoder and the MP4, 3GP or ADTS file
// (player/recorder_writer.cpp). The setters' checks and defaults are
// StagefrightRecorder's.
//
// Not offered, and refused as a device without them does: pictures (no video
// encoder), AMR and Opus (no encoder is built), WebM, Ogg, RTP and MPEG-2 TS
// files, and a next output file. AudioEncoder.DEFAULT is AAC here (AMR-NB on
// Android).
#include <media/AudioRecord.h>
#include <media/IMediaPlayerService.h>
#include <media/IMediaRecorder.h>
#include <media/IMediaRecorderClient.h>
#include <media/mediarecorder.h>
#include <gui/IGraphicBufferProducer.h>
#include <jni.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "recorder_writer.h"

extern "C" JavaVM* AndroDosMediaJavaVm();
extern "C" int AndroDosMediaGuestDup(int fd);
bool AndroDosMicrophoneAllowed();  // audio_runtime.cpp

namespace android {

// Calls are direct here, no transaction ever arrives (player_service.cpp).
status_t BnMediaRecorder::onTransact(uint32_t, const Parcel&, Parcel*, uint32_t) { return UNKNOWN_TRANSACTION; }
status_t BnMediaRecorderClient::onTransact(uint32_t, const Parcel&, Parcel*, uint32_t) { return UNKNOWN_TRANSACTION; }

namespace {

class Recorder : public BnMediaRecorder {
public:
    explicit Recorder(const content::AttributionSourceState& client) : mClient(client) {}
    ~Recorder() override { finish(); }

    // ---- What there is no source or encoder for.
    status_t setCamera(const sp<hardware::ICamera>&, const sp<ICameraRecordingProxy>&) override { return INVALID_OPERATION; }
    status_t setPreviewSurface(const sp<IGraphicBufferProducer>&) override { return OK; }  // shown by a camera only
    status_t setVideoSource(int) override { return INVALID_OPERATION; }
    status_t setVideoEncoder(int) override { return INVALID_OPERATION; }
    status_t setVideoSize(int, int) override { return INVALID_OPERATION; }
    status_t setVideoFrameRate(int) override { return INVALID_OPERATION; }
    status_t setInputSurface(const sp<PersistentSurface>&) override { return INVALID_OPERATION; }
    sp<IGraphicBufferProducer> querySurfaceMediaSource() override { return nullptr; }
    status_t setNextOutputFile(int) override { return INVALID_OPERATION; }
    status_t getMetrics(Parcel*) override { return INVALID_OPERATION; }
    status_t getRtpDataUsage(uint64_t* bytes) override { *bytes = 0; return INVALID_OPERATION; }

    // ---- The settings.
    status_t setAudioSource(int source) override {
        if (source < AUDIO_SOURCE_DEFAULT || source >= AUDIO_SOURCE_CNT) return BAD_VALUE;
        // MediaRecorderClient's recordingAllowed; asks the user for an app of API 22 or older.
        if (!AndroDosMicrophoneAllowed()) return PERMISSION_DENIED;
        std::lock_guard<std::mutex> guard(mLock);
        mSource = source == AUDIO_SOURCE_DEFAULT ? AUDIO_SOURCE_MIC : static_cast<audio_source_t>(source);
        mPrivate = mSource == AUDIO_SOURCE_VOICE_COMMUNICATION || mSource == AUDIO_SOURCE_CAMCORDER;
        return OK;
    }
    // One app records at a time here: no other could be silenced.
    status_t setPrivacySensitive(bool sensitive) override {
        std::lock_guard<std::mutex> guard(mLock);
        if (mSource == AUDIO_SOURCE_INVALID) return INVALID_OPERATION;
        mPrivate = sensitive;
        return OK;
    }
    status_t isPrivacySensitive(bool* sensitive) const override {
        std::lock_guard<std::mutex> guard(mLock);
        *sensitive = mPrivate;
        return mSource == AUDIO_SOURCE_INVALID ? INVALID_OPERATION : OK;
    }
    status_t setOutputFormat(int format) override {
        if (format < OUTPUT_FORMAT_DEFAULT || format >= OUTPUT_FORMAT_LIST_END) return BAD_VALUE;
        std::lock_guard<std::mutex> guard(mLock);
        mFormat = format == OUTPUT_FORMAT_DEFAULT ? static_cast<int>(OUTPUT_FORMAT_THREE_GPP) : format;
        return OK;
    }
    status_t setAudioEncoder(int encoder) override {
        if (encoder < AUDIO_ENCODER_DEFAULT || encoder >= AUDIO_ENCODER_LIST_END) return BAD_VALUE;
        std::lock_guard<std::mutex> guard(mLock);
        mEncoder = encoder == AUDIO_ENCODER_DEFAULT ? static_cast<int>(AUDIO_ENCODER_AAC) : encoder;
        return OK;
    }
    status_t setOutputFile(int fd) override {
        // The app's descriptor (libcore's) as one of this C library; the app may close its own.
        const int own = fd < 0 ? -1 : AndroDosMediaGuestDup(fd);
        if (own < 0) return -EBADF;
        std::lock_guard<std::mutex> guard(mLock);
        // start with a clean, empty file
        if (ftruncate(own, 0) != 0) { /* a pipe has no length */ }
        if (mFd >= 0) ::close(mFd);
        mFd = own;
        return OK;
    }
    status_t setParameters(const String8& params) override {
        std::lock_guard<std::mutex> guard(mLock);
        const std::string text(params.c_str());
        for (size_t at = 0;;) {
            const size_t equal = text.find('=', at);
            if (equal == std::string::npos) return BAD_VALUE;
            const size_t end = text.find(';', equal);
            const std::string key = trimmed(text.substr(at, equal - at));
            const std::string value = trimmed(text.substr(equal + 1, end == std::string::npos ? end : end - equal - 1));
            if (key.empty() || setParameter(key, value) != OK) return BAD_VALUE;
            if (end == std::string::npos) return OK;
            at = end + 1;
        }
    }
    status_t setListener(const sp<IMediaRecorderClient>& listener) override {
        std::lock_guard<std::mutex> guard(mLock);
        mListener = listener;
        return OK;
    }
    status_t setClientName(const String16&) override { return OK; }

    // ---- The recording.
    status_t init() override { return OK; }
    status_t prepare() override {
        std::lock_guard<std::mutex> guard(mLock);
        return prepare_l();
    }
    status_t start() override {
        std::lock_guard<std::mutex> guard(mLock);
        if (mThread.joinable()) return INVALID_OPERATION;
        if (mWriter == nullptr) {
            const status_t prepared = prepare_l();
            if (prepared != OK) return prepared;
        }
        sp<AudioRecord> record = new AudioRecord(mClient);
        const audio_channel_mask_t mask = audio_channel_in_mask_from_count(static_cast<uint32_t>(mChannels));
        size_t minimum = 0;
        status_t result = AudioRecord::getMinFrameCount(&minimum, static_cast<uint32_t>(mRate), AUDIO_FORMAT_PCM_16_BIT, mask);
        audio_attributes_t attributes = AUDIO_ATTRIBUTES_INITIALIZER;
        attributes.source = mSource;
        // Half a second: the encoder and the disk may be late.
        if (result == OK) {
            result = record->set(mSource, static_cast<uint32_t>(mRate), AUDIO_FORMAT_PCM_16_BIT, mask, std::max(minimum, static_cast<size_t>(mRate) / 2),
                                 nullptr, 0, false, AUDIO_SESSION_ALLOCATE, AudioRecord::TRANSFER_SYNC, AUDIO_INPUT_FLAG_NONE, ~0u, -1, &attributes, mDevice);
        }
        if (result == OK) result = record->start();
        if (result != OK) return UNKNOWN_ERROR;
        mRecord = record;
        mPaused = mStop = mParked = false;
        mMeasuring = false;
        mPeak = 0;
        mThread = std::thread([this] { run(); });
        std::fprintf(stderr, "ANDRODOS_MEDIA_RECORDER start format=%d encoder=%d rate=%d channels=%d bitrate=%d\n", mFormat, mEncoder, mRate, mChannels, mBitRate);
        std::fflush(stderr);
        return OK;
    }
    status_t pause() override {
        std::unique_lock<std::mutex> guard(mLock);
        if (!mThread.joinable()) return INVALID_OPERATION;
        if (mPaused) return OK;
        mPaused = true;
        mRecord->stop();  // the microphone is closed while the recording is paused
        mChanged.wait(guard, [this] { return mParked || mDone; });
        return OK;
    }
    status_t resume() override {
        std::lock_guard<std::mutex> guard(mLock);
        if (!mThread.joinable()) return INVALID_OPERATION;
        if (!mPaused) return OK;
        if (!mDone && mRecord->start() != OK) return UNKNOWN_ERROR;
        mPaused = false;
        mChanged.notify_all();
        return OK;
    }
    status_t stop() override { return finish(); }
    status_t close() override { finish(); return OK; }
    status_t reset() override {
        finish();
        std::lock_guard<std::mutex> guard(mLock);
        mSource = AUDIO_SOURCE_INVALID;
        mFormat = OUTPUT_FORMAT_THREE_GPP;
        mEncoder = AUDIO_ENCODER_AMR_NB;
        mRate = 8000;
        mChannels = 1;
        mBitRate = 12200;
        mMaxDurationUs = mMaxBytes = 0;
        mLatitude = mLongitude = -3600000;
        return OK;
    }
    status_t release() override { finish(); return OK; }
    status_t getMaxAmplitude(int* max) override {
        if (!max) return BAD_VALUE;
        std::lock_guard<std::mutex> guard(mPeakLock);
        // AudioSource starts to measure when it is asked for the first time.
        *max = mMeasuring ? mPeak : 0;
        mMeasuring = true;
        mPeak = 0;
        return OK;
    }

    // ---- The device.
    status_t setInputDevice(audio_port_handle_t device) override {
        std::lock_guard<std::mutex> guard(mLock);
        const status_t result = mRecord != nullptr ? mRecord->setInputDevice(device) : static_cast<status_t>(OK);
        if (result == OK) mDevice = device;
        return result;
    }
    status_t getRoutedDeviceIds(DeviceIdVector& devices) override {
        std::lock_guard<std::mutex> guard(mLock);
        devices = mRecord != nullptr ? mRecord->getRoutedDeviceIds() : DeviceIdVector();
        return OK;
    }
    status_t enableAudioDeviceCallback(bool) override { return OK; }  // the routing never changes
    status_t getActiveMicrophones(std::vector<media::MicrophoneInfoFw>*) override { return INVALID_OPERATION; }
    status_t setPreferredMicrophoneDirection(audio_microphone_direction_t) override { return INVALID_OPERATION; }
    status_t setPreferredMicrophoneFieldDimension(float) override { return INVALID_OPERATION; }
    status_t getPortId(audio_port_handle_t* port) override {
        std::lock_guard<std::mutex> guard(mLock);
        *port = mRecord != nullptr ? mRecord->getPortId() : AUDIO_PORT_HANDLE_NONE;
        return mRecord != nullptr ? OK : NO_INIT;
    }

private:
    static std::string trimmed(const std::string& s) {
        size_t from = 0, to = s.size();
        while (from < to && std::isspace(static_cast<unsigned char>(s[from]))) ++from;
        while (to > from && std::isspace(static_cast<unsigned char>(s[to - 1]))) --to;
        return s.substr(from, to - from);
    }
    status_t setParameter(const std::string& key, const std::string& value) {
        char* end = nullptr;
        errno = 0;
        const long long number = std::strtoll(value.c_str(), &end, 10);
        const bool whole = !value.empty() && *end == '\0' && errno == 0;
        const bool small = whole && number >= 0 && number <= 0x7FFFFFFF;
        if (key == "max-duration") {
            if (!small && !(whole && number < 0)) return BAD_VALUE;
            if (number > 0 && number <= 100) return BAD_VALUE;
            mMaxDurationUs = std::max(0LL, number) * 1000;
            return OK;
        }
        if (key == "max-filesize") {
            if (!whole || (number > 0 && number <= 1024)) return BAD_VALUE;
            mMaxBytes = std::max(0LL, number);
            return OK;
        }
        if (key == "audio-param-sampling-rate") return small && number > 0 ? (mRate = static_cast<int>(number), OK) : BAD_VALUE;
        if (key == "audio-param-number-of-channels") return small && number >= 1 && number <= 2 ? (mChannels = static_cast<int>(number), OK) : BAD_VALUE;
        if (key == "audio-param-encoding-bitrate") return small && number > 0 ? (mBitRate = static_cast<int>(number), OK) : BAD_VALUE;
        if (key == "param-geotag-latitude") return whole ? (mLatitude = static_cast<int>(number), OK) : BAD_VALUE;
        if (key == "param-geotag-longitude") return whole ? (mLongitude = static_cast<int>(number), OK) : BAD_VALUE;
        // Settings of the file's bookkeeping and of video, which change nothing here.
        static const char* const kKnown[] = {"interleave-duration-us", "param-movie-time-scale", "param-use-64bit-offset", "param-track-time-status",
                                             "audio-param-time-scale", "video-param-time-scale", "video-param-rotation-angle-degrees",
                                             "video-param-encoding-bitrate", "video-param-bitrate-mode", "video-param-i-frames-interval",
                                             "video-param-encoder-profile", "video-param-encoder-level", "video-param-camera-id",
                                             "time-lapse-enable", "time-lapse-fps", "log-session-id"};
        for (const char* known : kKnown)
            if (key == known) return OK;
        return BAD_VALUE;
    }

    // Opens the encoder and the file (under mLock).
    status_t prepare_l() {
        if (mWriter != nullptr) return OK;
        if (mFd < 0 || mSource == AUDIO_SOURCE_INVALID) return INVALID_OPERATION;
        RecorderWriter::Config config;
        switch (mFormat) {
            case OUTPUT_FORMAT_THREE_GPP: config.file = RecorderWriter::THREE_GPP; break;
            case OUTPUT_FORMAT_MPEG_4: config.file = RecorderWriter::MPEG_4; break;
            case OUTPUT_FORMAT_AAC_ADTS: config.file = RecorderWriter::ADTS; break;
            default: return refused("format");
        }
        switch (mEncoder) {
            case AUDIO_ENCODER_AAC: config.profile = RecorderWriter::LC; break;
            case AUDIO_ENCODER_HE_AAC: config.profile = RecorderWriter::HE; break;
            case AUDIO_ENCODER_AAC_ELD:
                if (config.file == RecorderWriter::ADTS) return refused("format");  // ADTS has no such profile
                config.profile = RecorderWriter::ELD;
                break;
            default: return refused("encoder");
        }
        // As StagefrightRecorder clips them to the device's media profiles.
        mRate = std::clamp(mRate, 8000, 48000);
        mBitRate = std::clamp(mBitRate, 8000, 320000);
        config.rate = mRate;
        config.channels = mChannels;
        config.bitrate = mBitRate;
        config.latitudex10000 = mLatitude;
        config.longitudex10000 = mLongitude;
        mWriter = RecorderWriter::Create(mFd, config);
        return mWriter != nullptr ? static_cast<status_t>(OK) : refused("configuration");
    }
    status_t refused(const char* what) {
        std::fprintf(stderr, "ANDRODOS_MEDIA_RECORDER refused=%s format=%d encoder=%d rate=%d channels=%d\n", what, mFormat, mEncoder, mRate, mChannels);
        std::fflush(stderr);
        return BAD_VALUE;
    }

    // Ends the recording and the file; OK when there was none.
    status_t finish() {
        std::thread thread;
        {
            std::lock_guard<std::mutex> guard(mLock);
            mStop = true;
            if (mRecord != nullptr) mRecord->stop();
            thread.swap(mThread);
            mChanged.notify_all();
        }
        if (thread.joinable()) thread.join();
        std::lock_guard<std::mutex> guard(mLock);
        status_t result = OK;
        if (mRecord != nullptr) {
            result = mWriter != nullptr ? mWriter->stop() : static_cast<status_t>(UNKNOWN_ERROR);
            if (mError != OK) result = mError;
            std::fprintf(stderr, "ANDRODOS_MEDIA_RECORDER stop result=%d duration_ms=%lld bytes=%lld\n", result,
                         static_cast<long long>(mWriter != nullptr ? mWriter->durationUs() / 1000 : 0),
                         static_cast<long long>(mWriter != nullptr ? mWriter->bytes() : 0));
            std::fflush(stderr);
        }
        mWriter.reset();
        mRecord.clear();
        mError = OK;
        mDone = false;
        if (mFd >= 0) ::close(mFd);
        mFd = -1;
        return result;
    }

    // The recording's thread: from the microphone to the file.
    void run() {
        JavaVM* vm = AndroDosMediaJavaVm();
        JNIEnv* env = nullptr;
        JavaVMAttachArgs args{JNI_VERSION_1_4, const_cast<char*>("binder:media-recorder"), nullptr};
        const bool attached = vm && vm->AttachCurrentThreadAsDaemon(&env, &args) == JNI_OK;
        sp<AudioRecord> record;
        size_t channels, limitFrames;
        {
            std::lock_guard<std::mutex> guard(mLock);
            record = mRecord;
            channels = static_cast<size_t>(mChannels);
            limitFrames = mMaxDurationUs > 0 ? static_cast<size_t>(mMaxDurationUs * mRate / 1000000) : SIZE_MAX;
        }
        std::vector<int16_t> block(1024 * channels);
        size_t frames = 0;
        int event = 0, code = 0;
        while (!event) {
            const ssize_t bytes = record->read(block.data(), block.size() * sizeof(int16_t), true);
            size_t count = bytes > 0 ? static_cast<size_t>(bytes) / sizeof(int16_t) / channels : 0;
            if (count == 0) {
                // Stopped: what was recorded is read. The end, or a pause.
                std::unique_lock<std::mutex> guard(mLock);
                if (mStop) break;
                if (mPaused) {
                    mParked = true;
                    mChanged.notify_all();
                    mChanged.wait(guard, [this] { return mStop || !mPaused; });
                    mParked = false;
                    if (mStop) break;
                } else {
                    mChanged.wait_for(guard, std::chrono::milliseconds(5));
                }
                continue;
            }
            count = std::min(count, limitFrames - frames);
            measure(block.data(), count * channels);
            const status_t written = mWriter->write(block.data(), count);
            frames += count;
            if (written != OK) {
                event = MEDIA_RECORDER_EVENT_ERROR;
                code = MEDIA_RECORDER_ERROR_UNKNOWN;
                std::lock_guard<std::mutex> guard(mLock);
                mError = written;
            } else if (frames >= limitFrames) {
                event = MEDIA_RECORDER_EVENT_INFO;
                code = MEDIA_RECORDER_INFO_MAX_DURATION_REACHED;
            } else if (mMaxBytes > 0 && mWriter->bytes() + kFileOverhead >= mMaxBytes) {
                event = MEDIA_RECORDER_EVENT_INFO;
                code = MEDIA_RECORDER_INFO_MAX_FILESIZE_REACHED;
            }
        }
        if (event) {
            // The recording ends itself; the app hears of it and calls stop().
            record->stop();
            sp<IMediaRecorderClient> listener;
            {
                std::lock_guard<std::mutex> guard(mLock);
                mDone = true;
                listener = mListener;
            }
            mChanged.notify_all();
            std::fprintf(stderr, "ANDRODOS_MEDIA_RECORDER event=%d code=%d\n", event, code);
            std::fflush(stderr);
            if (listener != nullptr) listener->notify(event, code, 0);
        }
        record.clear();
        if (attached) vm->DetachCurrentThread();
    }
    void measure(const int16_t* samples, size_t count) {
        std::lock_guard<std::mutex> guard(mPeakLock);
        if (!mMeasuring) return;
        for (size_t i = 0; i < count; ++i) mPeak = std::max(mPeak, std::abs(static_cast<int>(samples[i])));
    }

    static constexpr int64_t kFileOverhead = 4096;  // the file's index, about

    const content::AttributionSourceState mClient;
    mutable std::mutex mLock;
    std::condition_variable mChanged;
    std::thread mThread;
    bool mPaused = false, mParked = false, mStop = false, mDone = false;
    status_t mError = OK;
    sp<AudioRecord> mRecord;
    std::unique_ptr<RecorderWriter> mWriter;  // while mThread runs, its alone
    sp<IMediaRecorderClient> mListener;
    std::mutex mPeakLock;
    bool mMeasuring = false;
    int mPeak = 0;

    audio_source_t mSource = AUDIO_SOURCE_INVALID;
    bool mPrivate = false;
    int mFormat = OUTPUT_FORMAT_THREE_GPP, mEncoder = AUDIO_ENCODER_AMR_NB;
    int mRate = 8000, mChannels = 1, mBitRate = 12200;
    int64_t mMaxDurationUs = 0, mMaxBytes = 0;
    int mLatitude = -3600000, mLongitude = -3600000;
    audio_port_handle_t mDevice = AUDIO_PORT_HANDLE_NONE;
    int mFd = -1;
};

}  // namespace

// player_service.cpp, HostMediaPlayerService::createMediaRecorder.
sp<IMediaRecorder> AndroDosCreateMediaRecorder(const content::AttributionSourceState& client) { return new Recorder(client); }

}  // namespace android
