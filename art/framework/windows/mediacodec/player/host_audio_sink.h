// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What MediaPlayerService::AudioOutput has beside AudioSink: the volume and
// the stream type the app gave its player (player_service.cpp sets them).
#pragma once
#include <media/MediaPlayerInterface.h>

namespace android {
class HostAudioSink : public MediaPlayerBase::AudioSink {
public:
    virtual void setVolume(float left, float right) = 0;
    virtual void setAudioStreamType(audio_stream_type_t type) = 0;
};
}  // namespace android
