// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The media.player service's recorder in the app's process
// (art/framework/MEDIA-HOST.md, "The microphone"). On Android,
// android.media.MediaRecorder's JNI drives libmedia's MediaRecorder client
// (mediarecorder.cpp), which asks mediaserver for an IMediaRecorder
// (MediaRecorderClient over StagefrightRecorder). Here the original client
// runs over this one, which plays both roles: the host AudioRecord
// (audio_record.cpp) and the AAC encoder for sound, the camera or a Surface
// (encoder/video_input.h) and Windows' H.264 encoder (encoder/encoder_thread.h)
// for pictures, and the MP4, 3GP or ADTS file (player/recorder_writer.cpp).
// The setters' checks and defaults are StagefrightRecorder's.
//
// Both are timed on one clock, CLOCK_MONOTONIC (Windows' performance counter):
// a camera's picture by when it came, a surface's by its producer, the sound by
// when the microphone gave its first frame. A pause is cut out of both.
//
// Not offered, and refused as a device without them does: other pictures than
// H.264 (and none at all when Windows has no encoder), AMR and Opus (no
// encoder is built), WebM, Ogg, RTP and MPEG-2 TS files, and a next output
// file. AudioEncoder.DEFAULT is AAC here (AMR-NB on Android), VideoEncoder.DEFAULT
// H.264.
#include <media/AudioRecord.h>
#include <media/IMediaPlayerService.h>
#include <media/IMediaRecorder.h>
#include <media/IMediaRecorderClient.h>
#include <media/mediarecorder.h>
#include <gui/IGraphicBufferProducer.h>
#include <media/stagefright/PersistentSurface.h>
#include <utils/Timers.h>
#include <camera/Camera.h>
#include <android_runtime/android_view_Surface.h>
#include <jni.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "encoder/encoder_thread.h"
#include "encoder/host_encoder.h"
#include "encoder/video_input.h"
#include "recorder_writer.h"

extern "C" JavaVM* AndroDosMediaJavaVm();
extern "C" int AndroDosMediaGuestDup(int fd);
bool AndroDosMicrophoneAllowed();  // audio_runtime.cpp
// camera_runtime.cpp
bool AndroDosCameraAllowed(JNIEnv* env);
int64_t AndroDosRecorderCamera(JNIEnv* env, int id, jobject preview);
void AndroDosRecorderCameraRelease(JNIEnv* env, int64_t token);
bool AndroDosCameraRecord(JNIEnv* env, int64_t token, jobject surface, int width, int height, int fps);

namespace android {

// Calls are direct here, no transaction ever arrives (player_service.cpp).
status_t BnMediaRecorder::onTransact(uint32_t, const Parcel&, Parcel*, uint32_t) { return UNKNOWN_TRANSACTION; }
status_t BnMediaRecorderClient::onTransact(uint32_t, const Parcel&, Parcel*, uint32_t) { return UNKNOWN_TRANSACTION; }

namespace {

// This thread in the VM.
class Attached {
public:
    Attached() : mVm(AndroDosMediaJavaVm()) {
        if (!mVm || mVm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_4) == JNI_OK) return;
        JavaVMAttachArgs args{JNI_VERSION_1_4, const_cast<char*>("binder:media-recorder"), nullptr};
        mAttached = mVm->AttachCurrentThreadAsDaemon(&env, &args) == JNI_OK;
        if (!mAttached) env = nullptr;
    }
    ~Attached() {
        if (mAttached) mVm->DetachCurrentThread();
    }
    Attached(const Attached&) = delete;
    Attached& operator=(const Attached&) = delete;
    JNIEnv* env = nullptr;

private:
    JavaVM* const mVm;
    bool mAttached = false;
};
int64_t now_ns() { return systemTime(SYSTEM_TIME_MONOTONIC); }

class Recorder : public BnMediaRecorder, private VideoEncoderThread::Sink {
public:
    explicit Recorder(const content::AttributionSourceState& client) : mClient(client) {}
    ~Recorder() override {
        finish();
        closeVideo();
    }

    // ---- The pictures.
    status_t setCamera(const sp<hardware::ICamera>& camera, const sp<ICameraRecordingProxy>&) override {
        std::lock_guard<std::mutex> guard(mLock);
        if (camera == nullptr) return BAD_VALUE;
        mCamera = camera->token;
        return OK;
    }
    // Shown by a camera of the recorder's own only: the app's has its preview.
    status_t setPreviewSurface(const sp<IGraphicBufferProducer>& surface) override {
        std::lock_guard<std::mutex> guard(mLock);
        mPreview = surface;
        return OK;
    }
    status_t setVideoSource(int source) override {
        if (source < VIDEO_SOURCE_DEFAULT || source >= VIDEO_SOURCE_LIST_END) return BAD_VALUE;
        if (!VideoEncoder::Available()) return refused("video");
        // MediaRecorderClient: a surface's pictures are whoever draws them's to answer for.
        if (source != VIDEO_SOURCE_SURFACE) {
            const Attached thread;
            if (!thread.env || !AndroDosCameraAllowed(thread.env)) return PERMISSION_DENIED;
        }
        std::lock_guard<std::mutex> guard(mLock);
        mVideoSource = source == VIDEO_SOURCE_DEFAULT ? static_cast<int>(VIDEO_SOURCE_CAMERA) : source;
        return OK;
    }
    status_t setVideoEncoder(int encoder) override {
        if (encoder < VIDEO_ENCODER_DEFAULT || encoder >= VIDEO_ENCODER_LIST_END) return BAD_VALUE;
        std::lock_guard<std::mutex> guard(mLock);
        mVideoEncoder = encoder == VIDEO_ENCODER_DEFAULT ? static_cast<int>(VIDEO_ENCODER_H264) : encoder;
        return OK;
    }
    status_t setVideoSize(int width, int height) override {
        if (width <= 0 || height <= 0) return BAD_VALUE;
        std::lock_guard<std::mutex> guard(mLock);
        mWidth = width;
        mHeight = height;
        return OK;
    }
    status_t setVideoFrameRate(int rate) override {
        if ((rate <= 0 && rate != -1) || rate > 120) return BAD_VALUE;
        std::lock_guard<std::mutex> guard(mLock);
        mFrameRate = rate;
        return OK;
    }
    status_t setInputSurface(const sp<PersistentSurface>& surface) override {
        std::lock_guard<std::mutex> guard(mLock);
        if (surface == nullptr || surface->getBufferProducer() == nullptr || surface->getBufferProducer()->hostQueue() == nullptr) return BAD_VALUE;
        mPersistent = static_cast<VideoInput*>(surface->getBufferProducer().get());
        return OK;
    }
    sp<IGraphicBufferProducer> querySurfaceMediaSource() override {
        std::lock_guard<std::mutex> guard(mLock);
        return mVideoSource == VIDEO_SOURCE_SURFACE && mPersistent == nullptr ? sp<IGraphicBufferProducer>(mInput) : nullptr;
    }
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
        std::lock_guard<std::mutex> guard(mListenerLock);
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
        if (mRecording) return INVALID_OPERATION;
        if (mWriter == nullptr) {
            const status_t prepared = prepare_l();
            if (prepared != OK) return prepared;
        }
        mPaused = mStop = mParked = mDone = mVideoOver = false;
        mShiftUs = 0;
        if (mSound) {
            const status_t started = startSound();
            if (started != OK) return started;
        }
        if (mVideo != nullptr) {
            const status_t started = startVideo();
            if (started != OK) {
                if (mRecord != nullptr) mRecord->stop();
                mRecord.clear();
                return started;
            }
        }
        mRecording = true;
        if (mSound) mThread = std::thread([this] { run(); });
        std::fprintf(stderr, "ANDRODOS_MEDIA_RECORDER start format=%d encoder=%d rate=%d channels=%d bitrate=%d\n", mFormat, mSound ? mEncoder : -1, mRate, mChannels, mBitRate);
        if (mVideo != nullptr) {
            std::fprintf(stderr, "ANDRODOS_MEDIA_RECORDER video source=%d size=%dx%d fps=%.3f bitrate=%d rotation=%d capture_fps=%.3f\n", mVideoSource, mWidth, mHeight,
                         mFps, mVideoBitRate, mRotation, mTimeLapse ? mCaptureFps : 0.0);
        }
        std::fflush(stderr);
        return OK;
    }
private:
    status_t startSound() {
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
        mMeasuring = false;
        mPeak = 0;
        return OK;
    }
    status_t startVideo() {
        mInput->resume(now_ns(), 0);
        if (mVideoSource != VIDEO_SOURCE_CAMERA) return OK;
        const Attached thread;
        if (!thread.env) return UNKNOWN_ERROR;
        // The camera releases it when it stops.
        jobject surface = android_view_Surface_createFromIGraphicBufferProducer(thread.env, mInput);
        const bool recording = surface && AndroDosCameraRecord(thread.env, mCamera, surface, mWidth, mHeight, static_cast<int>(std::lround(mFps)));
        if (surface) thread.env->DeleteLocalRef(surface);
        return recording ? static_cast<status_t>(OK) : UNKNOWN_ERROR;
    }

public:
    status_t pause() override {
        std::unique_lock<std::mutex> guard(mLock);
        if (!mRecording) return INVALID_OPERATION;
        if (mPaused) return OK;
        mPaused = true;
        mPausedAt = now_ns();
        if (mVideo != nullptr) mInput->suspend(true);
        if (!mSound) return OK;
        mRecord->stop();  // the microphone is closed while the recording is paused
        while (!mParked && !mDone) mChanged.wait_for(guard, std::chrono::milliseconds(20));
        return OK;
    }
    status_t resume() override {
        std::lock_guard<std::mutex> guard(mLock);
        if (!mRecording) return INVALID_OPERATION;
        if (!mPaused) return OK;
        if (!mSound) {
            mShiftUs += (now_ns() - mPausedAt) / 1000;
            if (!mDone) mInput->resume(now_ns(), -mShiftUs * 1000);
            mPaused = false;
            return OK;
        }
        mAnchor = mVideo != nullptr;  // the pictures go on with the sound (run)
        if (!mDone && mRecord->start() != OK) return UNKNOWN_ERROR;
        mPaused = false;
        mChanged.notify_all();
        return OK;
    }
    status_t stop() override { return finish(); }
    status_t close() override { finish(); return OK; }
    status_t reset() override {
        finish();
        closeVideo();
        std::lock_guard<std::mutex> guard(mLock);
        mCamera = 0;
        mPreview.clear();
        mPersistent.clear();
        mVideoSource = VIDEO_SOURCE_LIST_END;
        mVideoEncoder = VIDEO_ENCODER_H264;
        mWidth = 176;
        mHeight = 144;
        mFrameRate = -1;
        mVideoBitRate = 192000;
        mBitRateMode = 1;
        mKeySeconds = 1;
        mRotation = mProfile = mCameraId = 0;
        mTimeLapse = false;
        mCaptureFps = 0;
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
        if (key == "video-param-encoding-bitrate") return small && number > 0 ? (mVideoBitRate = static_cast<int>(number), OK) : BAD_VALUE;
        // MediaCodec's modes: 0 constant quality, 1 variable, 2 constant.
        if (key == "video-param-bitrate-mode") return number == 1 || number == 2 ? (mBitRateMode = static_cast<int>(number), OK) : BAD_VALUE;
        if (key == "video-param-i-frames-interval") return whole ? (mKeySeconds = static_cast<int>(std::clamp(number, -1LL, 3600LL)), OK) : BAD_VALUE;
        if (key == "video-param-rotation-angle-degrees") return whole && number >= 0 && number < 360 && number % 90 == 0 ? (mRotation = static_cast<int>(number), OK) : BAD_VALUE;
        if (key == "video-param-camera-id") return small ? (mCameraId = static_cast<int>(number), OK) : BAD_VALUE;
        if (key == "video-param-encoder-profile") {
            // -1: the encoder's own; else MediaCodecInfo.CodecProfileLevel's.
            const int profile = number == 1 || number == 0x10000 ? 66 : number == 2 ? 77 : number == 8 || number == 0x80000 ? 100 : number == -1 ? 0 : -1;
            return whole && profile >= 0 ? (mProfile = profile, OK) : BAD_VALUE;
        }
        if (key == "time-lapse-enable") return whole && (number == 0 || number == 1) ? (mTimeLapse = number == 1, OK) : BAD_VALUE;
        if (key == "time-lapse-fps") {
            const double fps = std::strtod(value.c_str(), &end);
            return !value.empty() && *end == '\0' && fps > 0 && fps <= 1000 ? (mCaptureFps = fps, OK) : BAD_VALUE;
        }
        // Settings of the file's bookkeeping, and the level, which Windows' encoder chooses.
        static const char* const kKnown[] = {"interleave-duration-us", "param-movie-time-scale", "param-use-64bit-offset", "param-track-time-status",
                                             "audio-param-time-scale", "video-param-time-scale", "video-param-encoder-level", "log-session-id"};
        for (const char* known : kKnown)
            if (key == known) return OK;
        return BAD_VALUE;
    }

    // Opens the encoder and the file (under mLock).
    status_t prepare_l() {
        if (mWriter != nullptr) return OK;
        const bool video = mVideoSource != VIDEO_SOURCE_LIST_END;
        if (mFd < 0 || (mSource == AUDIO_SOURCE_INVALID && !video)) return INVALID_OPERATION;
        RecorderWriter::Config config;
        // As StagefrightRecorder: a time lapse has no sound.
        mSound = mSource != AUDIO_SOURCE_INVALID && !(video && mTimeLapse);
        config.sound = mSound;
        switch (mFormat) {
            case OUTPUT_FORMAT_THREE_GPP: config.file = RecorderWriter::THREE_GPP; break;
            case OUTPUT_FORMAT_MPEG_4: config.file = RecorderWriter::MPEG_4; break;
            case OUTPUT_FORMAT_AAC_ADTS: config.file = RecorderWriter::ADTS; break;
            default: return refused("format");
        }
        if (video) {
            if (config.file == RecorderWriter::ADTS) return refused("format");
            if (mVideoEncoder != VIDEO_ENCODER_H264) return refused("video-encoder");
        }
        if (mSound) switch (mEncoder) {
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
        if (video) {
            const status_t opened = openVideo(&config.video);
            if (opened != OK) return opened;
        }
        mWriter = RecorderWriter::Create(mFd, config);
        if (mWriter != nullptr) return OK;
        closeVideo_l();
        return refused("configuration");
    }

    // The encoder, its input and the camera (under mLock).
    status_t openVideo(RecorderWriter::Video* file) {
        const bool camera = mVideoSource == VIDEO_SOURCE_CAMERA;
        if (mWidth % 2 || mHeight % 2 || std::min(mWidth, mHeight) < kEncoderLeastSide || std::max(mWidth, mHeight) > kEncoderMostSide) return refused("video-size");
        mFps = mFrameRate > 0 ? mFrameRate : 30;
        VideoEncoderConfig config;
        config.width = mWidth;
        config.height = mHeight;
        config.fps = mFps;
        config.bitrate = std::min(mVideoBitRate, 50000000);
        config.keySeconds = mKeySeconds;
        config.constantBitrate = mBitRateMode == 2;
        config.profile = mProfile;
        config.bt709 = mWidth > 720 || mHeight > 720 || mWidth * mHeight > 720 * 576;
        VideoEncoderThread::Options options;
        if (mTimeLapse) options.captureFps = mCaptureFps;
        if (mPersistent != nullptr && !camera) mInput = mPersistent;
        else mInput = VideoInput::WithSurface(mWidth, mHeight);
        std::string why;
        if (mInput != nullptr) mVideo = std::make_unique<VideoEncoderThread>(config, mInput, options);
        if (mVideo == nullptr || !mVideo->open(&why)) {
            closeVideo_l();
            return refused("video-configuration");
        }
        mInput->suspend(true);  // until start
        mVideo->start(this);
        if (camera && !mCamera) {
            const Attached thread;
            jobject preview = thread.env && mPreview != nullptr ? android_view_Surface_createFromIGraphicBufferProducer(thread.env, mPreview) : nullptr;
            const int64_t token = thread.env ? AndroDosRecorderCamera(thread.env, mCameraId, preview) : -1;
            if (preview) thread.env->DeleteLocalRef(preview);
            if (token <= 0) {
                closeVideo_l();
                return refused("camera");
            }
            mCamera = token;
            mOwnCamera = true;
        }
        *file = {mWidth, mHeight, config.bitrate, mFps, mTimeLapse ? mCaptureFps : 0, mRotation, config.bt709};
        return OK;
    }
    void closeVideo() {
        std::lock_guard<std::mutex> guard(mLock);
        closeVideo_l();
    }
    void closeVideo_l() {
        if (mCamera && (mOwnCamera || (mRecording && mVideoSource == VIDEO_SOURCE_CAMERA))) {
            const Attached thread;
            if (thread.env) {
                AndroDosCameraRecord(thread.env, mCamera, nullptr, 0, 0, 0);
                if (mOwnCamera) AndroDosRecorderCameraRelease(thread.env, mCamera);
            }
            if (mOwnCamera) mCamera = 0;
            mOwnCamera = false;
        }
        mVideo.reset();  // no picture comes any more
        if (mInput != nullptr && mInput != mPersistent) mInput->abandon();
        mInput.clear();
    }

    // ---- VideoEncoderThread::Sink.
    void onParameterSets(const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) override {
        if (mWriter->setVideoHeader(sps, pps) != OK) broken(UNKNOWN_ERROR);
    }
    void onPicture(EncodedPicture&& picture) override {
        const status_t written = mWriter->writeVideo(picture.bytes.data(), picture.bytes.size(), picture.ptsUs, picture.key);
        if (written != OK) broken(written);
        else if (!mSound && mMaxDurationUs > 0 && mWriter->durationUs() >= mMaxDurationUs) ended(MEDIA_RECORDER_EVENT_INFO, MEDIA_RECORDER_INFO_MAX_DURATION_REACHED);
        else if (full()) ended(MEDIA_RECORDER_EVENT_INFO, MEDIA_RECORDER_INFO_MAX_FILESIZE_REACHED);
    }
    void onEnd(bool failed) override {
        if (failed) broken(UNKNOWN_ERROR);
        std::lock_guard<std::mutex> guard(mVideoLock);
        mVideoOver = true;
        mVideoChanged.notify_all();
    }
    bool full() const { return mMaxBytes > 0 && mWriter->bytes() + mWriter->indexBytes() + kFileOverhead >= mMaxBytes; }
    void broken(status_t error) {
        status_t none = OK;
        mError.compare_exchange_strong(none, error);
        ended(MEDIA_RECORDER_EVENT_ERROR, MEDIA_RECORDER_ERROR_UNKNOWN);
    }
    // The recording ends itself, from either thread, once; the app hears of it and calls stop().
    void ended(int event, int code) {
        if (mDone.exchange(true)) return;
        if (mVideo != nullptr) mInput->suspend(true);
        mChanged.notify_all();
        sp<IMediaRecorderClient> listener;
        {
            std::lock_guard<std::mutex> guard(mListenerLock);
            listener = mListener;
        }
        std::fprintf(stderr, "ANDRODOS_MEDIA_RECORDER event=%d code=%d\n", event, code);
        std::fflush(stderr);
        if (listener != nullptr) listener->notify(event, code, 0);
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
        if (mVideo != nullptr && mRecording) {
            // The pictures that came until now, all of them.
            mInput->end();
            std::unique_lock<std::mutex> guard(mVideoLock);
            if (!mVideoChanged.wait_for(guard, std::chrono::seconds(15), [this] { return mVideoOver; })) mError = TIMED_OUT;
        }
        std::lock_guard<std::mutex> guard(mLock);
        const bool video = mVideo != nullptr;
        closeVideo_l();
        status_t result = OK;
        if (mRecording) {
            result = mWriter != nullptr ? mWriter->stop() : static_cast<status_t>(UNKNOWN_ERROR);
            if (mError != OK) result = mError;
            std::fprintf(stderr, "ANDRODOS_MEDIA_RECORDER stop result=%d duration_ms=%lld bytes=%lld", result,
                         static_cast<long long>(mWriter != nullptr ? mWriter->durationUs() / 1000 : 0),
                         static_cast<long long>(mWriter != nullptr ? mWriter->bytes() : 0));
            if (video) std::fprintf(stderr, " pictures=%lld", static_cast<long long>(mWriter != nullptr ? mWriter->pictures() : 0));
            std::fprintf(stderr, "\n");
            std::fflush(stderr);
        }
        mRecording = false;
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
        int64_t start = 0;  // of the sound, with pictures
        while (!mDone) {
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
            if (mVideo != nullptr) {
                // The time of this block's first frame, for the pictures' sake.
                if (frames == 0) {
                    start = begun(*record, count);
                    mWriter->setSoundStart(start);
                    if (mAnchor.exchange(false)) mInput->resume(start * 1000, 0);
                } else if (mAnchor.exchange(false)) {
                    // After a pause: the pictures from here on follow the sound.
                    const int64_t at = begun(*record, count);
                    mInput->resume(at * 1000, (start + static_cast<int64_t>(frames) * 1000000 / mRate - at) * 1000);
                }
            }
            const status_t written = mWriter->write(block.data(), count);
            frames += count;
            if (written != OK) broken(written);
            else if (frames >= limitFrames) ended(MEDIA_RECORDER_EVENT_INFO, MEDIA_RECORDER_INFO_MAX_DURATION_REACHED);
            else if (full()) ended(MEDIA_RECORDER_EVENT_INFO, MEDIA_RECORDER_INFO_MAX_FILESIZE_REACHED);
        }
        if (mDone) record->stop();
        record.clear();
        if (attached) vm->DetachCurrentThread();
    }
    // When the microphone gave the first frame of the block just read (microseconds).
    int64_t begun(AudioRecord& record, size_t count) const {
        ExtendedTimestamp timestamp;
        if (record.getTimestamp(&timestamp) != OK) return now_ns() / 1000 - static_cast<int64_t>(count) * 1000000 / mRate;
        const int64_t first = timestamp.mPosition[ExtendedTimestamp::LOCATION_CLIENT] - static_cast<int64_t>(count);
        const int64_t newest = timestamp.mPosition[ExtendedTimestamp::LOCATION_SERVER];
        return timestamp.mTimeNs[ExtendedTimestamp::LOCATION_SERVER] / 1000 - (newest - first) * 1000000 / mRate;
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
    bool mRecording = false, mPaused = false, mParked = false, mStop = false;
    std::atomic<bool> mDone{false};  // it ended itself
    std::atomic<status_t> mError{OK};
    sp<AudioRecord> mRecord;
    std::unique_ptr<RecorderWriter> mWriter;  // while mThread runs, its alone
    std::mutex mListenerLock;
    sp<IMediaRecorderClient> mListener;
    std::mutex mPeakLock;
    bool mMeasuring = false;
    int mPeak = 0;

    // The pictures: while the encoder's thread runs, these stay.
    bool mSound = true;
    sp<VideoInput> mInput, mPersistent;
    std::unique_ptr<VideoEncoderThread> mVideo;
    std::mutex mVideoLock;
    std::condition_variable mVideoChanged;
    bool mVideoOver = false, mOwnCamera = false;
    std::atomic<bool> mAnchor{false};
    int64_t mCamera = 0, mPausedAt = 0, mShiftUs = 0;
    sp<IGraphicBufferProducer> mPreview;
    int mVideoSource = VIDEO_SOURCE_LIST_END, mVideoEncoder = VIDEO_ENCODER_H264;
    int mWidth = 176, mHeight = 144, mFrameRate = -1, mVideoBitRate = 192000, mBitRateMode = 1, mKeySeconds = 1, mRotation = 0, mProfile = 0, mCameraId = 0;
    double mFps = 30, mCaptureFps = 0;
    bool mTimeLapse = false;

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
