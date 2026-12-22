// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What speech.cpp reads and makes, without Windows (tests/speech_tests.cpp):
// the app's request, a WAV file, the answer and the test source.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace androdos {

struct SpeechVoice {
    unsigned number = 0;    // what the app names it by, the same for the whole run
    std::string language;   // BCP 47: he-IL
    char gender = '-';      // m, f or - (not said)
    std::string name;       // as Windows shows it, on one line
};

struct SpeechWord {
    uint32_t start = 0, end = 0;  // UTF-16 units of the text, the end not included
    uint32_t frame = 0;           // where it starts in the sound
};

struct SpeechSound {
    uint32_t rate = 0, channels = 0;
    std::string samples;  // 16-bit little endian
    std::vector<SpeechWord> words;
};

struct SpeechRequest {
    unsigned voice = 0;
    int rate = 100, pitch = 100;  // percent of the voice's own, 10 to 1000
    std::u16string text;
};

constexpr size_t kLongestSpeech = 4000;                    // UTF-16 units: TextToSpeech.getMaxSpeechInputLength
constexpr size_t kLongestSpeechRequest = 3 * kLongestSpeech + 64;  // in bytes
constexpr size_t kMostSpeechSamples = 12 * 1024 * 1024;    // bytes in one answer

// "say <voice> <rate> <pitch>\n<text>": false for anything else, text that is
// not UTF-8 included.
bool speech_request(const std::string& message, SpeechRequest& request);
// 16-bit PCM of one or two channels at 8 to 48 kHz; false for any other file.
bool speech_wave(const std::string& file, SpeechSound& sound);
// "voices <count>\n" and a line for each: number, language, gender and name,
// with tabs between them.
std::string speech_voices(const std::vector<SpeechVoice>& voices);
// "audio <rate> <channels> <words>\n", a line for each word and the samples;
// "long" for more sound than one answer has.
std::string speech_answer(const SpeechSound& sound);

// ANDRODOS_SPEECH_TEST=1: two voices, and for each word a tone of 200 ms and 50
// ms of silence at a rate of 100, 440 Hz at a pitch of 100, a quarter of full scale.
std::vector<SpeechVoice> speech_test_voices();
SpeechSound speech_test_sound(const SpeechRequest& request);

}  // namespace androdos
