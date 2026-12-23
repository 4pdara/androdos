// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The PC's microphone for an app (art/framework/MEDIA-HOST.md, "The
// microphone"), outside the AppContainer.
//
// What the app can do: write requests of 32 bytes (every field is checked,
// microphone_protocol.h) and read the answers, read the section and wait on
// one event. A recording starts only when device_usable() says that the user
// allowed this app the microphone; it is asked again for every start. Windows
// converts the default capture device's sound to what the app asked for
// (shared mode); this file writes it to the recording's ring and counts it. The sound is
// kept nowhere else and is not logged, only the numbers of frames are.
//
// A device that goes away (unplugged, disabled) is followed by silence at the
// same pace, so that the app's clock goes on, and by Windows' default device
// as soon as there is one, as an Android device routes a recording again.
#include "microphone.h"
#include "device_access.h"
#include <objbase.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <syncstream>

namespace androdos {
using namespace microphone;

namespace {

constexpr DWORD kPeriod = 10;          // ms between two writes of the tone or of silence
constexpr DWORD kReopen = 500;         // ms between two tries for a device after one went away
constexpr int64_t kNoSound = 5;        // seconds without any packet: the device is gone
constexpr REFERENCE_TIME kBuffer = 1000000;  // 100 ms, in 100 ns

int64_t ticks_now() {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return now.QuadPart;
}
int64_t ticks_per_second() {
    static const int64_t value = [] {
        LARGE_INTEGER frequency{};
        QueryPerformanceFrequency(&frequency);
        return frequency.QuadPart;
    }();
    return value;
}

template <typename T>
void release(T*& object) {
    if (object) object->Release();
    object = nullptr;
}

IMMDevice* default_device(uint32_t use) {
    IMMDeviceEnumerator* devices = nullptr;
    IMMDevice* device = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&devices))) &&
        FAILED(devices->GetDefaultAudioEndpoint(eCapture, use == kCall ? eCommunications : eConsole, &device)))
        device = nullptr;
    release(devices);
    return device;
}

// Windows' default capture device, open in shared mode in the app's format.
class Capture {
public:
    Capture() : ready_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {}
    ~Capture() {
        close();
        if (ready_) CloseHandle(ready_);
    }
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;
    HANDLE ready() const { return ready_; }
    IAudioCaptureClient* sound() const { return sound_; }
    HRESULT open(const Request& request) {
        close();
        IMMDevice* device = default_device(request.use);
        if (!device) return AUDCLNT_E_DEVICE_INVALIDATED;
        HRESULT result = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client_));
        release(device);
        if (SUCCEEDED(result) && request.use == kCall) {
            // A call: Windows' own processing for calls (echo, noise), where the device has it.
            IAudioClient2* call = nullptr;
            if (SUCCEEDED(client_->QueryInterface(__uuidof(IAudioClient2), reinterpret_cast<void**>(&call)))) {
                AudioClientProperties properties{};
                properties.cbSize = sizeof(properties);
                properties.eCategory = AudioCategory_Communications;
                call->SetClientProperties(&properties);
                release(call);
            }
        }
        WAVEFORMATEX format{};
        format.wFormatTag = static_cast<WORD>(request.sample == kFloat ? WAVE_FORMAT_IEEE_FLOAT : WAVE_FORMAT_PCM);
        format.nChannels = static_cast<WORD>(request.channels);
        format.nSamplesPerSec = request.rate;
        format.nBlockAlign = static_cast<WORD>(frame_bytes(request.channels, request.sample));
        format.wBitsPerSample = static_cast<WORD>(format.nBlockAlign / request.channels * 8);
        format.nAvgBytesPerSec = request.rate * format.nBlockAlign;
        if (SUCCEEDED(result))
            result = client_->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                         AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, kBuffer, 0, &format, nullptr);
        if (SUCCEEDED(result)) result = client_->SetEventHandle(ready_);
        if (SUCCEEDED(result)) result = client_->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&sound_));
        if (SUCCEEDED(result)) result = client_->Start();
        if (FAILED(result)) close();
        return result;
    }
    void close() {
        if (client_) client_->Stop();
        release(sound_);
        release(client_);
    }

private:
    HANDLE ready_ = nullptr;
    IAudioClient* client_ = nullptr;
    IAudioCaptureClient* sound_ = nullptr;
};

Status status_of(HRESULT result) {
    if (SUCCEEDED(result)) return kOk;
    if (result == E_ACCESSDENIED) return kBlocked;
    return result == AUDCLNT_E_DEVICE_INVALIDATED ? kNoDevice : kFailed;
}

std::string hex(HRESULT result) {
    char text[11]{};
    std::snprintf(text, sizeof(text), "0x%08lx", static_cast<unsigned long>(result));
    return text;
}

// All of a pipe message, or false when the other end is gone.
bool read_all(HANDLE pipe, void* data, DWORD size) {
    auto* at = static_cast<uint8_t*>(data);
    for (DWORD count = 0; size; at += count, size -= count)
        if (!ReadFile(pipe, at, size, &count, nullptr) || !count) return false;
    return true;
}

}  // namespace

MicrophoneBroker::MicrophoneBroker(std::filesystem::path home) : home_(std::move(home)) {
    wchar_t text[3]{};
    test_ = GetEnvironmentVariableW(L"ANDRODOS_MICROPHONE_TEST", text, 3) == 1 && (text[0] == L'1' || text[0] == L'2');
    beat_ = test_ && text[0] == L'2';
    HANDLE their_requests = nullptr, their_answers = nullptr;
    const HANDLE self = GetCurrentProcess();
    section_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, static_cast<DWORD>(kSectionBytes), nullptr);
    if (section_) view_ = static_cast<uint8_t*>(MapViewOfFile(section_, FILE_MAP_WRITE, 0, 0, kSectionBytes));
    data_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    // The app may write requests, read answers, read the sound and wait: nothing else.
    bool made = section_ && view_ && data_ && CreatePipe(&requests_, &their_requests, nullptr, 0) && CreatePipe(&their_answers, &answers_, nullptr, 0) &&
        DuplicateHandle(self, their_requests, self, &child_requests_, 0, TRUE, DUPLICATE_SAME_ACCESS) &&
        DuplicateHandle(self, their_answers, self, &child_answers_, 0, TRUE, DUPLICATE_SAME_ACCESS) &&
        DuplicateHandle(self, section_, self, &child_section_, FILE_MAP_READ, TRUE, 0) &&
        DuplicateHandle(self, data_, self, &child_data_, SYNCHRONIZE, TRUE, 0);
    for (Stream& stream : streams_) {
        stream.stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        stream.opened = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        made = made && stream.stop && stream.opened;
    }
    const DWORD error = GetLastError();
    for (HANDLE h : {their_requests, their_answers})
        if (h) CloseHandle(h);
    if (made) return;
    close_handles();
    throw std::runtime_error("Microphone channel: " + std::to_string(error));
}

MicrophoneBroker::~MicrophoneBroker() {
    finish();
    if (!thread_.joinable()) close_handles();  // a thread that would not stop still uses them
}

void MicrophoneBroker::close_handles() {
    if (view_) UnmapViewOfFile(view_);
    view_ = nullptr;
    for (HANDLE* h : {&requests_, &answers_, &section_, &data_, &child_requests_, &child_answers_, &child_section_, &child_data_}) {
        if (*h) CloseHandle(*h);
        *h = nullptr;
    }
    for (Stream& stream : streams_) {
        for (HANDLE* h : {&stream.stop, &stream.opened}) {
            if (*h) CloseHandle(*h);
            *h = nullptr;
        }
    }
}

std::vector<std::wstring> MicrophoneBroker::environment() const {
    std::wstring text = L"ANDRODOS_MICROPHONE=";
    for (HANDLE h : handles_for_child()) text += (text.back() == L'=' ? L"" : L",") + std::to_wstring(reinterpret_cast<uintptr_t>(h));
    return {text};
}

void MicrophoneBroker::start() {
    for (HANDLE* h : {&child_requests_, &child_answers_, &child_section_, &child_data_}) {
        CloseHandle(*h);
        *h = nullptr;
    }
    thread_ = std::thread([this] { serve(); });
}

void MicrophoneBroker::finish() {
    if (finished_.exchange(true) || !thread_.joinable()) return;
    // The app is gone, so the read ends by itself; the recordings end with it (serve).
    const HANDLE thread = reinterpret_cast<HANDLE>(thread_.native_handle());
    for (int attempt = 0; attempt < 200 && WaitForSingleObject(thread, 50) == WAIT_TIMEOUT; ++attempt) CancelSynchronousIo(thread);
    if (WaitForSingleObject(thread, 0) == WAIT_OBJECT_0) thread_.join();
    else std::osyncstream(std::cerr) << "ANDRODOS_MICROPHONE stop=late\n";
}

void MicrophoneBroker::serve() {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Request request{};
    while (!finished_ && read_all(requests_, &request, sizeof(request))) {
        const Answer reply = answer(request);
        DWORD written = 0;
        if (reply.status == kBadRequest || !WriteFile(answers_, &reply, sizeof(reply), &written, nullptr) || written != sizeof(reply)) break;
    }
    for (uint32_t i = 0; i < kStreams; ++i) stop(i);
    if (SUCCEEDED(com)) CoUninitialize();
}

Answer MicrophoneBroker::answer(const Request& request) {
    Answer reply{kMagic, kOk, 0, 0};
    if (!valid(request)) {
        std::osyncstream(std::cerr) << "ANDRODOS_MICROPHONE request=invalid\n";
        reply.status = kBadRequest;  // and no more requests are read
        return reply;
    }
    if (request.command == kInfo) {
        IMMDevice* device = test_ ? nullptr : default_device(kGeneral);
        reply.present = test_ || device ? 1 : 0;
        release(device);
        return reply;
    }
    stop(request.stream);
    if (request.command == kStop) return reply;
    Stream& stream = streams_[request.stream];
    // A recorder that starts its next file goes on with one recording.
    if (!device_usable(home_, Device::Microphone, used_ && GetTickCount64() - used_ < 3000)) reply.status = kNotAllowed;
    else {
        reply.generation = ++generation_;
        ResetEvent(stream.stop);
        ResetEvent(stream.opened);
        stream.thread = std::thread([this, index = request.stream, request] { record(index, request); });
        WaitForSingleObject(stream.opened, INFINITE);
        reply.status = stream.status;
        if (reply.status != kOk) stream.thread.join();
        else used_ = GetTickCount64();
    }
    std::osyncstream(std::cerr) << "ANDRODOS_MICROPHONE start stream=" << request.stream << " rate=" << request.rate << " channels=" << request.channels
              << " sample=" << (request.sample == kFloat ? "float" : "pcm16") << " source=" << (test_ ? "tone" : "device") << " answer="
              << (reply.status == kOk ? "ok" : reply.status == kNotAllowed ? "not-allowed" : reply.status == kNoDevice ? "no-device"
                  : reply.status == kBlocked ? "blocked-by-windows" : "failed") << "\n";
    return reply;
}

void MicrophoneBroker::stop(uint32_t index) {
    Stream& stream = streams_[index];
    if (!stream.thread.joinable()) return;
    SetEvent(stream.stop);
    stream.thread.join();
    used_ = GetTickCount64();
}

// One recording, from its start to its stop, on a thread of its own.
void MicrophoneBroker::record(uint32_t index, Request request) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    Stream& stream = streams_[index];
    auto& header = *reinterpret_cast<StreamHeader*>(view_ + header_offset(index));
    uint8_t* const ring = view_ + ring_offset(index);
    const size_t frame = frame_bytes(request.channels, request.sample);
    const int64_t second = ticks_per_second();
    uint64_t frames = 0, silent = 0;
    unsigned lost = 0;
    {
        Capture capture;
        const HRESULT result = test_ ? S_OK : capture.open(request);
        stream.status = status_of(result);
        if (FAILED(result) && result != AUDCLNT_E_DEVICE_INVALIDATED)
            std::osyncstream(std::cerr) << "ANDRODOS_MICROPHONE open error=" << hex(result) << "\n";
        if (SUCCEEDED(result)) {
            // An empty recording of this generation before the app hears of it.
            header.sequence.fetch_add(1);
            header.frames.store(0);
            header.ticks.store(ticks_now());
            header.generation.store(generation_);
            header.running.store(1);
            header.sequence.fetch_add(1);
        }
        SetEvent(stream.opened);
        // The tone, and silence without a device, keep the pace of the clock from here.
        int64_t origin = ticks_now(), heard = origin, tried = origin, asked = origin;
        bool allowed = true;
        uint64_t paced = 0;
        std::vector<uint8_t> block;
        const HANDLE waits[2] = {stream.stop, capture.ready()};
        while (SUCCEEDED(result)) {
            // The user may take the permission back while the app records: silence
            // from then on, and the device closed, as Android silences such a recording.
            if (const int64_t now = ticks_now(); now - asked > second) {
                asked = now;
                const bool was = allowed;
                allowed = device_usable(home_, Device::Microphone, true);
                used_ = GetTickCount64();
                if (was != allowed) std::osyncstream(std::cerr) << "ANDRODOS_MICROPHONE stream=" << index << (allowed ? " allowed=again\n" : " allowed=withdrawn\n");
                if (!allowed && capture.sound()) {
                    capture.close();
                    origin = tried = now;
                    paced = 0;
                }
            }
            const bool device = capture.sound() != nullptr;
            const DWORD woke = WaitForMultipleObjects(device ? 2 : 1, waits, FALSE, device ? 100 : kPeriod);
            if (woke == WAIT_OBJECT_0 || woke == WAIT_FAILED) break;
            const uint64_t before = frames;
            int64_t last = ticks_now();
            if (device) {
                UINT32 waiting = 0;
                HRESULT step = S_OK;
                while (SUCCEEDED(step = capture.sound()->GetNextPacketSize(&waiting)) && waiting) {
                    BYTE* sound = nullptr;
                    UINT32 count = 0;
                    DWORD flags = 0;
                    if (FAILED(step = capture.sound()->GetBuffer(&sound, &count, &flags, nullptr, nullptr))) break;
                    const bool silence = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
                    ring_write(ring, frames, silence ? nullptr : sound, count, frame);
                    frames += count;
                    if (silence) silent += count;
                    if (FAILED(step = capture.sound()->ReleaseBuffer(count))) break;
                }
                if (frames != before) heard = last;
                if (FAILED(step) || last - heard > kNoSound * second) {
                    capture.close();
                    ++lost;
                    origin = tried = last;
                    paced = 0;
                    std::osyncstream(std::cerr) << "ANDRODOS_MICROPHONE lost stream=" << index << " result=" << hex(step) << "\n";
                }
            } else {
                const uint64_t due = static_cast<uint64_t>(static_cast<double>(last - origin) * request.rate / static_cast<double>(second));
                const uint64_t count = std::min<uint64_t>(due > paced ? due - paced : 0, request.rate);
                if (test_ && allowed) {
                    block.resize(static_cast<size_t>(count) * frame);
                    for (uint64_t i = 0; i < count; ++i) {
                        const bool rests = beat_ && tone_rests(origin + static_cast<int64_t>(paced + i) * second / request.rate, second);
                        for (uint32_t c = 0; c < request.channels; ++c) {
                            const double value = rests ? 0.0 : tone(frames + i, request.rate, c);
                            const size_t at = static_cast<size_t>(i * request.channels + c);
                            if (request.sample == kFloat) reinterpret_cast<float*>(block.data())[at] = static_cast<float>(value);
                            else reinterpret_cast<int16_t*>(block.data())[at] = static_cast<int16_t>(std::lrint(value * 32768));
                        }
                    }
                    ring_write(ring, frames, block.data(), count, frame);
                } else {
                    ring_write(ring, frames, nullptr, count, frame);
                    silent += count;
                }
                frames += count;
                paced = due;
                if (!test_ && allowed && last - tried > static_cast<int64_t>(kReopen) * second / 1000) {
                    tried = last;
                    if (SUCCEEDED(capture.open(request))) heard = last;
                }
            }
            if (frames != before) {
                publish(header, frames, last);
                SetEvent(data_);
            }
        }
    }  // the device is closed here
    if (stream.status == kOk) {
        header.running.store(0);
        std::osyncstream(std::cerr) << "ANDRODOS_MICROPHONE stop stream=" << index << " frames=" << frames << " silent=" << silent << " lost=" << lost << "\n";
    }
    if (SUCCEEDED(com)) CoUninitialize();
}

}  // namespace androdos
