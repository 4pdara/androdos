// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The buttons of headphones and keyboards for an app that plays (MEDIA-HOST.md).
// Windows gives them to the program whose media controls played last
// (SystemMediaTransportControls), and shows what it plays beside the volume.
// The app sends one message, gets one:
//   show playing|paused|stopped <buttons> <title bytes> <artist bytes>\n<title><artist> -> ok | failed
//        (buttons: 1 next, 2 previous; play, pause and stop are always there, as a phone sends them to any player)
//   hide                                                                               -> ok
// and gets events: play | pause | stop | next | previous.
// The texts come from the app and are not trusted: they are bounded and cleaned
// (notification_text.cpp), and never logged.
//
// The controls belong to a window: one of this process that is never shown, on
// a thread of its own.
#include "media_controls.h"
#include "notification_text.h"
#include <objbase.h>
#include <propsys.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <systemmediatransportcontrolsinterop.h>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.h>
#include <algorithm>
#include <charconv>
#include <future>
#include <iostream>
#include <mutex>
#include <syncstream>

namespace androdos {
namespace {

namespace media = winrt::Windows::Media;

constexpr size_t kLongestText = 200;     // characters shown
constexpr size_t kLongestMessage = 4096;
constexpr UINT kChanged = WM_APP + 1, kStop = WM_APP + 2;
constexpr wchar_t kClass[] = L"AndroDosMediaControls";
constexpr PROPERTYKEY kAppUserModelId = {{0x9F4C2855, 0x9F79, 0x4B39, {0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3}}, 5};

// The identity that the app's own windows have; an empty one takes it off, as a window must before it goes.
void identify(HWND window, const std::wstring& id) {
    winrt::com_ptr<IPropertyStore> store;
    if (FAILED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(store.put())))) return;
    PROPVARIANT value;
    PropVariantInit(&value);
    if (!id.empty()) {
        const size_t bytes = (id.size() + 1) * sizeof(wchar_t);
        value.pwszVal = static_cast<wchar_t*>(CoTaskMemAlloc(bytes));
        if (!value.pwszVal) return;
        memcpy(value.pwszVal, id.c_str(), bytes);
        value.vt = VT_LPWSTR;
    }
    store->SetValue(kAppUserModelId, value);
    PropVariantClear(&value);
}

const char* name_of(media::SystemMediaTransportControlsButton button) {
    using Button = media::SystemMediaTransportControlsButton;
    switch (button) {
    case Button::Play: return "play";
    case Button::Pause: return "pause";
    case Button::Stop: return "stop";
    case Button::Next: return "next";
    case Button::Previous: return "previous";
    default: return nullptr;
    }
}

}  // namespace

struct MediaBroker::Controls {
    struct Look {
        bool shown = false;
        media::MediaPlaybackStatus status = media::MediaPlaybackStatus::Closed;
        unsigned buttons = 0;
        std::wstring title, artist;
    };
    std::wstring id;
    std::mutex lock;
    AppChannel* channel = nullptr;  // null once the app ended
    HWND window = nullptr;
    Look look;

    void pressed(media::SystemMediaTransportControlsButton button) {
        const char* const name = name_of(button);
        const std::lock_guard<std::mutex> hold(lock);
        if (!channel || !name) return;
        std::osyncstream(std::cerr) << "ANDRODOS_MEDIA_CONTROLS button=" << name << "\n";
        channel->event(name);
    }

    void show(const media::SystemMediaTransportControls& controls) {
        Look now;
        {
            const std::lock_guard<std::mutex> hold(lock);
            now = look;
        }
        controls.IsPlayEnabled(true);
        controls.IsPauseEnabled(true);
        controls.IsStopEnabled(true);
        controls.IsNextEnabled((now.buttons & 1) != 0);
        controls.IsPreviousEnabled((now.buttons & 2) != 0);
        const auto display = controls.DisplayUpdater();
        if (now.shown) {
            display.Type(media::MediaPlaybackType::Music);
            display.MusicProperties().Title(now.title);
            display.MusicProperties().Artist(now.artist);
        } else {
            display.ClearAll();
        }
        controls.PlaybackStatus(now.shown ? now.status : media::MediaPlaybackStatus::Closed);
        controls.IsEnabled(now.shown);
        display.Update();
    }

    // The thread of the window. ready: whether Windows has controls for it.
    void run(const std::shared_ptr<Controls>& self, std::promise<HRESULT> ready) {
        bool told = false;
        HWND own = nullptr;
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        try {
            winrt::check_hresult(com);
            WNDCLASSEXW type{sizeof(type)};
            type.lpfnWndProc = DefWindowProcW;
            type.hInstance = GetModuleHandleW(nullptr);
            type.lpszClassName = kClass;
            RegisterClassExW(&type);
            own = CreateWindowExW(WS_EX_TOOLWINDOW, kClass, L"AndroDos", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, type.hInstance, nullptr);
            if (!own) winrt::throw_last_error();
            identify(own, id);
            media::SystemMediaTransportControls controls{nullptr};
            const auto windows = winrt::get_activation_factory<media::SystemMediaTransportControls, ISystemMediaTransportControlsInterop>();
            winrt::check_hresult(windows->GetForWindow(own, winrt::guid_of<media::SystemMediaTransportControls>(), winrt::put_abi(controls)));
            controls.IsEnabled(false);
            const std::weak_ptr<Controls> weak = self;
            const auto token = controls.ButtonPressed([weak](const auto&, const media::SystemMediaTransportControlsButtonPressedEventArgs& what) {
                if (const auto s = weak.lock()) s->pressed(what.Button());
            });
            {
                const std::lock_guard<std::mutex> hold(lock);
                window = own;
            }
            ready.set_value(S_OK);
            told = true;
            MSG message;
            while (GetMessageW(&message, nullptr, 0, 0) > 0) {
                if (message.hwnd == own && message.message == kStop) break;
                if (message.hwnd == own && message.message == kChanged) {
                    try {
                        show(controls);
                    } catch (const winrt::hresult_error& error) {
                        std::osyncstream(std::cerr) << "ANDRODOS_MEDIA_CONTROLS show error=0x" << std::hex << static_cast<unsigned long>(error.code()) << std::dec << "\n";
                    }
                    continue;
                }
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            controls.ButtonPressed(token);
            controls.IsEnabled(false);
        } catch (const winrt::hresult_error& error) {
            if (!told) ready.set_value(error.code());
        }
        {
            const std::lock_guard<std::mutex> hold(lock);
            window = nullptr;
        }
        if (own) {
            identify(own, L"");
            DestroyWindow(own);
        }
        if (SUCCEEDED(com)) CoUninitialize();
    }

    bool changed(Look next) {
        const std::lock_guard<std::mutex> hold(lock);
        look = std::move(next);
        return window && PostMessageW(window, kChanged, 0, 0);
    }
};

MediaBroker::MediaBroker(const std::filesystem::path& home)
    : controls_(std::make_shared<Controls>()), channel_(kLongestMessage, [this](const std::string& message) { return answer(message); }) {
    controls_->id = L"AndroDos.App." + home.filename().wstring();
}

std::string MediaBroker::open(HANDLE process) {
    if (thread_.joinable()) return "failed";
    std::promise<HRESULT> ready;
    std::future<HRESULT> outcome = ready.get_future();
    thread_ = std::thread([controls = controls_, told = std::move(ready)]() mutable { controls->run(controls, std::move(told)); });
    const HRESULT made = outcome.get();
    std::osyncstream(std::cerr) << "ANDRODOS_MEDIA_CONTROLS " << (SUCCEEDED(made) ? "ready" : "none") << " hresult=0x" << std::hex << static_cast<unsigned long>(made)
                                << std::dec << "\n";
    if (FAILED(made)) {
        thread_.join();
        return "failed";
    }
    controls_->channel = &channel_;
    return channel_.open(process, true);
}

bool MediaBroker::finish() {
    {
        const std::lock_guard<std::mutex> hold(controls_->lock);
        controls_->channel = nullptr;
        if (controls_->window) PostMessageW(controls_->window, kStop, 0, 0);
    }
    if (thread_.joinable()) {
        // It has its own share of what it uses: one that Windows keeps waiting is left to the end of this process.
        if (WaitForSingleObject(reinterpret_cast<HANDLE>(thread_.native_handle()), 5000) == WAIT_OBJECT_0) thread_.join();
        else thread_.detach();
    }
    return channel_.finish();
}

std::string MediaBroker::answer(const std::string& message) {
    if (message == "hide") return controls_->changed({}) ? "ok" : "failed";
    const size_t end = std::min(message.find('\n'), message.size());
    std::string head = message.substr(0, end);
    const std::string body = message.substr(std::min(end + 1, message.size()));
    if (head.rfind("show ", 0) != 0) return "failed";
    head.erase(0, 5);
    Controls::Look next;
    next.shown = true;
    const size_t space = std::min(head.find(' '), head.size());
    const std::string status = head.substr(0, space);
    if (status == "playing") next.status = media::MediaPlaybackStatus::Playing;
    else if (status == "paused") next.status = media::MediaPlaybackStatus::Paused;
    else if (status == "stopped") next.status = media::MediaPlaybackStatus::Stopped;
    else return "failed";
    unsigned values[3]{};
    const char* at = head.data() + space;
    const char* const last = head.data() + head.size();
    for (unsigned& value : values) {
        if (at == last || *at++ != ' ') return "failed";
        const auto read = std::from_chars(at, last, value);
        if (read.ec != std::errc{}) return "failed";
        at = read.ptr;
    }
    if (at != last || values[1] > body.size() || values[2] != body.size() - values[1]) return "failed";
    next.buttons = values[0];
    next.title = winrt::to_hstring(notification_text(body.substr(0, values[1]), kLongestText, TextKind::Line));
    next.artist = winrt::to_hstring(notification_text(body.substr(values[1]), kLongestText, TextKind::Line));
    return controls_->changed(std::move(next)) ? "ok" : "failed";
}

}  // namespace androdos
