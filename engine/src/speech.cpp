// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Text to speech for an app (art/framework/SPEECH-HOST.md), outside the
// AppContainer. The app sends one message, gets one (speech_text.h):
//   voices                                 -> voices <count> and a line for each
//   say <voice> <rate> <pitch>\n<text>     -> audio <rate> <channels> <words>, words, samples
//                                             | long | failed
// The app gets sound, not a player: it plays or saves it as its own.
//
// Every byte of a message comes from the app and is not trusted: a request is
// read by speech_request and the text goes to Windows as plain text, never as
// SSML, so it cannot name files or other voices. The text and the sound are in
// memory only and are never logged; the log has counts.
#include "speech.h"
#include <iostream>
#include <syncstream>

namespace androdos {
namespace {

// ANDRODOS_SPEECH_TEST, read from the engine's own environment: 1 for the
// test source of speech_text.h, off for a PC without any voice.
class TestSpeech final : public SpeechSource {
public:
    explicit TestSpeech(bool voices) : voices_(voices) {}
    std::vector<SpeechVoice> voices() override { return voices_ ? speech_test_voices() : std::vector<SpeechVoice>(); }
    bool say(const SpeechRequest& request, SpeechSound& sound, const std::atomic<bool>&) override {
        if (!voices_ || request.voice < 1 || request.voice > 2) return false;
        sound = speech_test_sound(request);
        return true;
    }
    std::string kinds() const override { return voices_ ? "test=2" : "test=0"; }

private:
    const bool voices_;
};

std::unique_ptr<SpeechSource> make_source() {
    wchar_t text[8]{};
    const DWORD length = GetEnvironmentVariableW(L"ANDRODOS_SPEECH_TEST", text, 8);
    const std::wstring value = length > 0 && length < 8 ? std::wstring(text, length) : std::wstring();
    if (value == L"1" || value == L"off") return std::make_unique<TestSpeech>(value == L"1");
    return windows_speech();
}

}  // namespace

SpeechBroker::SpeechBroker() : channel_(kLongestSpeechRequest, [this](const std::string& message) { return answer(message); }) {}

SpeechBroker::~SpeechBroker() = default;

bool SpeechBroker::finish() {
    stop_ = true;
    if (!channel_.finish()) return false;
    if (said_ || failed_) std::osyncstream(std::cerr) << "ANDRODOS_SPEECH end said=" << said_ << " failed=" << failed_ << "\n";
    return true;
}

// On the channel's thread, which alone uses the source.
std::string SpeechBroker::answer(const std::string& message) {
    if (!source_) source_ = make_source();
    if (message == "voices") {
        const std::string text = speech_voices(source_->voices());
        if (const std::string kinds = source_->kinds(); kinds != told_) {
            told_ = kinds;
            std::osyncstream(std::cerr) << "ANDRODOS_SPEECH voices " << kinds << "\n";
        }
        return text;
    }
    SpeechRequest request;
    SpeechSound sound;
    if (!speech_request(message, request) || !source_->say(request, sound, stop_)) {
        ++failed_;
        return "failed";
    }
    ++said_;
    return speech_answer(sound);
}

}  // namespace androdos
