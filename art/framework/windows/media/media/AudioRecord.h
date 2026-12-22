// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): libaudioclient's AudioRecord API (frameworks/av
// media/libaudioclient/include/media/AudioRecord.h), the part the original
// android_media_AudioRecord.cpp JNI, the MediaRecorder service and OpenSL ES
// call, implemented by the host (audio_record.cpp) over the engine's
// microphone (microphone_client.cpp) instead of IAudioFlinger/IAudioRecord.
// See art/framework/MEDIA-HOST.md, "The microphone".
#pragma once
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <android/content/AttributionSourceState.h>
#include <android/media/MicrophoneInfoFw.h>
#include <media/AudioSystem.h>
#include <media/AudioTimestamp.h>
#include <media/MediaMetricsItem.h>
#include <system/audio.h>
#include <utils/Errors.h>
#include <utils/RefBase.h>

namespace android {

using content::AttributionSourceState;

class AudioRecord : public virtual RefBase {
public:
    class IAudioRecordCallback : public virtual RefBase {
        friend AudioRecord;
    protected:
        virtual void onOverrun() {}
        virtual void onMarker([[maybe_unused]] uint32_t markerPosition) {}
        virtual void onNewPos([[maybe_unused]] uint32_t newPos) {}
        virtual void onNewIAudioRecord() {}
    };

    enum transfer_type {
        TRANSFER_DEFAULT,
        TRANSFER_CALLBACK,
        TRANSFER_OBTAIN,
        TRANSFER_SYNC,
    };

    static status_t getMinFrameCount(size_t* frameCount, uint32_t sampleRate, audio_format_t format, audio_channel_mask_t channelMask);

    explicit AudioRecord(const AttributionSourceState& client);
    status_t set(audio_source_t inputSource, uint32_t sampleRate, audio_format_t format, audio_channel_mask_t channelMask,
                 size_t frameCount = 0, const wp<IAudioRecordCallback>& callback = nullptr, uint32_t notificationFrames = 0,
                 bool threadCanCallJava = false, audio_session_t sessionId = AUDIO_SESSION_ALLOCATE,
                 transfer_type transferType = TRANSFER_DEFAULT, audio_input_flags_t flags = AUDIO_INPUT_FLAG_NONE, uint32_t uid = ~0u, pid_t pid = -1,
                 const audio_attributes_t* pAttributes = nullptr, audio_port_handle_t selectedDeviceId = AUDIO_PORT_HANDLE_NONE,
                 audio_microphone_direction_t selectedMicDirection = MIC_DIRECTION_UNSPECIFIED,
                 float selectedMicFieldDimension = MIC_FIELD_DIMENSION_DEFAULT, int32_t maxSharedAudioHistoryMs = 0);

    status_t initCheck() const { return mStatus; }
    audio_format_t format() const { return mFormat; }
    uint32_t channelCount() const { return mChannelCount; }
    size_t frameCount() const { return mFrameCount; }
    size_t frameSize() const { return mFrameSize; }
    audio_source_t inputSource() const { return mAttributes.source; }
    uint32_t getSampleRate() const { return mSampleRate; }
    audio_session_t getSessionId() const { return mSessionId; }
    audio_port_handle_t getPortId() const { return mPortId; }

    status_t start(AudioSystem::sync_event_t event = AudioSystem::SYNC_EVENT_NONE, audio_session_t triggerSession = AUDIO_SESSION_NONE);
    void stop();
    bool stopped() const;
    ssize_t read(void* buffer, size_t size, bool blocking = true);

    status_t setMarkerPosition(uint32_t marker);
    status_t getMarkerPosition(uint32_t* marker) const;
    status_t setPositionUpdatePeriod(uint32_t updatePeriod);
    status_t getPositionUpdatePeriod(uint32_t* updatePeriod) const;
    status_t getPosition(uint32_t* position) const;
    status_t getTimestamp(ExtendedTimestamp* timestamp);
    uint32_t getInputFramesLost() const;

    status_t setInputDevice(audio_port_handle_t deviceId);
    audio_port_handle_t getInputDevice();
    DeviceIdVector getRoutedDeviceIds();
    status_t addAudioDeviceCallback(const sp<AudioSystem::AudioDeviceCallback>& callback);
    status_t removeAudioDeviceCallback(const sp<AudioSystem::AudioDeviceCallback>& callback);
    status_t getActiveMicrophones(std::vector<media::MicrophoneInfoFw>* activeMicrophones);
    status_t setPreferredMicrophoneDirection(audio_microphone_direction_t direction);
    status_t setPreferredMicrophoneFieldDimension(float zoom);
    status_t shareAudioHistory(const std::string& sharedPackageName, int64_t sharedStartMs);
    status_t getMetrics(mediametrics::Item*& item);
    void setCallerName(const std::string& name) { mCallerName = name; }
    void setLogSessionId(const char* logSessionId);

protected:
    ~AudioRecord() override;

private:
    // The recorder's buffer and what the microphone put into it (audio_record.cpp).
    struct Buffer;
    void stop_l();
    void callbackLoop();
    void stopCallbacks();
    void wakeCallbacks();

    mutable std::mutex mLock;
    std::condition_variable mCallbackWake;
    std::thread mCallbackThread;
    bool mCallbackExit = false;
    uint64_t mCallbackKick = 0;

    status_t mStatus = NO_INIT;
    bool mActive = false;
    std::shared_ptr<Buffer> mBuffer;
    AttributionSourceState mAttributionSource;
    audio_attributes_t mAttributes = AUDIO_ATTRIBUTES_INITIALIZER;
    audio_format_t mFormat = AUDIO_FORMAT_DEFAULT;
    audio_channel_mask_t mChannelMask = AUDIO_CHANNEL_NONE;
    audio_session_t mSessionId = AUDIO_SESSION_ALLOCATE;
    audio_port_handle_t mPortId = AUDIO_PORT_HANDLE_NONE;
    audio_port_handle_t mSelectedDeviceId = AUDIO_PORT_HANDLE_NONE;
    transfer_type mTransfer = TRANSFER_DEFAULT;
    uint32_t mSampleRate = 0;
    uint32_t mChannelCount = 0;
    size_t mFrameSize = 0;
    size_t mFrameCount = 0;
    wp<IAudioRecordCallback> mCallback;
    sp<AudioSystem::AudioDeviceCallback> mDeviceCallback;
    std::string mCallerName;
    std::string mLogSessionId;
    uint32_t mMarkerPosition = 0;
    bool mMarkerReached = false;
    uint32_t mNewPosition = 0;
    uint32_t mUpdatePeriod = 0;
    bool mRouted = false;  // it has recorded: the routed device is known
};

}  // namespace android
