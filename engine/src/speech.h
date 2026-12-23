// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Text to speech with Windows' own voices for one app (art/framework/SPEECH-HOST.md):
// the engine's part outside the AppContainer. See speech.cpp.
#pragma once
#include "app_channel.h"
#include "speech_text.h"
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace androdos {

// Where voices come from. Used by one thread.
class SpeechSource {
public:
    virtual ~SpeechSource() = default;
    // The voices there are now, Windows' default first.
    virtual std::vector<SpeechVoice> voices() = 0;
    // What the voice says; false when it cannot, or when stop became true.
    virtual bool say(const SpeechRequest& request, SpeechSound& sound, const std::atomic<bool>& stop) = 0;
    // For the log: which of Windows' interfaces have how many voices.
    virtual std::string kinds() const = 0;
};
std::unique_ptr<SpeechSource> windows_speech();  // speech_windows.cpp

class SpeechBroker {
public:
    SpeechBroker();
    ~SpeechBroker();
    // Pipes for the app's process, as AppChannel::open.
    std::string open(HANDLE process) { return channel_.open(process, false); }
    // After the app process ended; false as AppChannel::finish.
    bool finish();

private:
    std::string answer(const std::string& message);
    std::unique_ptr<SpeechSource> source_;
    std::atomic<bool> stop_{false};
    unsigned said_ = 0, failed_ = 0;
    std::string told_;
    AppChannel channel_;
};

}  // namespace androdos
