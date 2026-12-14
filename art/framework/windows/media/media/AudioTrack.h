// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): libaudioclient's AudioTrack API (frameworks/av
// media/libaudioclient/include/media/AudioTrack.h), the part the original
// android_media_AudioTrack.cpp JNI calls, implemented by the host
// (audio_track.cpp) over the in-process host audio server
// (audio_flinger.cpp) instead of IAudioFlinger/IAudioTrack over Binder.
// Semantics follow libaudioclient's AudioTrack.cpp: states, getPosition() 0
// once stopped or flushed, marker and periodic position callbacks from a
// callback thread that may call Java, blocking write(), static buffers with
// loops, the minimum frame count formula. See art/framework/MEDIA-HOST.md.
#pragma once
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <android/content/AttributionSourceState.h>
#include <android/media/IAudioTrackCallback.h>
#include <binder/IMemory.h>
#include <media/AudioResamplerPublic.h>
#include <media/AudioSystem.h>
#include <media/AudioTimestamp.h>
#include <media/MediaMetricsItem.h>
#include <media/VolumeShaper.h>
#include <system/audio.h>
#include <utils/Errors.h>
#include <utils/RefBase.h>
#include <utils/String8.h>
#include <utils/Timers.h>

// frameworks/native audiomanager/AudioManager.h's value (not among the
// milestone-1 audio sources); SoundPool's Stream passes it as the default
// player id. The same definition, so including that header too is harmless.
#define PLAYER_PIID_INVALID -1

namespace androdos::audio {
struct TrackShared;
}

namespace android {

using content::AttributionSourceState;

class AudioTrack : public virtual RefBase {
public:
    // A buffer of frames obtained from the track (callback transfer modes).
    class Buffer {
    public:
        size_t size() const { return mSize; }
        size_t getFrameCount() const { return frameCount; }
        void* data() const { return raw; }
        size_t frameCount = 0;
        size_t mSize = 0;
        void* raw = nullptr;
    };

    class IAudioTrackCallback : public virtual RefBase {
        friend AudioTrack;
    protected:
        virtual size_t onMoreData([[maybe_unused]] const AudioTrack::Buffer& buffer) { return 0; }
        virtual void onUnderrun() {}
        virtual void onLoopEnd([[maybe_unused]] int32_t loopsRemaining) {}
        virtual void onMarker([[maybe_unused]] uint32_t markerPosition) {}
        virtual void onNewPos([[maybe_unused]] uint32_t newPos) {}
        virtual void onBufferEnd() {}
        virtual void onNewIAudioTrack() {}
        virtual void onStreamEnd() {}
        virtual void onNewTimestamp([[maybe_unused]] AudioTimestamp timestamp) {}
        virtual size_t onCanWriteMoreData([[maybe_unused]] const AudioTrack::Buffer& buffer) { return 0; }
    };

    enum transfer_type {
        TRANSFER_DEFAULT,
        TRANSFER_CALLBACK,
        TRANSFER_OBTAIN,
        TRANSFER_SYNC,
        TRANSFER_SHARED,
        TRANSFER_SYNC_NOTIF_CALLBACK,
    };

    static status_t getMinFrameCount(size_t* frameCount, audio_stream_type_t streamType, uint32_t sampleRate);
    static bool isDirectOutputSupported(const audio_config_base_t& config, const audio_attributes_t& attributes);

    explicit AudioTrack(const AttributionSourceState& attributionSource = AttributionSourceState());
    // libaudioclient's static-buffer constructor (SoundPool's Stream): set()
    // with the shared buffer; initCheck() reports the result.
    AudioTrack(audio_stream_type_t streamType, uint32_t sampleRate, audio_format_t format, audio_channel_mask_t channelMask,
               const sp<IMemory>& sharedBuffer, audio_output_flags_t flags = AUDIO_OUTPUT_FLAG_NONE,
               const wp<IAudioTrackCallback>& callback = nullptr, int32_t notificationFrames = 0,
               audio_session_t sessionId = AUDIO_SESSION_ALLOCATE, transfer_type transferType = TRANSFER_DEFAULT,
               const audio_offload_info_t* offloadInfo = nullptr,
               const AttributionSourceState& attributionSource = AttributionSourceState(),
               const audio_attributes_t* pAttributes = nullptr, bool doNotReconnect = false, float maxRequiredSpeed = 1.0f);

    status_t set(audio_stream_type_t streamType, uint32_t sampleRate, audio_format_t format,
                 audio_channel_mask_t channelMask, size_t frameCount = 0,
                 audio_output_flags_t flags = AUDIO_OUTPUT_FLAG_NONE,
                 const wp<IAudioTrackCallback>& callback = nullptr, int32_t notificationFrames = 0,
                 const sp<IMemory>& sharedBuffer = 0, bool threadCanCallJava = false,
                 audio_session_t sessionId = AUDIO_SESSION_ALLOCATE,
                 transfer_type transferType = TRANSFER_DEFAULT,
                 const audio_offload_info_t* offloadInfo = nullptr,
                 const AttributionSourceState& attributionSource = AttributionSourceState(),
                 const audio_attributes_t* pAttributes = nullptr, bool doNotReconnect = false,
                 float maxRequiredSpeed = 1.0f,
                 audio_port_handle_t selectedDeviceId = AUDIO_PORT_HANDLE_NONE);

    status_t initCheck() const { return mStatus; }
    uint32_t latency();
    audio_stream_type_t streamType() const;
    audio_format_t format() const { return mFormat; }
    uint32_t channelCount() const { return mChannelCount; }
    size_t frameCount() const { return mFrameCount; }
    size_t frameSize() const { return mFrameSize; }
    ssize_t getBufferSizeInFrames();
    ssize_t setBufferSizeInFrames(size_t size);
    ssize_t getStartThresholdInFrames() const;
    ssize_t setStartThresholdInFrames(size_t startThresholdInFrames);
    sp<IMemory> sharedBuffer() const { return mSharedBuffer; }

    status_t start();
    void stop();
    bool stopped() const;
    void flush();
    void pause();

    status_t setVolume(float left, float right);
    status_t setVolume(float volume) { return setVolume(volume, volume); }
    status_t setAuxEffectSendLevel(float level);
    void getAuxEffectSendLevel(float* level) const;
    status_t setSampleRate(uint32_t sampleRate);
    uint32_t getSampleRate() const;
    uint32_t getOriginalSampleRate() const { return mOriginalSampleRate; }
    status_t setPlaybackRate(const AudioPlaybackRate& playbackRate);
    const AudioPlaybackRate& getPlaybackRate();
    status_t setDualMonoMode(audio_dual_mono_mode_t mode);
    status_t getDualMonoMode(audio_dual_mono_mode_t* mode) const;
    status_t setAudioDescriptionMixLevel(float leveldB);
    status_t getAudioDescriptionMixLevel(float* leveldB) const;

    status_t setLoop(uint32_t loopStart, uint32_t loopEnd, int loopCount);
    status_t setMarkerPosition(uint32_t marker);
    status_t getMarkerPosition(uint32_t* marker) const;
    status_t setPositionUpdatePeriod(uint32_t updatePeriod);
    status_t getPositionUpdatePeriod(uint32_t* updatePeriod) const;
    status_t setPosition(uint32_t position);
    status_t getPosition(uint32_t* position);
    status_t getBufferPosition(uint32_t* position);
    status_t reload();

    audio_session_t getSessionId() const { return mSessionId; }
    audio_output_flags_t getFlags() const { return mFlags; }
    audio_port_handle_t getPortId() const { return mPortId; }
    status_t attachAuxEffect(int effectId);
    status_t setOutputDevice(audio_port_handle_t deviceId);
    audio_port_handle_t getOutputDevice();
    DeviceIdVector getRoutedDeviceIds();
    status_t addAudioDeviceCallback(const sp<AudioSystem::AudioDeviceCallback>& callback);
    status_t removeAudioDeviceCallback(const sp<AudioSystem::AudioDeviceCallback>& callback);
    void setAudioTrackCallback(const sp<media::IAudioTrackCallback>& callback);

    ssize_t write(const void* buffer, size_t size, bool blocking = true);
    status_t getTimestamp(AudioTimestamp& timestamp);
    uint32_t getUnderrunCount() const;
    status_t getMetrics(mediametrics::Item*& item);
    status_t setParameters(const String8& keyValuePairs);
    status_t selectPresentation(int presentationId, int programId);
    media::VolumeShaper::Status applyVolumeShaper(const sp<media::VolumeShaper::Configuration>& configuration,
                                                  const sp<media::VolumeShaper::Operation>& operation);
    sp<media::VolumeShaper::State> getVolumeShaperState(int id);
    void setCallerName(const std::string& name) { mCallerName = name; }
    std::string getCallerName() const { return mCallerName; }
    void setLogSessionId(const char* logSessionId);
    void setPlayerIId(int playerIId);

protected:
    ~AudioTrack() override;

private:
    enum State {
        STATE_ACTIVE,
        STATE_STOPPED,
        STATE_PAUSED,
        STATE_PAUSED_STOPPING,
        STATE_FLUSHED,
        STATE_STOPPING,
    };
    // libaudioclient's AudioTrackThread role: marker and position callbacks.
    void callbackLoop();
    void stopCallbacks();
    void wakeCallbacks();
    uint32_t updateAndGetPosition_l();

    mutable std::mutex mLock;
    std::condition_variable mCallbackWake;
    std::thread mCallbackThread;
    bool mCallbackExit = false;
    bool mCallbackPaused = true;
    uint64_t mCallbackKick = 0;

    status_t mStatus = NO_INIT;
    State mState = STATE_STOPPED;
    std::shared_ptr<androdos::audio::TrackShared> mShared;
    AttributionSourceState mAttributionSource;
    audio_attributes_t mAttributes = AUDIO_ATTRIBUTES_INITIALIZER;
    audio_stream_type_t mStreamType = AUDIO_STREAM_DEFAULT;
    audio_format_t mFormat = AUDIO_FORMAT_DEFAULT;
    audio_channel_mask_t mChannelMask = AUDIO_CHANNEL_NONE;
    audio_output_flags_t mFlags = AUDIO_OUTPUT_FLAG_NONE;
    audio_session_t mSessionId = AUDIO_SESSION_ALLOCATE;
    audio_port_handle_t mPortId = AUDIO_PORT_HANDLE_NONE;
    audio_port_handle_t mSelectedDeviceId = AUDIO_PORT_HANDLE_NONE;
    audio_dual_mono_mode_t mDualMonoMode = AUDIO_DUAL_MONO_MODE_OFF;
    transfer_type mTransfer = TRANSFER_DEFAULT;
    uint32_t mSampleRate = 0;
    uint32_t mOriginalSampleRate = 0;
    uint32_t mChannelCount = 0;
    size_t mFrameSize = 0;
    size_t mFrameCount = 0;
    size_t mBufferSizeInFrames = 0;
    size_t mStartThresholdInFrames = 0;
    float mVolume[2] = {1.0f, 1.0f};
    float mSendLevel = 0.0f;
    float mAudioDescriptionMixLeveldB = -__builtin_huge_valf();
    int mAuxEffectId = 0;
    AudioPlaybackRate mPlaybackRate = AUDIO_PLAYBACK_RATE_DEFAULT;
    sp<IMemory> mSharedBuffer;
    wp<IAudioTrackCallback> mCallback;
    sp<media::IAudioTrackCallback> mAudioTrackCallback;
    sp<AudioSystem::AudioDeviceCallback> mDeviceCallback;
    std::string mCallerName;
    std::string mLogSessionId;
    int mPlayerIId = -1;
    // Positions in frames: the server's consumed count at the client's zero,
    // the marker, the next periodic position (libaudioclient's mNewPosition).
    uint64_t mPositionBase = 0;
    uint32_t mPosition = 0;
    uint32_t mMarkerPosition = 0;
    bool mMarkerReached = false;
    bool mBufferEndNotified = false;   // onBufferEnd delivered for the current end of a static buffer
    uint32_t mNewPosition = 0;
    uint32_t mUpdatePeriod = 0;
    uint64_t mFramesWritten = 0;
    // Started from stopped or flushed: timestamps the server took before this
    // (CLOCK_MONOTONIC ns) are the previous run's (mProxy->clearTimestamp()).
    int64_t mTimestampAfterNs = 0;
    int mLoopCount = 0;
    uint32_t mLoopStart = 0;
    uint32_t mLoopEnd = 0;
    int mLoopCountNotified = 0;
};

}  // namespace android
