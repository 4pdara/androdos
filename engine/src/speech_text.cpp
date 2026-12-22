// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "speech_text.h"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace androdos {
namespace {

// UTF-8 to UTF-16; false when it is not UTF-8.
bool to_utf16(const char* at, const char* end, std::u16string& out) {
    while (at != end) {
        const auto first = static_cast<unsigned char>(*at++);
        if (first < 0x80) {
            out += static_cast<char16_t>(first);
            continue;
        }
        const int more = first >= 0xC2 && first < 0xE0 ? 1 : first >= 0xE0 && first < 0xF0 ? 2 : first >= 0xF0 && first < 0xF5 ? 3 : 0;
        if (more == 0 || end - at < more) return false;
        char32_t value = first & (0x3Fu >> more);
        for (int i = 0; i < more; ++i) {
            const auto next = static_cast<unsigned char>(*at++);
            if ((next & 0xC0) != 0x80) return false;
            value = value << 6 | (next & 0x3Fu);
        }
        if ((more == 2 && value < 0x800) || (more == 3 && value < 0x10000) || (value >= 0xD800 && value < 0xE000) || value > 0x10FFFF) return false;
        if (value < 0x10000) out += static_cast<char16_t>(value);
        else {
            out += static_cast<char16_t>(0xD7C0 + (value >> 10));
            out += static_cast<char16_t>(0xDC00 + (value & 0x3FF));
        }
    }
    return true;
}

uint32_t little(const std::string& file, size_t at, int bytes) {
    uint32_t value = 0;
    for (int i = bytes - 1; i >= 0; --i) value = value << 8 | static_cast<unsigned char>(file[at + static_cast<size_t>(i)]);
    return value;
}

}  // namespace

bool speech_request(const std::string& message, SpeechRequest& request) {
    const size_t line = message.find('\n');
    if (line == std::string::npos || message.compare(0, 4, "say ") != 0) return false;
    const char* at = message.data() + 4;
    const char* const end = message.data() + line;
    unsigned values[3]{};
    for (int i = 0; i < 3; ++i) {
        if (i && (at == end || *at++ != ' ')) return false;
        const auto read = std::from_chars(at, end, values[i]);
        if (read.ec != std::errc{}) return false;
        at = read.ptr;
    }
    if (at != end || values[1] < 10 || values[1] > 1000 || values[2] < 10 || values[2] > 1000) return false;
    request.voice = values[0];
    request.rate = static_cast<int>(values[1]);
    request.pitch = static_cast<int>(values[2]);
    request.text.clear();
    return to_utf16(message.data() + line + 1, message.data() + message.size(), request.text) && request.text.size() <= kLongestSpeech &&
        request.text.find(u'\0') == std::u16string::npos;
}

bool speech_wave(const std::string& file, SpeechSound& sound) {
    if (file.size() < 12 || file.compare(0, 4, "RIFF") != 0 || file.compare(8, 4, "WAVE") != 0) return false;
    bool format = false;
    for (size_t at = 12; file.size() - at >= 8;) {
        const std::string kind = file.substr(at, 4);
        const size_t left = file.size() - at - 8;
        size_t size = little(file, at + 4, 4);
        at += 8;
        if (kind == "fmt ") {
            if (size < 16 || size > left) return false;
            uint32_t code = little(file, at, 2);
            if (code == 0xFFFE && size >= 26) code = little(file, at + 24, 2);  // WAVE_FORMAT_EXTENSIBLE
            sound.channels = little(file, at + 2, 2);
            sound.rate = little(file, at + 4, 4);
            format = code == 1 && little(file, at + 14, 2) == 16 && (sound.channels == 1 || sound.channels == 2) && sound.rate >= 8000 && sound.rate <= 48000;
            if (!format) return false;
        } else if (kind == "data") {
            if (!format) return false;
            size = std::min(size, left);  // a file written as a stream may not know it
            sound.samples = file.substr(at, size - size % (2 * sound.channels));
            return true;
        }
        if (size >= left) return false;
        at += size + (size & 1);
        if (at > file.size()) return false;
    }
    return false;
}

std::string speech_voices(const std::vector<SpeechVoice>& voices) {
    std::string text = "voices " + std::to_string(voices.size()) + "\n";
    for (const auto& voice : voices) {
        std::string name = voice.name.substr(0, 200);
        std::replace_if(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; }, ' ');
        text += std::to_string(voice.number) + "\t" + voice.language + "\t" + voice.gender + "\t" + name + "\n";
    }
    return text;
}

std::string speech_answer(const SpeechSound& sound) {
    if (sound.samples.size() > kMostSpeechSamples) return "long";
    std::string text = "audio " + std::to_string(sound.rate) + " " + std::to_string(sound.channels) + " " + std::to_string(sound.words.size()) + "\n";
    for (const auto& word : sound.words)
        text += std::to_string(word.start) + " " + std::to_string(word.end) + " " + std::to_string(word.frame) + "\n";
    return text + sound.samples;
}

std::vector<SpeechVoice> speech_test_voices() {
    return {{1, "en-US", 'f', "AndroDos Test English"}, {2, "he-IL", 'm', "AndroDos Test Hebrew"}};
}

SpeechSound speech_test_sound(const SpeechRequest& request) {
    SpeechSound sound{16000, 1, {}, {}};
    const auto frames = [&](int milliseconds) { return static_cast<size_t>(16 * milliseconds * 100 / request.rate); };
    const double step = 2 * 3.14159265358979323846 * 440 * request.pitch / 100 / 16000;
    const auto space = [](char16_t c) { return c == u' ' || (c >= 9 && c <= 13) || c == 0xA0; };
    for (size_t at = 0; at < request.text.size();) {
        if (space(request.text[at])) {
            ++at;
            continue;
        }
        const size_t start = at;
        while (at < request.text.size() && !space(request.text[at])) ++at;
        sound.words.push_back({static_cast<uint32_t>(start), static_cast<uint32_t>(at), static_cast<uint32_t>(sound.samples.size() / 2)});
        for (size_t i = 0; i < frames(200); ++i) {
            const auto value = static_cast<int16_t>(std::lround(8192 * std::sin(step * static_cast<double>(i))));
            sound.samples += static_cast<char>(value & 0xFF);
            sound.samples += static_cast<char>((value >> 8) & 0xFF);
        }
        sound.samples.append(2 * frames(50), '\0');
        if (sound.samples.size() > kMostSpeechSamples) break;
    }
    return sound;
}

}  // namespace androdos
