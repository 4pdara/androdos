// SPDX-License-Identifier: Apache-2.0
// What the app asks of Windows' voices and what it gets (engine/src/speech_text.cpp).
#include "../src/speech_text.h"
#include <cstdio>
#include <cstring>

int main() {
    using namespace androdos;
    int failures = 0;
    const auto expect = [&](bool okay, const char* what) {
        if (okay) return;
        std::printf("FAILED: %s\n", what);
        ++failures;
    };
    SpeechRequest request;
    expect(speech_request("say 3 150 90\n\u05E9\u05DC\u05D5\u05DD\n\U0001F600 x", request) && request.voice == 3 && request.rate == 150 && request.pitch == 90 &&
           request.text == u"\u05E9\u05DC\u05D5\u05DD\n\U0001F600 x", "a request");
    expect(speech_request("say 1 100 100\n", request) && request.text.empty(), "nothing to say");
    for (const std::string wrong : {"", "say", "say 1 100 100", "say 1 100\nx", "say 1 100 100 \nx", "say 1  100 100\nx", "say -1 100 100\nx", "say 1 9 100\nx",
                                    "say 1 100 1001\nx", "say 1 99999999999 100\nx", "voices\n", "say 1 100 100\n\xC0\xAF", "say 1 100 100\n\xED\xA0\x80",
                                    "say 1 100 100\n\xE2\x82", "say 1 100 100\n\xF5\x80\x80\x80"})
        expect(!speech_request(wrong, request), ("not a request: " + wrong).c_str());
    expect(!speech_request(std::string("say 1 100 100\na\0b", 17), request), "a zero in the text");
    expect(speech_request("say 1 100 100\n" + std::string(4000, 'a'), request) && !speech_request("say 1 100 100\n" + std::string(4001, 'a'), request), "the length");

    const auto number = [](uint32_t value, int bytes) {
        std::string text;
        for (int i = 0; i < bytes; ++i) text += static_cast<char>(value >> (8 * i) & 0xFF);
        return text;
    };
    const auto format = [&](uint32_t code, uint32_t channels, uint32_t rate, uint32_t bits) {
        return "fmt " + number(16, 4) + number(code, 2) + number(channels, 2) + number(rate, 4) + number(rate * channels * bits / 8, 4) + number(channels * bits / 8, 2) + number(bits, 2);
    };
    const auto wave = [&](const std::string& chunks) { return "RIFF" + number(static_cast<uint32_t>(4 + chunks.size()), 4) + "WAVE" + chunks; };
    const std::string plain = format(1, 1, 16000, 16);
    SpeechSound sound;
    expect(speech_wave(wave(plain + "data" + number(4, 4) + "abcd"), sound) && sound.rate == 16000 && sound.channels == 1 && sound.samples == "abcd", "a wave file");
    expect(speech_wave(wave("LIST" + number(3, 4) + "abc" + '\0' + plain + "data" + number(4, 4) + "abcd"), sound) && sound.samples == "abcd", "another part before it");
    expect(speech_wave(wave(plain + "data" + number(0xFFFFFFFF, 4) + "abcde"), sound) && sound.samples == "abcd", "a stream of unknown length");
    expect(speech_wave(wave(plain + "data" + number(0, 4)), sound) && sound.samples.empty(), "no sound");
    for (const std::string& wrong : {std::string(), std::string("RIFF"), wave(""), wave(plain), wave("data" + number(4, 4) + "abcd"), wave(format(3, 1, 16000, 32) + "data" + number(4, 4) + "abcd"),
                                     wave(format(1, 3, 16000, 16) + "data" + number(4, 4) + "abcd"), wave(format(1, 1, 7999, 16) + "data" + number(4, 4) + "abcd"),
                                     wave("LIST" + number(0xFFFFFFFF, 4) + plain), wave("fmt " + number(200, 4) + "abc"), wave(plain).substr(0, 30)})
        expect(!speech_wave(wrong, sound), "not a wave file of ours");

    expect(speech_voices({}) == "voices 0\n", "no voices");
    expect(speech_voices({{4, "he-IL", 'm', "Microsoft\tAsaf\n"}}) == "voices 1\n4\the-IL\tm\tMicrosoft Asaf \n", "a voice on its line");
    sound = {22050, 1, "abcd", {{0, 5, 0}, {6, 11, 2}}};
    expect(speech_answer(sound) == "audio 22050 1 2\n0 5 0\n6 11 2\nabcd", "the answer");
    sound.samples.assign(kMostSpeechSamples + 2, '\0');
    expect(speech_answer(sound) == "long", "too much for one answer");

    request = {1, 100, 100, u" one  two\nthree"};
    sound = speech_test_sound(request);
    expect(sound.rate == 16000 && sound.samples.size() == 3 * 4000 * 2 && sound.words.size() == 3 && sound.words[1].start == 6 && sound.words[1].end == 9 &&
           sound.words[2].frame == 8000, "the test source");
    int highest = 0;
    for (size_t at = 0; at + 1 < sound.samples.size(); at += 2) {
        int16_t value = 0;
        std::memcpy(&value, sound.samples.data() + at, 2);
        highest = value > highest ? value : highest;
    }
    expect(highest > 8000 && highest <= 8192, "its level");
    request.rate = 200;
    expect(speech_test_sound(request).samples.size() == 3 * 2000 * 2, "twice as fast");
    if (failures == 0) std::puts("speech: all passed");
    return failures == 0 ? 0 : 1;
}
