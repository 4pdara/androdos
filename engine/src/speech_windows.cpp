// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The voices of this PC (art/framework/SPEECH-HOST.md): those of
// Windows.Media.SpeechSynthesis, which Windows installs with a language, and,
// for languages that has no voice for, those of SAPI 5, the older interface
// other makers' voices use too. Both make the sound on this PC, in this process.
#include "speech.h"
#include <objbase.h>
#include <sapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Core.h>
#include <winrt/Windows.Media.SpeechSynthesis.h>
#include <winrt/Windows.Storage.Streams.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <iostream>
#include <map>
#include <syncstream>
#include <thread>

namespace androdos {
namespace {

namespace speech = winrt::Windows::Media::SpeechSynthesis;
using winrt::Windows::Foundation::AsyncStatus;

constexpr auto kLongestWait = std::chrono::seconds(60);
constexpr uint32_t kSapiRate = 22050;

std::string to_utf8(const wchar_t* text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    std::string out(size > 1 ? static_cast<size_t>(size) : 0, '\0');
    if (size > 1) {
        WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
        out.pop_back();
    }
    return out;
}

std::string primary(const std::string& language) { return language.substr(0, language.find('-')); }

// Whether an operation completed: not when it failed, took too long or stop became true. Its
// status is asked: wait_for of C++/WinRT sets the operation's one completion handler, and a
// second call fails (E_ILLEGAL_DELEGATE_ASSIGNMENT), so a text that took Windows more than one
// wait was never spoken.
template <typename Operation>
bool finished(const Operation& operation, const std::atomic<bool>& stop) {
    const auto end = std::chrono::steady_clock::now() + kLongestWait;
    for (;;) {
        const AsyncStatus status = operation.Status();
        if (status == AsyncStatus::Completed) return true;
        if (status != AsyncStatus::Started) return false;
        if (stop || std::chrono::steady_clock::now() >= end) {
            operation.Cancel();
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

// A value of a voice's attributes; empty without it.
std::wstring attribute(ISpDataKey* attributes, const wchar_t* name) {
    wchar_t* text = nullptr;
    if (FAILED(attributes->GetStringValue(name, &text)) || !text) return {};
    std::wstring value = text;
    CoTaskMemFree(text);
    return value;
}

class WindowsSpeech final : public SpeechSource {
public:
    WindowsSpeech() {
        // Every thread of this process that has no apartment is in the MTA.
        static const HRESULT ready = [] { CO_MTA_USAGE_COOKIE cookie{}; return CoIncrementMTAUsage(&cookie); }();
        static_cast<void>(ready);
    }

    std::vector<SpeechVoice> voices() override {
        std::vector<SpeechVoice> found;
        try {
            windows(found);
        } catch (const winrt::hresult_error& error) {
            told("windows", error.code());
        }
        windows_count_ = found.size();
        sapi(found);
        sapi_count_ = found.size() - windows_count_;
        return found;
    }

    bool say(const SpeechRequest& request, SpeechSound& sound, const std::atomic<bool>& stop) override {
        if (const auto voice = windows_.find(request.voice); voice != windows_.end()) {
            try {
                return windows_say(voice->second, request, sound, stop);
            } catch (const winrt::hresult_error& error) {
                told("say", error.code());
                synthesizer_ = nullptr;
                return false;
            }
        }
        const auto voice = sapi_.find(request.voice);
        return voice != sapi_.end() && sapi_say(voice->second.get(), request, sound, stop);
    }

    std::string kinds() const override { return "windows=" + std::to_string(windows_count_) + " sapi=" + std::to_string(sapi_count_); }

private:
    static void told(const char* what, HRESULT error) {
        std::osyncstream(std::cerr) << "ANDRODOS_SPEECH " << what << " error=0x" << std::hex << static_cast<uint32_t>(error) << "\n";
    }

    unsigned number(const std::wstring& id) { return numbers_.try_emplace(id, static_cast<unsigned>(numbers_.size() + 1)).first->second; }

    void windows(std::vector<SpeechVoice>& found) {
        std::wstring preferred;
        if (const auto voice = speech::SpeechSynthesizer::DefaultVoice()) preferred = voice.Id();
        for (const auto& voice : speech::SpeechSynthesizer::AllVoices()) {
            const std::wstring id(voice.Id());
            const unsigned key = number(L"w:" + id);
            windows_.insert_or_assign(key, voice);
            const SpeechVoice entry{key, winrt::to_string(voice.Language()), voice.Gender() == speech::VoiceGender::Male ? 'm' : 'f',
                                    winrt::to_string(voice.DisplayName())};
            found.insert(id == preferred ? found.begin() : found.end(), entry);
        }
    }

    bool windows_say(const speech::VoiceInformation& voice, const SpeechRequest& request, SpeechSound& sound, const std::atomic<bool>& stop) {
        if (!synthesizer_) {
            synthesizer_ = speech::SpeechSynthesizer();
            const auto options = synthesizer_.Options();
            options.IncludeWordBoundaryMetadata(true);
            // Windows adds most of a second of silence to every text otherwise.
            try { options.AppendedSilence(speech::SpeechAppendedSilence::Min); } catch (const winrt::hresult_error&) {}  // before Windows 10 1809
        }
        synthesizer_.Voice(voice);
        const auto options = synthesizer_.Options();
        options.SpeakingRate(std::clamp(request.rate / 100.0, 0.5, 6.0));
        options.AudioPitch(std::clamp(request.pitch / 100.0, 0.0, 2.0));
        const auto making = synthesizer_.SynthesizeTextToStreamAsync(winrt::hstring(reinterpret_cast<const wchar_t*>(request.text.data()),
                                                                                    static_cast<uint32_t>(request.text.size())));
        if (!finished(making, stop)) return false;
        const auto stream = making.GetResults();
        const uint64_t size = stream.Size();
        if (size > 4 * kMostSpeechSamples) return false;
        const winrt::Windows::Storage::Streams::DataReader reader(stream.GetInputStreamAt(0));
        const auto loading = reader.LoadAsync(static_cast<uint32_t>(size));
        if (!finished(loading, stop)) return false;
        std::string file(reader.UnconsumedBufferLength(), '\0');
        reader.ReadBytes(winrt::array_view<uint8_t>(reinterpret_cast<uint8_t*>(file.data()), static_cast<uint32_t>(file.size())));
        if (!speech_wave(file, sound)) return false;
        try {
            words(stream, request.text.size(), sound);
        } catch (const winrt::hresult_error&) {
            sound.words.clear();  // the sound is whole without them
        }
        return true;
    }

    static void words(const speech::SpeechSynthesisStream& stream, size_t length, SpeechSound& sound) {
        for (const auto& track : stream.TimedMetadataTracks()) {
            if (track.Id() != L"SpeechWord") continue;
            for (const auto& cue : track.Cues()) {
                const auto word = cue.try_as<winrt::Windows::Media::Core::SpeechCue>();
                if (!word || !word.StartPositionInInput() || !word.EndPositionInInput()) continue;
                const int start = word.StartPositionInInput().Value(), last = word.EndPositionInInput().Value();
                const auto frame = std::chrono::duration<double>(word.StartTime()).count() * sound.rate;
                if (start < 0 || last < start || static_cast<size_t>(last) >= length || frame < 0 || frame >= static_cast<double>(sound.samples.size()) / 2) continue;
                sound.words.push_back({static_cast<uint32_t>(start), static_cast<uint32_t>(last) + 1, static_cast<uint32_t>(frame)});
            }
        }
    }

    // The languages Windows' own voices have are left out.
    void sapi(std::vector<SpeechVoice>& found) {
        const size_t own = found.size();
        winrt::com_ptr<ISpObjectTokenCategory> category;
        winrt::com_ptr<IEnumSpObjectTokens> tokens;
        ULONG count = 0;
        HRESULT result = CoCreateInstance(__uuidof(SpObjectTokenCategory), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(category.put()));
        if (SUCCEEDED(result)) result = category->SetId(SPCAT_VOICES, FALSE);
        if (SUCCEEDED(result)) result = category->EnumTokens(nullptr, nullptr, tokens.put());
        if (SUCCEEDED(result)) result = tokens->GetCount(&count);
        if (FAILED(result)) {
            if (own == 0) told("sapi", result);
            return;
        }
        std::wstring preferred;
        if (wchar_t* text = nullptr; SUCCEEDED(category->GetDefaultTokenId(&text)) && text) {
            preferred = text;
            CoTaskMemFree(text);
        }
        for (ULONG i = 0; i < count; ++i) {
            winrt::com_ptr<ISpObjectToken> token;
            winrt::com_ptr<ISpDataKey> attributes;
            wchar_t* text = nullptr;
            if (FAILED(tokens->Item(i, token.put())) || FAILED(token->OpenKey(L"Attributes", attributes.put())) || FAILED(token->GetId(&text)) || !text) continue;
            const std::wstring id = text;
            CoTaskMemFree(text);
            // "409;9": the first is the voice's own language.
            const unsigned long language = std::wcstoul(attribute(attributes.get(), L"Language").c_str(), nullptr, 16);
            wchar_t tag[LOCALE_NAME_MAX_LENGTH]{};
            if (language == 0 || language > 0xFFFF || !LCIDToLocaleName(MAKELCID(language, SORT_DEFAULT), tag, LOCALE_NAME_MAX_LENGTH, 0) || !tag[0]) continue;
            SpeechVoice entry{0, to_utf8(tag), '-', to_utf8(attribute(attributes.get(), L"Name").c_str())};
            if (std::any_of(found.begin(), found.begin() + static_cast<ptrdiff_t>(own), [&](const SpeechVoice& v) { return primary(v.language) == primary(entry.language); }))
                continue;
            const std::wstring gender = attribute(attributes.get(), L"Gender");
            entry.gender = gender == L"Male" ? 'm' : gender == L"Female" ? 'f' : '-';
            entry.number = number(L"s:" + id);
            sapi_.insert_or_assign(entry.number, token);
            found.insert(id == preferred ? found.begin() + static_cast<ptrdiff_t>(own) : found.end(), entry);
        }
    }

    // As plain text; SAPI has no pitch for that.
    static bool sapi_say(ISpObjectToken* token, const SpeechRequest& request, SpeechSound& sound, const std::atomic<bool>& stop) {
        winrt::com_ptr<ISpVoice> voice;
        winrt::com_ptr<ISpStream> stream;
        winrt::com_ptr<IStream> memory;
        WAVEFORMATEX format{WAVE_FORMAT_PCM, 1, kSapiRate, kSapiRate * 2, 2, 16, 0};
        constexpr GUID kWaveFormat{0xC31ADBAE, 0x527F, 0x4FF5, {0xA2, 0x30, 0xF6, 0x2B, 0xB6, 0x1F, 0xF7, 0x0C}};  // SPDFID_WaveFormatEx
        // Its scale: 10 is three times as fast, -10 a third.
        const long rate = std::clamp(std::lround(10 * std::log(request.rate / 100.0) / std::log(3.0)), -10L, 10L);
        std::wstring text(request.text.begin(), request.text.end());
        HRESULT result = CoCreateInstance(__uuidof(SpVoice), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(voice.put()));
        if (SUCCEEDED(result)) result = voice->SetVoice(token);
        if (SUCCEEDED(result)) result = CoCreateInstance(__uuidof(SpStream), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(stream.put()));
        if (SUCCEEDED(result)) result = CreateStreamOnHGlobal(nullptr, TRUE, memory.put());
        if (SUCCEEDED(result)) result = stream->SetBaseStream(memory.get(), kWaveFormat, &format);
        if (SUCCEEDED(result)) result = voice->SetOutput(stream.get(), TRUE);
        if (SUCCEEDED(result)) result = voice->SetRate(rate);
        if (SUCCEEDED(result)) result = voice->Speak(text.c_str(), SPF_ASYNC | SPF_IS_NOT_XML, nullptr);
        if (SUCCEEDED(result)) {
            const auto end = std::chrono::steady_clock::now() + kLongestWait;
            while ((result = voice->WaitUntilDone(100)) == S_FALSE && !stop && std::chrono::steady_clock::now() < end) {}
            if (result != S_OK) voice->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
        }
        STATSTG size{};
        if (result == S_OK) result = memory->Stat(&size, STATFLAG_NONAME);
        if (result != S_OK || size.cbSize.QuadPart > 4 * kMostSpeechSamples) {
            if (result != S_OK) told("sapi-say", result);
            return false;
        }
        sound = {kSapiRate, 1, std::string(static_cast<size_t>(size.cbSize.QuadPart & ~1ull), '\0'), {}};
        ULONG count = 0;
        return SUCCEEDED(memory->Seek({}, STREAM_SEEK_SET, nullptr)) &&
            SUCCEEDED(memory->Read(sound.samples.data(), static_cast<ULONG>(sound.samples.size()), &count)) && count == sound.samples.size();
    }

    std::map<std::wstring, unsigned> numbers_;
    std::map<unsigned, speech::VoiceInformation> windows_;
    std::map<unsigned, winrt::com_ptr<ISpObjectToken>> sapi_;
    speech::SpeechSynthesizer synthesizer_{nullptr};
    size_t windows_count_ = 0, sapi_count_ = 0;
};

}  // namespace

std::unique_ptr<SpeechSource> windows_speech() { return std::make_unique<WindowsSpeech>(); }

}  // namespace androdos
