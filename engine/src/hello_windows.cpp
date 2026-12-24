// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Windows Hello itself: Windows.Security.Credentials.UI.UserConsentVerifier,
// which asks for the user's face, finger or Windows PIN (hello.h).
#include "hello.h"
#include <unknwn.h>
#if defined(_MSC_VER)
#pragma warning(push, 3)
#endif
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Security.Credentials.UI.h>
#include <userconsentverifierinterop.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#include <chrono>
#include <iostream>
#include <memory>
#include <syncstream>

namespace androdos {
namespace {
namespace foundation = winrt::Windows::Foundation;
namespace consent = winrt::Windows::Security::Credentials::UI;

struct Apartment {
    Apartment() { winrt::init_apartment(winrt::apartment_type::multi_threaded); }
    ~Apartment() { winrt::uninit_apartment(); }
};

struct Largest { DWORD app; HWND window; long long area; };
BOOL CALLBACK largest_window(HWND window, LPARAM parameter) {
    auto& found = *reinterpret_cast<Largest*>(parameter);
    DWORD owner = 0;
    RECT r{};
    if (!IsWindowVisible(window) || IsIconic(window) || !GetWindowThreadProcessId(window, &owner) || owner != found.app || !GetWindowRect(window, &r)) return TRUE;
    const long long area = static_cast<long long>(r.right - r.left) * (r.bottom - r.top);
    if (area > found.area) { found.window = window; found.area = area; }
    return TRUE;
}

// Windows' box needs a window of the program that asks: one that shows
// nothing and takes no clicks, where the app's window is, so that the box
// comes in front of it.
class Place {
public:
    explicit Place(DWORD app) {
        Largest found{app, nullptr, 0};
        EnumWindows(largest_window, reinterpret_cast<LPARAM>(&found));
        app_window_ = found.window;
        RECT r{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        if (app_window_) GetWindowRect(app_window_, &r);
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT, L"STATIC", L"AndroDos", WS_POPUP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                                  nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!window_) winrt::throw_last_error();
        SetLayeredWindowAttributes(window_, 0, 0, LWA_ALPHA);
        ShowWindow(window_, SW_SHOW);
        SetForegroundWindow(window_);
    }
    ~Place() {
        const bool front = GetForegroundWindow() == window_;
        if (front && app_window_) SetForegroundWindow(app_window_);
        DestroyWindow(window_);
    }
    Place(const Place&) = delete;
    Place& operator=(const Place&) = delete;
    HWND window() const { return window_; }

private:
    HWND app_window_ = nullptr, window_ = nullptr;
};

// Until one of them is set, with the window's messages served: its index, or -1 after the time.
int wait(const HANDLE* events, DWORD count, ULONGLONG milliseconds) {
    const ULONGLONG end = GetTickCount64() + milliseconds;
    while (true) {
        const ULONGLONG now = GetTickCount64();
        const DWORD left = milliseconds == INFINITE ? INFINITE : now >= end ? 0 : static_cast<DWORD>(end - now);
        const DWORD answer = MsgWaitForMultipleObjects(count, events, FALSE, left, QS_ALLINPUT);
        if (answer < WAIT_OBJECT_0 + count) return static_cast<int>(answer - WAIT_OBJECT_0);
        if (answer != WAIT_OBJECT_0 + count) return -1;
        for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&message);
    }
}

void log(const char* what, const winrt::hresult_error& error) {
    std::osyncstream(std::cerr) << "ANDRODOS_HELLO " << what << " error=0x" << std::hex << static_cast<uint32_t>(error.code()) << "\n";
}

class WindowsHello final : public HelloVerifier {
public:
    std::string state() override {
        try {
            const Apartment apartment;
            const auto asked = consent::UserConsentVerifier::CheckAvailabilityAsync();
            if (asked.wait_for(std::chrono::seconds(5)) != foundation::AsyncStatus::Completed) return "busy";
            switch (asked.GetResults()) {
                case consent::UserConsentVerifierAvailability::Available: return "ready";
                case consent::UserConsentVerifierAvailability::NotConfiguredForUser: return "unset";
                case consent::UserConsentVerifierAvailability::DisabledByPolicy: return "blocked";
                case consent::UserConsentVerifierAvailability::DeviceBusy: return "busy";
                default: return "none";
            }
        } catch (const winrt::hresult_error& error) {
            log("state", error);  // a Windows without it
            return "none";
        }
    }

    std::string verify(DWORD app, const std::wstring& message, HANDLE stop) override {
        try {
            const Apartment apartment;
            const Place place(app);
            const winrt::hstring text(message);
            const auto asker = winrt::get_activation_factory<consent::UserConsentVerifier, IUserConsentVerifierInterop>();
            foundation::IAsyncOperation<consent::UserConsentVerificationResult> asked{nullptr};
            winrt::check_hresult(asker->RequestVerificationForWindowAsync(place.window(), static_cast<HSTRING>(winrt::get_abi(text)),
                                                                          winrt::guid_of<foundation::IAsyncOperation<consent::UserConsentVerificationResult>>(), winrt::put_abi(asked)));
            // Shared: Windows may call after a wait that was given up.
            const auto done = std::make_shared<winrt::handle>(CreateEventW(nullptr, TRUE, FALSE, nullptr));
            if (!*done) winrt::throw_last_error();
            asked.Completed([done](const auto&, foundation::AsyncStatus) { SetEvent(done->get()); });
            const HANDLE events[] = {done->get(), stop};
            if (wait(events, 2, INFINITE) != 0) {
                asked.Cancel();
                wait(events, 1, 3000);
                return "canceled";
            }
            switch (asked.GetResults()) {
                case consent::UserConsentVerificationResult::Verified: return "verified";
                case consent::UserConsentVerificationResult::DeviceNotPresent: return "none";
                case consent::UserConsentVerificationResult::NotConfiguredForUser: return "unset";
                case consent::UserConsentVerificationResult::DisabledByPolicy: return "blocked";
                case consent::UserConsentVerificationResult::DeviceBusy: return "busy";
                case consent::UserConsentVerificationResult::RetriesExhausted: return "locked";
                default: return "canceled";
            }
        } catch (const winrt::hresult_error& error) {
            log("verify", error);
            return "none";
        }
    }
};

}  // namespace

std::unique_ptr<HelloVerifier> windows_hello() { return std::make_unique<WindowsHello>(); }

}  // namespace androdos
