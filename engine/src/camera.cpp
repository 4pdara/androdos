// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The PC's webcam for an app (art/framework/CAMERA-HOST.md), outside the
// AppContainer.
//
// The app writes one line and reads one line, in turn:
//   cameras                     -> cameras <n>   (0 or 1; opens nothing)
//   open <width> <height> <fps> -> opened <width> <height> <fps> <section> <event>
//                                | denied | none | busy | blocked | failed
//   close                       -> closed
// denied: the user did not allow this app the camera. The decision is read again
// every second while it is open. When it was taken back the webcam closes and the
// app gets black pictures, as Android gives an app whose camera access the user
// blocks; when it is given again the webcam opens again and its pictures go on.
// blocked: Windows' own privacy setting keeps desktop programs from the camera.
// Every byte of a request is untrusted: a line is at most 64 bytes and a size
// must pass valid_size. The pictures go one way, into a section the app may only
// read; the webcam's own format, stride and size never reach the app, which
// always gets the size it asked for. No picture is written to a file or a log.
// The user can put a picture of theirs in the webcam's place, for one app: while
// camera-picture.bin is there (camera_frame.h) the app gets it, no webcam is
// opened, and the user's decision about the camera counts all the same.
#include "camera.h"
#include "camera_frame.h"
#include "device_access.h"
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <objbase.h>
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <syncstream>
#include <type_traits>

namespace androdos {
namespace {

using camera::Header;
using camera::Open;

constexpr size_t kLongestLine = 64;
constexpr DWORD kFirstPictureMs = 15000;  // some webcams need seconds to start
constexpr DWORD kDecisionMs = 1000;  // between two looks at the user's decision while the webcam is open
constexpr DWORD kStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

template <typename T>
struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() { reset(); }
    void reset() { if (p) { p->Release(); p = nullptr; } }
    T* operator->() const { return p; }
    T** out() { reset(); return &p; }
};

// Media Foundation, loaded when an app first asks about a camera: Windows N
// has none until its Media Feature Pack is installed, and there is no camera
// then.
struct MediaFoundation {
    decltype(&::MFStartup) startup = nullptr;
    decltype(&::MFShutdown) shutdown = nullptr;
    decltype(&::MFCreateAttributes) attributes = nullptr;
    decltype(&::MFCreateMediaType) media_type = nullptr;
    decltype(&::MFEnumDeviceSources) devices = nullptr;
    decltype(&::MFCreateSourceReaderFromMediaSource) reader = nullptr;
    bool ready = false;
};
const MediaFoundation& media_foundation() {
    static const MediaFoundation loaded = [] {
        MediaFoundation mf;
        const HMODULE platform = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        const HMODULE core = LoadLibraryExW(L"mf.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        const HMODULE reading = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!platform || !core || !reading) return mf;
        const auto find = [](HMODULE module, const char* name, auto& function) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(reinterpret_cast<void*>(GetProcAddress(module, name)));
            return function != nullptr;
        };
        mf.ready = find(platform, "MFStartup", mf.startup) && find(platform, "MFShutdown", mf.shutdown) &&
            find(platform, "MFCreateAttributes", mf.attributes) && find(platform, "MFCreateMediaType", mf.media_type) &&
            find(core, "MFEnumDeviceSources", mf.devices) && find(reading, "MFCreateSourceReaderFromMediaSource", mf.reader);
        return mf;
    }();
    return loaded;
}

// COM and Media Foundation for one thread's use of a webcam.
struct Session {
    HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED), started = E_NOTIMPL;
    Session() { if (media_foundation().ready) started = media_foundation().startup(MF_VERSION, MFSTARTUP_NOSOCKET); }
    ~Session() {
        if (SUCCEEDED(started)) media_foundation().shutdown();
        if (SUCCEEDED(com)) CoUninitialize();
    }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
};

// The webcams Windows lists; opens none of them.
struct Devices {
    IMFActivate** list = nullptr;
    UINT32 count = 0;
    Devices() {
        Com<IMFAttributes> what;
        if (FAILED(media_foundation().attributes(what.out(), 1)) ||
            FAILED(what->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID)) ||
            FAILED(media_foundation().devices(what.p, &list, &count))) {
            list = nullptr;
            count = 0;
        }
    }
    ~Devices() {
        for (UINT32 i = 0; i < count; ++i) list[i]->Release();
        CoTaskMemFree(list);
    }
    Devices(const Devices&) = delete;
    Devices& operator=(const Devices&) = delete;
};

// QueryPerformanceCounter in nanoseconds, as the app's C runtime has CLOCK_MONOTONIC.
int64_t now_ns() {
    LARGE_INTEGER frequency{}, now{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&now);
    const int64_t f = frequency.QuadPart > 0 ? frequency.QuadPart : 1;
    return now.QuadPart / f * 1000000000 + (now.QuadPart % f * 1000000000 + f / 2) / f;
}

const char* reason(HRESULT error) {
    if (error == E_ACCESSDENIED) return "blocked";
    if (error == MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED || error == MF_E_HW_MFT_FAILED_START_STREAMING || error == HRESULT_FROM_WIN32(ERROR_BUSY) ||
        error == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION))
        return "busy";
    return "failed";
}

// When the user's own picture was put in the webcam's place; 0 without one.
uint64_t still_time(const std::filesystem::path& home) {
    WIN32_FILE_ATTRIBUTE_DATA about{};
    if (!GetFileAttributesExW((home / L"camera-picture.bin").c_str(), GetFileExInfoStandard, &about) || (about.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return 0;
    return static_cast<uint64_t>(about.ftLastWriteTime.dwHighDateTime) << 32 | about.ftLastWriteTime.dwLowDateTime;
}
std::vector<uint8_t> read_still(const std::filesystem::path& home) {
    std::vector<uint8_t> data;
    const HANDLE file = CreateFileW((home / L"camera-picture.bin").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return data;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= static_cast<LONGLONG>(camera::kMostStillBytes)) {
        data.resize(static_cast<size_t>(size.QuadPart));
        DWORD count = 0;
        if (!ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &count, nullptr) || count != data.size()) data.clear();
    }
    CloseHandle(file);
    return data;
}

// One opened webcam.
struct Webcam {
    Com<IMFMediaSource> source;
    Com<IMFSourceReader> reader;
    UINT32 width = 0, height = 0;
    LONG stride = 0;  // of a picture without its own pitch
    ~Webcam() {
        reader.reset();
        if (source.p) source->Shutdown();
    }

    HRESULT open(IMFActivate* device, const Open& want) {
        HRESULT hr = device->ActivateObject(IID_PPV_ARGS(source.out()));
        if (FAILED(hr)) return hr;
        Com<IMFAttributes> options;
        hr = media_foundation().attributes(options.out(), 1);
        // The reader decodes and converts to RGB32 itself.
        if (SUCCEEDED(hr)) hr = options->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        if (SUCCEEDED(hr)) hr = media_foundation().reader(source.p, options.p, reader.out());
        if (SUCCEEDED(hr)) hr = reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
        if (SUCCEEDED(hr)) hr = reader->SetStreamSelection(kStream, TRUE);
        if (FAILED(hr)) return hr;
        struct Choice { double cost; DWORD index; };
        std::vector<Choice> choices;
        for (DWORD i = 0; i < 1000; ++i) {
            Com<IMFMediaType> type;
            if (FAILED(reader->GetNativeMediaType(kStream, i, type.out()))) break;
            GUID subtype{};
            UINT32 w = 0, h = 0, rate = 0, per = 0;
            if (FAILED(type->GetGUID(MF_MT_SUBTYPE, &subtype)) || FAILED(MFGetAttributeSize(type.p, MF_MT_FRAME_SIZE, &w, &h)) || w > 16384 || h > 16384)
                continue;
            // Depth and infrared pictures (D3DFMT_L8, D16, L16): not a camera of an app.
            if (subtype.Data1 == 50 || subtype.Data1 == 80 || subtype.Data1 == 81) continue;
            if (FAILED(MFGetAttributeRatio(type.p, MF_MT_FRAME_RATE, &rate, &per)) || !rate || !per) { rate = 30; per = 1; }
            choices.push_back({camera::format_cost(w, h, static_cast<double>(rate) / per, want), i});
        }
        std::stable_sort(choices.begin(), choices.end(), [](const Choice& a, const Choice& b) { return a.cost < b.cost; });
        hr = MF_E_INVALIDMEDIATYPE;
        for (size_t i = 0; i < choices.size() && i < 8; ++i) {
            hr = select(choices[i].index);
            if (SUCCEEDED(hr) || hr == E_ACCESSDENIED) break;
        }
        return hr;
    }

    HRESULT select(DWORD index) {
        Com<IMFMediaType> native, wanted;
        UINT64 size = 0, rate = 0;
        HRESULT hr = reader->GetNativeMediaType(kStream, index, native.out());
        if (SUCCEEDED(hr)) hr = reader->SetCurrentMediaType(kStream, nullptr, native.p);
        if (SUCCEEDED(hr)) hr = media_foundation().media_type(wanted.out());
        if (SUCCEEDED(hr)) hr = wanted->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        if (SUCCEEDED(hr)) hr = wanted->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        if (SUCCEEDED(hr) && SUCCEEDED(native->GetUINT64(MF_MT_FRAME_SIZE, &size))) hr = wanted->SetUINT64(MF_MT_FRAME_SIZE, size);
        if (SUCCEEDED(hr) && SUCCEEDED(native->GetUINT64(MF_MT_FRAME_RATE, &rate))) hr = wanted->SetUINT64(MF_MT_FRAME_RATE, rate);
        if (SUCCEEDED(hr)) hr = reader->SetCurrentMediaType(kStream, nullptr, wanted.p);
        return SUCCEEDED(hr) ? layout() : hr;
    }

    HRESULT layout() {
        Com<IMFMediaType> type;
        GUID subtype{};
        HRESULT hr = reader->GetCurrentMediaType(kStream, type.out());
        if (SUCCEEDED(hr)) hr = type->GetGUID(MF_MT_SUBTYPE, &subtype);
        if (SUCCEEDED(hr)) hr = MFGetAttributeSize(type.p, MF_MT_FRAME_SIZE, &width, &height);
        if (FAILED(hr)) return hr;
        if (subtype != MFVideoFormat_RGB32 || !width || !height || width > 16384 || height > 16384) return MF_E_INVALIDMEDIATYPE;
        // Without the attribute an RGB picture has its bottom row first.
        UINT32 value = 0;
        stride = SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &value)) && value ? static_cast<LONG>(value) : -static_cast<LONG>(width * 4);
        return static_cast<LONG>(width * 4) <= std::abs(stride) ? S_OK : MF_E_INVALIDMEDIATYPE;
    }

    // Hands use(top row, pitch) the sample's picture.
    template <typename Use>
    HRESULT picture(IMFSample* sample, Use use) const {
        Com<IMFMediaBuffer> buffer;
        DWORD buffers = 0;
        HRESULT hr = sample->GetBufferCount(&buffers);
        if (SUCCEEDED(hr)) hr = buffers == 1 ? sample->GetBufferByIndex(0, buffer.out()) : sample->ConvertToContiguousBuffer(buffer.out());
        if (FAILED(hr)) return hr;
        Com<IMF2DBuffer> plane;
        BYTE* data = nullptr;
        LONG pitch = 0;
        if (SUCCEEDED(buffer->QueryInterface(IID_PPV_ARGS(plane.out()))) && SUCCEEDED(plane->Lock2D(&data, &pitch))) {
            const bool whole = static_cast<LONG>(width * 4) <= std::abs(pitch);
            if (whole) use(data, static_cast<ptrdiff_t>(pitch));
            plane->Unlock2D();
            return whole ? S_OK : E_UNEXPECTED;
        }
        DWORD length = 0;
        hr = buffer->Lock(&data, nullptr, &length);
        if (FAILED(hr)) return hr;
        const size_t row = static_cast<size_t>(std::abs(stride));
        const bool whole = length >= row * (height - 1) + static_cast<size_t>(width) * 4;
        if (whole) use(stride < 0 ? data + row * (height - 1) : data, static_cast<ptrdiff_t>(stride));
        buffer->Unlock();
        return whole ? S_OK : E_UNEXPECTED;
    }
};

}  // namespace

// The thread that has the webcam open, from open to close.
struct CameraBroker::Capture {
    std::filesystem::path home;
    Open want;
    bool test = false, beat = false;
    void* ring = nullptr;
    HANDLE arrived = nullptr;
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr), ended = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE over = CreateEventW(nullptr, TRUE, FALSE, nullptr);  // no more pictures: the watch ends too
    std::atomic<bool> stop{false}, blocked{false};
    std::atomic<bool> changed{false};  // the user put a picture in the webcam's place, another one, or took it away
    std::atomic<uint64_t> shown{0};  // still_time() of what is given now
    HANDLE unused = CreateEventW(nullptr, TRUE, TRUE, nullptr);  // no webcam is open
    const char* result = "failed";  // before ready
    HRESULT error = S_OK;
    uint64_t pictures = 0, real = 0, drawn = 0;  // all; of the webcam since it opened last; of the test
    std::mutex lock;
    IMFMediaSource* open_source = nullptr;  // under lock: what a late stop shuts down
    std::thread thread;

    ~Capture() {
        for (HANDLE h : {ready, ended, over, unused})
            if (h) CloseHandle(h);
    }

    template <typename Fill>
    void publish(Fill fill) {
        if (stop) return;
        camera::publish(ring, want.width, want.height, now_ns(), fill);
        if (++pictures == 1) {
            static_cast<Header*>(ring)->state.store(camera::kStreaming);
            result = "opened";
            SetEvent(ready);
        }
        SetEvent(arrived);
    }

    // The user can change the decision while the camera is open: within about a
    // second the webcam closes, whatever the app does, or opens again.
    void watch() {
        while (WaitForSingleObject(over, kDecisionMs) == WAIT_TIMEOUT) {
            if (!stop && !changed && still_time(home) != shown) {
                changed = true;
                shut(unused, 500);
            }
            const bool allowed = device_usable(home, Device::Camera, true);
            if (stop || allowed == !blocked) continue;
            blocked = !allowed;
            std::osyncstream(std::cerr) << (allowed ? "ANDRODOS_CAMERA allowed=again\n" : "ANDRODOS_CAMERA allowed=withdrawn\n");
            if (!allowed) shut(unused, 500);
        }
    }

    // The webcam's next picture ends its use; one that gives none is shut down.
    void shut(HANDLE done, DWORD milliseconds) {
        if (WaitForSingleObject(done, milliseconds) != WAIT_TIMEOUT) return;
        const std::lock_guard<std::mutex> hold(lock);
        if (open_source) open_source->Shutdown();
    }

    void run() {
        std::thread watcher;
        try {
            watcher = std::thread([this] { watch(); });
            // After the user allowed it again, another program may still hold the webcam.
            for (int tries = 0; !stop && tries < 10;) {
                if (blocked) {
                    black_pictures(0);
                    continue;
                }
                const bool again = pictures != 0;
                real = 0;
                ResetEvent(unused);
                changed = false;
                shown = still_time(home);
                if (shown && still_pictures()) {}
                else if (test) known_pictures();
                else webcam();
                SetEvent(unused);
                if (blocked || changed) {
                    tries = 0;
                    continue;
                }
                if (!again || real) break;
                ++tries;
                black_pictures(1000);
            }
        } catch (const std::exception&) {  // no memory for a picture
            error = E_OUTOFMEMORY;
        }
        SetEvent(over);
        if (watcher.joinable()) watcher.join();
        static_cast<Header*>(ring)->state.store(stop ? camera::kClosed : camera::kLost);
        SetEvent(arrived);
        SetEvent(ready);
        SetEvent(ended);
    }

    // Until the next picture of a camera that gives fps a second.
    void pace(int64_t start, uint64_t number) const {
        const int64_t left = start + static_cast<int64_t>(number) * (1000000000 / want.fps) - now_ns();
        Sleep(left > 0 ? static_cast<DWORD>(std::min<int64_t>(left / 1000000, 1000)) : 1);
    }

    // While the user blocks the camera; or for so many milliseconds.
    void black_pictures(int64_t milliseconds) {
        const int64_t start = now_ns();
        for (uint64_t number = 1; !stop && (milliseconds ? !blocked && now_ns() - start < milliseconds * 1000000 : blocked.load()); ++number) {
            publish([&](uint8_t* nv21) { camera::black(nv21, want.width, want.height); });
            pace(start, number);
        }
    }

    // The user's picture, until they take it away; false when the file is not one.
    bool still_pictures() {
        std::vector<uint8_t> nv21;
        {
            const std::vector<uint8_t> file = read_still(home);
            camera::Still still;
            if (!camera::parse_still(file.data(), file.size(), still)) return false;
            const std::vector<uint8_t> whole = camera::whole_still(still, want.width, want.height);
            nv21.resize(camera::nv21_bytes(want.width, want.height));
            camera::bgrx_to_nv21(whole.data(), static_cast<ptrdiff_t>(want.width) * 4, want.width, want.height, nv21.data(), want.width, want.height);
        }
        std::osyncstream(std::cerr) << "ANDRODOS_CAMERA picture=1\n";
        const int64_t start = now_ns();
        for (uint64_t number = 1; !stop && !blocked && !changed; ++number) {
            publish([&](uint8_t* out) { std::copy(nv21.begin(), nv21.end(), out); });
            ++real;
            pace(start, number);
        }
        return true;
    }

    // ANDRODOS_CAMERA_TEST=1: the test's moving picture instead of a webcam.
    void known_pictures() {
        std::vector<uint8_t> pixels(static_cast<size_t>(want.width) * want.height * 4);
        const int64_t start = now_ns();
        for (uint64_t number = 1; !stop && !blocked && !changed; ++number) {
            camera::test_picture(pixels.data(), want.width, want.height, ++drawn, beat && camera::test_beat(now_ns()));
            publish([&](uint8_t* nv21) {
                camera::bgrx_to_nv21(pixels.data(), static_cast<ptrdiff_t>(want.width) * 4, want.width, want.height, nv21, want.width, want.height);
            });
            ++real;
            pace(start, number);
        }
    }

    void webcam() {
        const Session session;
        if (FAILED(session.started)) { result = "none"; error = session.started; return; }
        const Devices devices;
        result = devices.count ? "failed" : "none";
        // The first that gives pictures: a device may be one of another
        // program or give no colour picture.
        for (UINT32 i = 0; i < devices.count && !stop && !blocked && !changed && !real; ++i) {
            Webcam device;
            HRESULT hr = device.open(devices.list[i], want);
            { const std::lock_guard<std::mutex> hold(lock); open_source = device.source.p; }
            if (SUCCEEDED(hr)) hr = read(device);
            { const std::lock_guard<std::mutex> hold(lock); open_source = nullptr; }
            if (FAILED(hr)) {
                error = hr;
                if (!pictures) result = reason(hr);
            }
            devices.list[i]->ShutdownObject();
        }
    }

    HRESULT read(Webcam& device) {
        const int64_t least = 1000000000 / want.fps * 3 / 4;  // a faster webcam's pictures in between are dropped
        int64_t last = 0;
        while (!stop && !blocked && !changed) {
            Com<IMFSample> sample;
            DWORD flags = 0;
            HRESULT hr = device.reader->ReadSample(kStream, 0, nullptr, &flags, nullptr, sample.out());
            if (FAILED(hr)) return hr;
            if (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM)) return MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED;
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
                hr = device.layout();
                if (FAILED(hr)) return hr;
            }
            if (blocked || changed) break;  // while it waited for this picture
            const int64_t now = now_ns();
            if (!sample.p || (last && now - last < least)) continue;
            last = now;
            hr = device.picture(sample.p, [&](const uint8_t* top, ptrdiff_t pitch) {
                publish([&](uint8_t* nv21) { camera::bgrx_to_nv21(top, pitch, device.width, device.height, nv21, want.width, want.height); });
                ++real;
            });
            if (FAILED(hr)) return hr;
        }
        return S_OK;
    }
};

CameraBroker::CameraBroker(std::filesystem::path home) : home_(std::move(home)) {
    wchar_t test[2]{};
    const bool set = GetEnvironmentVariableW(L"ANDRODOS_CAMERA_TEST", test, 2) == 1;
    beat_ = set && test[0] == L'2';
    test_ = beat_ || (set && test[0] == L'1');
    HANDLE their_requests = nullptr, their_answers = nullptr;
    stopped_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const bool made = stopped_ && CreatePipe(&requests_, &their_requests, nullptr, 0) && CreatePipe(&their_answers, &answers_, nullptr, 0) &&
        DuplicateHandle(GetCurrentProcess(), their_requests, GetCurrentProcess(), &child_requests_, 0, TRUE, DUPLICATE_SAME_ACCESS) &&
        DuplicateHandle(GetCurrentProcess(), their_answers, GetCurrentProcess(), &child_answers_, 0, TRUE, DUPLICATE_SAME_ACCESS);
    const DWORD error = GetLastError();
    for (HANDLE h : {their_requests, their_answers})
        if (h) CloseHandle(h);
    if (made) return;
    for (HANDLE h : {requests_, answers_, child_requests_, child_answers_, stopped_})
        if (h) CloseHandle(h);
    throw std::runtime_error("Camera pipes: " + std::to_string(error));
}

CameraBroker::~CameraBroker() {
    finish();
    if (capture_) capture_->thread.detach();  // it has its own reference
    if (thread_.joinable() || capture_) return;  // a thread that would not stop still uses these
    if (ring_) UnmapViewOfFile(ring_);
    for (HANDLE h : {requests_, answers_, child_requests_, child_answers_, app_, section_, arrived_, stopped_})
        if (h) CloseHandle(h);
}

std::vector<std::wstring> CameraBroker::environment() const {
    return {L"ANDRODOS_CAMERA=" + std::to_wstring(reinterpret_cast<uintptr_t>(child_requests_)) + L"," +
            std::to_wstring(reinterpret_cast<uintptr_t>(child_answers_)) + L"," + std::to_wstring(GetCurrentProcessId())};
}

void CameraBroker::start(HANDLE process) {
    CloseHandle(child_requests_);
    CloseHandle(child_answers_);
    child_requests_ = child_answers_ = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), process, GetCurrentProcess(), &app_, PROCESS_DUP_HANDLE, FALSE, 0))
        throw std::runtime_error("Camera: the app process");
    thread_ = std::thread([this] { serve(); });
}

void CameraBroker::finish() {
    if (finished_.exchange(true) || !thread_.joinable()) return;
    // The app is gone, so the read ends by itself; serve closes the webcam.
    const HANDLE thread = reinterpret_cast<HANDLE>(thread_.native_handle());
    for (int attempt = 0; attempt < 200 && WaitForSingleObject(stopped_, 50) == WAIT_TIMEOUT; ++attempt) CancelSynchronousIo(thread);
    if (WaitForSingleObject(stopped_, 0) == WAIT_OBJECT_0) thread_.join();
    else std::osyncstream(std::cerr) << "ANDRODOS_CAMERA stop=late\n";
}

void CameraBroker::serve() {
    std::string line;
    char buffer[64];
    DWORD count = 0;
    while (!finished_ && ReadFile(requests_, buffer, sizeof(buffer), &count, nullptr) && count) {
        bool end = false;
        for (DWORD i = 0; i < count && !end; ++i) {
            if (buffer[i] != '\n') {
                line += buffer[i];
                end = line.size() > kLongestLine;
                continue;
            }
            const std::string reply = answer(line) + "\n";
            line.clear();
            DWORD written = 0;
            end = !WriteFile(answers_, reply.data(), static_cast<DWORD>(reply.size()), &written, nullptr) || written != reply.size();
        }
        if (end) break;
    }
    close();
    SetEvent(stopped_);
}

std::string CameraBroker::answer(const std::string& line) {
    if (line == "cameras") {
        if (test_ || still_time(home_)) return "cameras 1";
        const Session session;
        return SUCCEEDED(session.started) && Devices().count ? "cameras 1" : "cameras 0";
    }
    if (line == "close") {
        close();
        return "closed";
    }
    const std::string reply = open(line);
    if (reply.compare(0, 6, "opened") != 0) std::osyncstream(std::cerr) << "ANDRODOS_CAMERA open=" << reply << "\n";
    return reply;
}

bool CameraBroker::make_ring() {
    if (!shared_.empty()) return true;
    if (!section_) section_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, static_cast<DWORD>(camera::kRingBytes), nullptr);
    if (section_ && !ring_) ring_ = MapViewOfFile(section_, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, camera::kRingBytes);
    if (!arrived_) arrived_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!ring_ || !arrived_) return false;
    auto* header = static_cast<Header*>(ring_);
    header->magic = camera::kMagic;
    header->slots = camera::kSlots;
    // The app may read the section and wait for the event, nothing more.
    HANDLE section = nullptr, event = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), section_, app_, &section, FILE_MAP_READ, FALSE, 0) ||
        !DuplicateHandle(GetCurrentProcess(), arrived_, app_, &event, SYNCHRONIZE, FALSE, 0))
        return false;
    shared_ = " " + std::to_string(reinterpret_cast<uintptr_t>(section)) + " " + std::to_string(reinterpret_cast<uintptr_t>(event));
    return true;
}

std::string CameraBroker::open(const std::string& line) {
    Open want;
    if (!camera::parse_open(line, want)) return "failed";
    // The user's decision first: without it the app learns nothing more. An app
    // that had the camera in this run may set up its preview anew while the user
    // blocks it: black pictures. (Opening a camera anew is refused by its service.)
    const bool allowed = device_usable(home_, Device::Camera, false);
    if (!allowed && !had_) return "denied";
    had_ = true;
    if (capture_ && capture_->stop) close();  // one that ended late
    if (capture_) return "busy";
    if (!make_ring()) return "failed";
    auto capture = std::make_shared<Capture>();
    if (!capture->ready || !capture->ended || !capture->over || !capture->unused) return "failed";
    capture->home = home_;
    capture->want = want;
    capture->blocked = !allowed;
    capture->test = test_;
    capture->beat = beat_;
    capture->ring = ring_;
    capture->arrived = arrived_;
    // The thread keeps its own reference: one that will not stop outlives this.
    capture->thread = std::thread([capture] { capture->run(); });
    capture_ = capture;
    for (DWORD waited = 0; waited < kFirstPictureMs && !finished_ && WaitForSingleObject(capture->ready, 50) == WAIT_TIMEOUT; waited += 50) {}
    if (WaitForSingleObject(capture->ready, 0) != WAIT_OBJECT_0) {
        close();
        return "failed";
    }
    if (std::string(capture->result) != "opened") {
        const std::string result = capture->result;
        std::osyncstream(std::cerr) << "ANDRODOS_CAMERA error=0x" << std::hex << static_cast<unsigned long>(capture->error) << std::dec << "\n";
        close();
        return result;
    }
    std::osyncstream(std::cerr) << "ANDRODOS_CAMERA open=opened size=" << want.width << "x" << want.height << " fps=" << want.fps << " test=" << (test_ ? 1 : 0) << " allowed=" << (allowed ? 1 : 0) << "\n";
    return "opened " + std::to_string(want.width) + " " + std::to_string(want.height) + " " + std::to_string(want.fps) + shared_;
}

void CameraBroker::close() {
    if (!capture_) return;
    Capture& capture = *capture_;
    capture.stop = true;
    capture.shut(capture.over, 2000);
    if (WaitForSingleObject(capture.ended, 5000) != WAIT_OBJECT_0) {
        std::osyncstream(std::cerr) << "ANDRODOS_CAMERA close=late\n";
        return;  // still open: a new open answers busy until it ends
    }
    capture.thread.join();
    std::osyncstream(std::cerr) << "ANDRODOS_CAMERA closed pictures=" << capture.pictures << "\n";
    capture_.reset();
}

}  // namespace androdos
