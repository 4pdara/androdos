// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The PC's Wi-Fi for an app (art/framework/WIFI-HOST.md), outside the
// AppContainer. The app sends one message, gets one (AppChannel):
//   state   -> on [<network>] | off | hidden | none | blocked
//   scan    -> started | denied | none | blocked | failed
//   results -> networks, and one line for each | denied | none | blocked | failed
//   join <the network it describes, wifi_text.h> -> joined <network> | declined | missing | none | blocked | failed
//   joined  -> yes | no   (whether the PC is still on that network)
//   leave   -> left
// The names of networks tell where the PC is: an app gets them only while its
// user allows it the location, as on Android (hidden, denied). Connecting the
// PC is asked about every time, in a box that names the network; after three
// that were declined the app is not asked for again in this run. No name of a
// network and no passphrase is written to a file or a log. Every byte of a
// message is untrusted.
#include "wifi.h"
#include "desktop_text.h"
#include "device_access.h"
#include "ui_language.h"
#include <iostream>
#include <syncstream>

namespace androdos {
namespace {

constexpr unsigned kMostDeclined = 3;

// ANDRODOS_WIFI_TEST=1, read from the engine's own environment: made-up networks, for a PC without Wi-Fi.
class TestWifi final : public WifiRadio {
public:
    Answer connection(WifiNetwork& network, bool& connected) override {
        network = now_;
        connected = true;
        return Answer::Done;
    }
    Answer scan() override { return Answer::Done; }
    Answer results(std::vector<WifiNetwork>& networks) override {
        networks = wifi_test_networks();
        return Answer::Done;
    }
    Answer join(const WifiNetwork& network, const std::string& passphrase, const std::atomic<bool>&) override {
        if (!wifi_test_joins(network, passphrase)) return Answer::Failed;
        now_ = network;
        return Answer::Done;
    }
    void leave() override { now_ = wifi_test_networks().front(); }

private:
    WifiNetwork now_ = wifi_test_networks().front();
};

std::unique_ptr<WifiRadio> make_radio() {
    wchar_t text[2]{};
    if (GetEnvironmentVariableW(L"ANDRODOS_WIFI_TEST", text, 2) == 1 && text[0] == L'1') return std::make_unique<TestWifi>();
    return windows_wifi();
}

const char* reason(WifiRadio::Answer answer) {
    return answer == WifiRadio::Answer::None ? "none" : answer == WifiRadio::Answer::Blocked ? "blocked" : "failed";
}

std::wstring wide(const std::string& text) {
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(size > 0 ? size : 0), L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

BOOL CALLBACK close_question(HWND window, LPARAM) {
    PostMessageW(window, WM_CLOSE, 0, 0);
    return TRUE;
}

}  // namespace

WifiBroker::WifiBroker(std::filesystem::path home, std::function<std::wstring()> title)
    : home_(std::move(home)), title_(std::move(title)), channel_(kLongestWifiRequest, [this](const std::string& message) { return answer(message); }) {}

WifiBroker::~WifiBroker() = default;

bool WifiBroker::finish() {
    stop_ = true;
    for (int attempt = 0; attempt < 100; ++attempt) {
        const DWORD thread = asking_.load();
        if (!thread) break;
        EnumThreadWindows(thread, close_question, 0);
        Sleep(50);
    }
    if (!channel_.finish()) return false;
    if (radio_ && !joined_.empty()) radio_->leave();
    joined_.clear();
    return true;
}

// On the channel's thread, which alone uses the radio until finish.
std::string WifiBroker::answer(const std::string& message) {
    if (!radio_) radio_ = make_radio();
    const bool allowed = device_usable(home_, Device::Location, true);
    if (message == "state" || message == "joined") {
        WifiNetwork network;
        bool connected = false;
        const WifiRadio::Answer answer = radio_->connection(network, connected);
        if (message == "joined") return answer == WifiRadio::Answer::Done && connected && !joined_.empty() && network.ssid == joined_ ? "yes" : "no";
        if (answer != WifiRadio::Answer::Done) return answer == WifiRadio::Answer::Failed ? "off" : reason(answer);
        return !connected ? "off" : allowed ? "on " + wifi_line(network) : "hidden";
    }
    if (message == "scan") {
        if (!allowed) return "denied";
        const WifiRadio::Answer answer = radio_->scan();
        return answer == WifiRadio::Answer::Done ? "started" : reason(answer);
    }
    if (message == "results") {
        if (!allowed) return "denied";
        std::vector<WifiNetwork> networks;
        const WifiRadio::Answer answer = radio_->results(networks);
        if (answer != WifiRadio::Answer::Done) return reason(answer);
        std::string text = "networks";
        for (const WifiNetwork& network : networks) text += "\n" + wifi_line(network);
        return text;
    }
    if (message == "leave") {
        if (!joined_.empty()) radio_->leave();
        joined_.clear();
        return "left";
    }
    const std::string reply = join(message);
    std::osyncstream(std::cerr) << "ANDRODOS_WIFI join=" << reply.substr(0, reply.find(' ')) << "\n";
    return reply;
}

std::string WifiBroker::join(const std::string& message) {
    WifiWish wish;
    if (!wifi_wish(message, wish)) return "failed";
    // Networks that Windows has not heard lately are looked for: a device's own network is often seconds old.
    std::vector<WifiNetwork> networks;
    const WifiNetwork* found = nullptr;
    for (int attempt = 0; !found && attempt < 4 && !stop_; ++attempt) {
        if (attempt) {
            radio_->scan();
            for (int i = 0; i < 40 && !stop_; ++i) Sleep(100);
        }
        if (const WifiRadio::Answer answer = radio_->results(networks); answer != WifiRadio::Answer::Done) return reason(answer);
        found = wifi_choice(wish, networks);
    }
    if (!found || stop_) return "missing";
    if (declined_ >= kMostDeclined) return "declined";
    // The name on a line of its own, left to right.
    const UiLanguage language = ui_language();
    const std::wstring text = ui_text(language,
        L"\u05D4\u05D0\u05E4\u05DC\u05D9\u05E7\u05E6\u05D9\u05D4 \u05DE\u05D1\u05E7\u05E9\u05EA \u05DC\u05D7\u05D1\u05E8 \u05D0\u05EA \u05D4\u05DE\u05D7\u05E9\u05D1 \u05DC\u05E8\u05E9\u05EA Wi-Fi, \u05D1\u05D3\u05E8\u05DA \u05DB\u05DC\u05DC \u05DB\u05D3\u05D9 \u05DC\u05D4\u05D2\u05D3\u05D9\u05E8 \u05DE\u05DB\u05E9\u05D9\u05E8 \u05D7\u05DB\u05DD:\n\n",
        L"The app asks to connect this PC to a Wi-Fi network, usually to set up a smart device:\n\n",
        L"L\u2019application demande \u00E0 connecter ce PC \u00E0 un r\u00E9seau Wi-Fi, en g\u00E9n\u00E9ral pour configurer un appareil connect\u00E9 :\n\n") + app_name(home_) + L"\n\n\u202A\u201C" + wide(wifi_shown(found->ssid)) + L"\u201D\u202C" + ui_text(language,
        L"\n\n\u05D1\u05D6\u05DE\u05DF \u05D4\u05D7\u05D9\u05D1\u05D5\u05E8 \u05D9\u05D9\u05EA\u05DB\u05DF \u05E9\u05DC\u05D0 \u05D9\u05D4\u05D9\u05D4 \u05D0\u05D9\u05E0\u05D8\u05E8\u05E0\u05D8 \u05D1\u05DE\u05D7\u05E9\u05D1. \u05DB\u05E9\u05D4\u05D0\u05E4\u05DC\u05D9\u05E7\u05E6\u05D9\u05D4 \u05EA\u05E1\u05D9\u05D9\u05DD \u05D0\u05D5 \u05EA\u05D9\u05E1\u05D2\u05E8, \u05D4\u05DE\u05D7\u05E9\u05D1 \u05D9\u05D7\u05D6\u05D5\u05E8 \u05DC\u05E8\u05E9\u05EA \u05D4\u05E7\u05D5\u05D3\u05DE\u05EA.\n\n\u05DC\u05D7\u05D1\u05E8?",
        L"\n\nWhile it is connected, this PC may have no internet. When the app is done or closes, the PC goes back to its network.\n\nConnect?",
        L"\n\nPendant ce temps, ce PC peut ne pas avoir d\u2019acc\u00E8s \u00E0 Internet. Quand l\u2019application a fini ou se ferme, le PC revient \u00E0 son r\u00E9seau.\n\nSe connecter ?");
    asking_ = GetCurrentThreadId();
    const DPI_AWARENESS_CONTEXT before = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const int chosen = stop_ ? IDCANCEL : ask_user(text, title_());
    SetThreadDpiAwarenessContext(before);
    asking_ = 0;
    if (chosen != IDYES) {
        ++declined_;
        return "declined";
    }
    const WifiRadio::Answer answer = radio_->join(*found, wish.passphrase, stop_);
    if (answer != WifiRadio::Answer::Done) return reason(answer);
    joined_ = found->ssid;
    return "joined " + wifi_line(*found);
}

}  // namespace androdos
