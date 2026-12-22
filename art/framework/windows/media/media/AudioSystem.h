// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): the AudioSystem subset (frameworks/av libaudioclient
// include/media/AudioSystem.h) that the original audio JNI and the host
// AudioTrack use. On a device these calls ask AudioFlinger and the audio
// policy service over Binder; here they answer from the host audio server
// (audio_flinger.cpp), the in-process AudioFlinger for this app.
#pragma once
#include <string>
#include <vector>
#include <system/audio.h>
#include <utils/Errors.h>
#include <utils/RefBase.h>

namespace android {

// libaudiofoundation media/AudioContainers.h
using DeviceIdVector = std::vector<audio_port_handle_t>;
inline std::string toString(const DeviceIdVector& deviceIds) {
    std::string result = "{";
    for (size_t i = 0; i < deviceIds.size(); ++i) {
        if (i) result += ", ";
        result += std::to_string(deviceIds[i]);
    }
    return result + "}";
}

class AudioSystem {
public:
    // What starts a recording (AudioRecord.start(MediaSyncEvent)).
    enum sync_event_t {
        SYNC_EVENT_SAME = -1,
        SYNC_EVENT_NONE = 0,
        SYNC_EVENT_PRESENTATION_COMPLETE,
        SYNC_EVENT_CNT,
    };
    class AudioDeviceCallback : public virtual RefBase {
    public:
        AudioDeviceCallback() {}
        virtual ~AudioDeviceCallback() {}
        virtual void onAudioDeviceUpdate(audio_io_handle_t audioIo, const DeviceIdVector& deviceIds) = 0;
    };

    // The host output (one mixed stream for every stream type).
    static status_t getOutputSamplingRate(uint32_t* samplingRate, audio_stream_type_t stream);
    static status_t getOutputFrameCount(size_t* frameCount, audio_stream_type_t stream);
    static status_t getOutputLatency(uint32_t* latency, audio_stream_type_t stream);
    // AudioSystem.cpp's formula (buffer depth covering the output latency).
    static size_t calculateMinFrameCount(uint32_t afLatencyMs, uint32_t afFrameCount,
                                         uint32_t afSampleRate, uint32_t sampleRate, float speed);
    static audio_unique_id_t newAudioUniqueId(audio_unique_id_use_t use);
    // Session references (AudioFlinger counts them per client process to free
    // a session's effects; no effects exist here): accepted, nothing kept.
    static void acquireAudioSessionId(audio_session_t, pid_t, uint32_t /* uid_t */) {}
    static void releaseAudioSessionId(audio_session_t, pid_t) {}
    // True while a track of the stream type is playing (AudioSystem.isStreamActive).
    static status_t isStreamActive(audio_stream_type_t stream, bool* state, uint32_t inPastMs);
    // The bytes the input delivers at a time (20 ms, audio_record.cpp);
    // BAD_VALUE for what it does not record, and without a microphone.
    static status_t getInputBufferSize(uint32_t sampleRate, audio_format_t format, audio_channel_mask_t channelMask, size_t* buffSize);
    // Offloaded (DSP) playback of compressed audio, which libstagefright's
    // Utils asks about: the host server has no offload or direct outputs.
    static audio_offload_mode_t getOffloadSupport(const audio_offload_info_t&) { return AUDIO_OFFLOAD_NOT_SUPPORTED; }
    static bool isOffloadSupported(const audio_offload_info_t&) { return false; }
};

}  // namespace android
