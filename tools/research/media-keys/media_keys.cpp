// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Which programs Windows gives the keyboard's media keys to: players of several kinds, one after another, each with three presses of
// play/pause. Not part of the product (art/framework/MEDIA-HOST.md, media keys on Windows 10).
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <propsys.h>
#include <propkey.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <systemmediatransportcontrolsinterop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Media.Core.h>
#include <winrt/Windows.Media.Playback.h>
#include <winrt/Windows.Storage.Streams.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace media = winrt::Windows::Media;
namespace {
std::atomic<int> buttons{0}, keys{0}, commands{0}, hot{0};
LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_KEYDOWN && wparam == VK_MEDIA_PLAY_PAUSE) ++keys;
    if (message == WM_APPCOMMAND) ++commands;
    if (message == WM_HOTKEY) ++hot;
    return DefWindowProcW(window, message, wparam, lparam);
}
void pump(int ms) {
    const ULONGLONG end = GetTickCount64() + ms;
    for (;;) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        const ULONGLONG now = GetTickCount64();
        if (now >= end) return;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, static_cast<DWORD>(end - now), QS_ALLINPUT);
    }
}
void press() { keybd_event(VK_MEDIA_PLAY_PAUSE, 0, 0, 0); keybd_event(VK_MEDIA_PLAY_PAUSE, 0, KEYEVENTF_KEYUP, 0); }
std::string front() {
    char name[100]{};
    GetClassNameA(GetForegroundWindow(), name, 100);
    return name;
}
// A quiet tone from this process until stopped.
struct Tone {
    std::atomic<bool> stop{false};
    std::thread thread;
    HRESULT result = E_PENDING;
    void start() {
        HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        thread = std::thread([this, ready] {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            winrt::com_ptr<IMMDeviceEnumerator> all; winrt::com_ptr<IMMDevice> device; winrt::com_ptr<IAudioClient> client; winrt::com_ptr<IAudioRenderClient> out;
            WAVEFORMATEX f{WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0}; UINT32 size = 0;
            result = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(all.put()));
            if (SUCCEEDED(result)) result = all->GetDefaultAudioEndpoint(eRender, eConsole, device.put());
            if (SUCCEEDED(result)) result = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.put_void());
            if (SUCCEEDED(result)) result = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 2000000, 0, &f, nullptr);
            if (SUCCEEDED(result)) result = client->GetBufferSize(&size);
            if (SUCCEEDED(result)) result = client->GetService(IID_PPV_ARGS(out.put()));
            if (SUCCEEDED(result)) result = client->Start();
            SetEvent(ready);
            for (double at = 0; SUCCEEDED(result) && !stop;) {
                UINT32 used = 0; client->GetCurrentPadding(&used);
                BYTE* data = nullptr; const UINT32 n = size - used;
                if (n && SUCCEEDED(out->GetBuffer(n, &data))) {
                    auto* s = reinterpret_cast<int16_t*>(data);
                    for (UINT32 i = 0; i < n; ++i, at += 440 * 6.283185 / 48000) s[2 * i] = s[2 * i + 1] = static_cast<int16_t>(3000 * std::sin(at));
                    out->ReleaseBuffer(n, 0);
                }
                Sleep(20);
            }
        });
        WaitForSingleObject(ready, 10000);
    }
    ~Tone() { stop = true; if (thread.joinable()) thread.join(); }
};
std::string sessions() {
    std::string text;
    try {
        const auto manager = media::Control::GlobalSystemMediaTransportControlsSessionManager::RequestAsync();
        for (int i = 0; i < 100 && manager.Status() == winrt::Windows::Foundation::AsyncStatus::Started; ++i) pump(50);
        const auto m = manager.GetResults();
        const auto current = m.GetCurrentSession();
        text = "current=" + (current ? "'" + winrt::to_string(current.SourceAppUserModelId()) + "'" : std::string("none")) + " all=" + std::to_string(m.GetSessions().Size());
    } catch (const winrt::hresult_error& e) { char t[60]; std::snprintf(t, sizeof t, "sessions error 0x%08x", static_cast<unsigned>(e.code())); text = t; }
    return text;
}
void set_id(HWND window, const wchar_t* id) {
    winrt::com_ptr<IPropertyStore> store;
    if (FAILED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(store.put())))) return;
    PROPVARIANT v{}; v.vt = VT_LPWSTR; const size_t n = (wcslen(id) + 1) * 2; v.pwszVal = static_cast<wchar_t*>(CoTaskMemAlloc(n)); memcpy(v.pwszVal, id, n);
    store->SetValue(PKEY_AppUserModel_ID, v); PropVariantClear(&v);
}
}  // namespace

int main(int argc, char** argv) {
    std::thread([] { Sleep(40000); std::printf("TRIAL took too long\n"); std::fflush(stdout); TerminateProcess(GetCurrentProcess(), 9); }).detach();
    const std::string how = argc > 1 ? argv[1] : "";
    const auto has = [&](const char* what) { return how.find(what) != std::string::npos; };
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (has("process-id")) SetCurrentProcessExplicitAppUserModelID(L"AndroDos.Trial.Process");
    WNDCLASSEXW type{sizeof type}; type.lpfnWndProc = procedure; type.hInstance = GetModuleHandleW(nullptr); type.lpszClassName = L"AndroDosMediaTrial"; RegisterClassExW(&type);
    HWND window = has("visible") ? CreateWindowExW(0, type.lpszClassName, L"Media trial", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 400, 300, nullptr, nullptr, type.hInstance, nullptr)
                                 : CreateWindowExW(WS_EX_TOOLWINDOW, type.lpszClassName, L"Media trial", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, type.hInstance, nullptr);
    if (has("window-id")) set_id(window, L"AndroDos.Trial.Window");
    Tone tone; if (has("tone")) tone.start();
    media::SystemMediaTransportControls controls{nullptr}; media::Playback::MediaPlayer player{nullptr}; std::string error;
    const auto pressed = [](const auto&, const media::SystemMediaTransportControlsButtonPressedEventArgs&) { ++buttons; };
    try {
        if (has("winrt-player")) {
            // Windows' own player with a WAV of 60 s, and its own handling of the keys off, so that the presses are counted.
            const uint32_t bytes = 60 * 96000; std::vector<uint8_t> wav(44 + bytes);
            const auto put = [&](size_t at, uint32_t v, int n) { for (int i = 0; i < n; ++i) wav[at + i] = static_cast<uint8_t>(v >> 8 * i); };
            memcpy(&wav[0], "RIFF", 4); put(4, 36 + bytes, 4); memcpy(&wav[8], "WAVEfmt ", 8); put(16, 16, 4); put(20, 1, 2); put(22, 1, 2); put(24, 48000, 4); put(28, 96000, 4); put(32, 2, 2); put(34, 16, 2); memcpy(&wav[36], "data", 4); put(40, bytes, 4);
            for (uint32_t i = 0; i < bytes / 2; ++i) put(44 + 2 * i, static_cast<uint16_t>(static_cast<int16_t>(3000 * std::sin(i * 440 * 6.283185 / 48000))), 2);
            winrt::Windows::Storage::Streams::InMemoryRandomAccessStream stream; winrt::Windows::Storage::Streams::DataWriter writer(stream);
            writer.WriteBytes(wav); const auto stored = writer.StoreAsync(); while (stored.Status() == winrt::Windows::Foundation::AsyncStatus::Started) pump(20); writer.DetachStream(); stream.Seek(0);
            player = media::Playback::MediaPlayer(); player.CommandManager().IsEnabled(false);
            controls = player.SystemMediaTransportControls();
            player.Source(media::Core::MediaSource::CreateFromStream(stream, L"audio/wav")); player.Play();
        } else if (!has("hotkey")) {
            const auto windows = winrt::get_activation_factory<media::SystemMediaTransportControls, ISystemMediaTransportControlsInterop>();
            winrt::check_hresult(windows->GetForWindow(window, winrt::guid_of<media::SystemMediaTransportControls>(), winrt::put_abi(controls)));
        }
        if (controls) {
            controls.IsPlayEnabled(true); controls.IsPauseEnabled(true); controls.ButtonPressed(pressed);
            controls.DisplayUpdater().Type(media::MediaPlaybackType::Music); controls.DisplayUpdater().MusicProperties().Title(L"Trial"); controls.DisplayUpdater().Update();
            controls.PlaybackStatus(media::MediaPlaybackStatus::Playing); controls.IsEnabled(true);
        }
    } catch (const winrt::hresult_error& e) { char t[60]; std::snprintf(t, sizeof t, " error=0x%08x", static_cast<unsigned>(e.code())); error = t; }
    if (has("hotkey") && !RegisterHotKey(window, 1, MOD_NOREPEAT, VK_MEDIA_PLAY_PAUSE)) error = " hotkey error=" + std::to_string(GetLastError());
    pump(2500);
    const std::string known = sessions();
    if (has("front")) { keybd_event(VK_SHIFT, 0, 0, 0); keybd_event(VK_SHIFT, 0, KEYEVENTF_KEYUP, 0); SetForegroundWindow(window); pump(500); }
    for (int i = 0; i < 3; ++i) { press(); pump(1500); }
    std::printf("TRIAL %-40s buttons=%d keydown=%d appcommand=%d hotkey=%d front=%s tone=0x%08lx %s%s\n", how.c_str(), buttons.load(), keys.load(), commands.load(), hot.load(), front().c_str(),
                static_cast<unsigned long>(tone.result), known.c_str(), error.c_str());
    std::fflush(stdout);
    tone.stop = true; if (tone.thread.joinable()) tone.thread.join();
    ExitProcess(0);
}
