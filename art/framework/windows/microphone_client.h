// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The app's side of the PC's microphone (art/framework/MEDIA-HOST.md, "The
// microphone"): the engine records outside the AppContainer
// (engine/src/microphone.cpp) and this process reads the sound from a section
// it cannot write to. The host AudioRecord (audio_record.cpp) is its only user.
#pragma once
#include <cstddef>
#include <cstdint>
#include "../../../engine/src/microphone_protocol.h"

namespace androdos::microphone {

// The id of the one input device the host lists (AudioSystem.listAudioPorts).
constexpr int32_t kDeviceId = 2;

struct Format {
    uint32_t rate = 0, channels = 1;
    uint32_t sample = kPcm16;
    uint32_t use = kGeneral;
};

// Receives the sound of a recording, in order, on the client's one thread.
// nanos: when the last of the frames was recorded (CLOCK_MONOTONIC). lost:
// frames before these that this process was too late to read.
class Sink {
public:
    virtual void sound(const void* data, size_t frames, uint64_t lost, int64_t nanos) = 0;
protected:
    ~Sink() = default;
};

// Takes the handles out of what this process' children may inherit.
void prepare();
// Whether Windows has a capture device now (asked at most once a second).
bool present();
// A status of the engine; on kOk the sink gets the sound until stop() returned.
// The engine asks the user's decision anew every time.
uint32_t start(const Format& format, Sink* sink);
void stop(Sink* sink);
// AudioManager.setMicrophoneMute: recordings go on, silent.
void set_muted(bool muted);
bool muted();

}  // namespace androdos::microphone
