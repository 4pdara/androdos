// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The proxy Windows is set to use, for an app (art/framework/FILTERED-NETWORK.md),
// outside the AppContainer. The app sends one message, gets one (AppChannel):
//   proxy            -> on | none      (whether Windows is set to use one)
//   resolve <url>    -> via <host:port> ... | direct | failed
//   connect <place>  -> socket <number> <WSAPROTOCOL_INFOW in hex> | failed
//   taken <number>   -> ok             (the app has the socket; the engine closes its own handle)
// Windows decides for every address: its proxy and its exceptions, a script
// (PAC), or the network's own script. The engine connects, because a filter's
// proxy usually is on this PC, where Windows lets no AppContainer connect; it
// connects only to a proxy it named itself in an answer to `resolve`, so this
// opens no other program of the PC to the app. What goes through is the app's.
#include <winsock2.h>
#include <ws2tcpip.h>
#include "proxy.h"
#include <windows.h>
#include <winhttp.h>
#include <atomic>
#include <mutex>
#include <thread>

namespace androdos {
namespace {

constexpr ULONGLONG kDetectAgain = 5 * 60 * 1000, kSilentFor = 10 * 1000;
constexpr int kConnectSeconds = 5;
constexpr size_t kMostGiven = 32, kMostOffered = 64;

// Windows' text for a proxy is ASCII; anything else is no setting.
std::string narrow(const wchar_t* text) {
    std::string out;
    for (; text && *text; ++text) {
        if (*text > 126 || out.size() >= 16384) return "";
        out += static_cast<char>(*text);
    }
    return out;
}

std::string taken(LPWSTR text) {
    const std::string out = narrow(text);
    if (text) GlobalFree(text);
    return out;
}

SOCKET connected(const std::string& place) {
    std::string host;
    unsigned port = 0;
    if (proxy_place(place, 80, host, port).empty()) return INVALID_SOCKET;
    addrinfo wanted{}, *found = nullptr;
    wanted.ai_family = AF_UNSPEC;
    wanted.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &wanted, &found) != 0) return INVALID_SOCKET;
    SOCKET result = INVALID_SOCKET;
    for (const addrinfo* one = found; one && result == INVALID_SOCKET; one = one->ai_next) {
        const SOCKET s = WSASocketW(one->ai_family, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
        if (s == INVALID_SOCKET) continue;
        u_long on = 1, off = 0;
        ioctlsocket(s, FIONBIO, &on);
        bool good = ::connect(s, one->ai_addr, static_cast<int>(one->ai_addrlen)) == 0;
        if (!good && WSAGetLastError() == WSAEWOULDBLOCK) {
            fd_set done, failed;
            FD_ZERO(&done);
            FD_ZERO(&failed);
            FD_SET(s, &done);
            FD_SET(s, &failed);
            const timeval most{kConnectSeconds, 0};
            good = select(0, nullptr, &done, &failed, &most) == 1 && FD_ISSET(s, &done);
        }
        ioctlsocket(s, FIONBIO, &off);
        if (good) result = s;
        else closesocket(s);
    }
    freeaddrinfo(found);
    return result;
}

}  // namespace

struct ProxyBroker::Detected {
    std::mutex lock;
    std::string script;
    bool looking = false, looked = false;
    ULONGLONG when = 0;
};

ProxyBroker::ProxyBroker()
    : detected_(std::make_shared<Detected>()), channel_(kLongestProxyRequest + 16, [this](const std::string& message) { return answer(message); }) {
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
}

ProxyBroker::~ProxyBroker() {
    for (const auto& [number, socket] : given_) closesocket(socket);
    if (session_) WinHttpCloseHandle(session_);
    WSACleanup();
}

std::string ProxyBroker::open(HANDLE app, DWORD process) {
    process_ = process;
    return channel_.open(app, false);
}

ProxyBroker::Settings ProxyBroker::settings() {
    WINHTTP_CURRENT_USER_IE_PROXY_CONFIG config{};
    Settings result;
    if (!WinHttpGetIEProxyConfigForCurrentUser(&config)) return result;
    result.proxy = taken(config.lpszProxy);
    result.bypass = taken(config.lpszProxyBypass);
    result.script = taken(config.lpszAutoConfigUrl);
    if (!config.fAutoDetect) return result;
    // Looking for the network's own script can take seconds: never while the app waits.
    const std::lock_guard<std::mutex> guard(detected_->lock);
    if (!detected_->looking && (!detected_->looked || GetTickCount64() - detected_->when > kDetectAgain)) {
        detected_->looking = true;
        std::thread([shared = detected_] {
            LPWSTR url = nullptr;
            const bool found = WinHttpDetectAutoProxyConfigUrl(WINHTTP_AUTO_DETECT_TYPE_DHCP | WINHTTP_AUTO_DETECT_TYPE_DNS_A, &url) != FALSE;
            const std::string script = found ? taken(url) : "";
            const std::lock_guard<std::mutex> guard(shared->lock);
            shared->script = script;
            shared->looking = false;
            shared->looked = true;
            shared->when = GetTickCount64();
        }).detach();
    }
    if (!detected_->script.empty()) result.script = detected_->script;
    return result;
}

std::string ProxyBroker::answer(const std::string& message) {
    if (message == "proxy") {
        const Settings now = settings();
        return now.proxy.empty() && now.script.empty() ? "none" : "on";
    }
    if (message.compare(0, 8, "resolve ") == 0) return resolve(message.substr(8));
    if (message.compare(0, 8, "connect ") == 0) return connect(message.substr(8));
    if (message.compare(0, 6, "taken ") == 0) {
        for (auto one = given_.begin(); one != given_.end(); ++one)
            if (std::to_string(one->first) == message.substr(6)) {
                closesocket(one->second);
                given_.erase(one);
                return "ok";
            }
    }
    return "failed";
}

std::string ProxyBroker::resolve(const std::string& url) {
    WebAddress address;
    if (!web_address(url, address)) return "failed";
    const Settings now = settings();
    std::vector<std::string> places;
    bool decided = false;
    if (!now.script.empty() && !proxy_bypassed("", address)) {
        if (!session_) session_ = WinHttpOpen(L"AndroDos", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        const std::wstring script(now.script.begin(), now.script.end()), wide(url.begin(), url.end());
        WINHTTP_AUTOPROXY_OPTIONS options{};
        options.dwFlags = WINHTTP_AUTOPROXY_CONFIG_URL;
        options.lpszAutoConfigUrl = script.c_str();
        WINHTTP_PROXY_INFO info{};
        BOOL good = session_ && WinHttpGetProxyForUrl(session_, wide.c_str(), &options, &info);
        if (!good && session_ && GetLastError() == ERROR_WINHTTP_LOGIN_FAILURE) {
            options.fAutoLogonIfChallenged = TRUE;
            good = WinHttpGetProxyForUrl(session_, wide.c_str(), &options, &info);
        }
        if (good) {
            decided = true;
            const std::string proxy = taken(info.lpszProxy), bypass = taken(info.lpszProxyBypass);
            if (info.dwAccessType == WINHTTP_ACCESS_TYPE_NAMED_PROXY) places = proxies_for(proxy, bypass, address);
        }
    }
    // A script that cannot be had: Windows goes on with the proxy that is set, or directly.
    if (!decided) places = proxies_for(now.proxy, now.bypass, address);
    if (places.empty()) return "direct";
    std::string text = "via";
    for (const std::string& place : places) {
        if (offered_.size() >= kMostOffered) offered_.clear();
        offered_.insert(place);
        text += " " + place;
    }
    return text;
}

std::string ProxyBroker::connect(const std::string& place) {
    if (!offered_.count(place)) return "failed";
    if (const auto silent = silent_.find(place); silent != silent_.end()) {
        if (GetTickCount64() < silent->second) return "failed";
        silent_.erase(silent);
    }
    const SOCKET socket = connected(place);
    if (socket == INVALID_SOCKET) {
        silent_[place] = GetTickCount64() + kSilentFor;
        return "failed";
    }
    WSAPROTOCOL_INFOW info{};
    if (WSADuplicateSocketW(socket, process_, &info) != 0) {
        closesocket(socket);
        return "failed";
    }
    if (given_.size() >= kMostGiven) {
        closesocket(given_.front().second);
        given_.pop_front();
    }
    given_.emplace_back(++count_, socket);
    std::string text = "socket " + std::to_string(count_) + " ";
    const auto* bytes = reinterpret_cast<const unsigned char*>(&info);
    for (size_t i = 0; i < sizeof(info); ++i) {
        text += "0123456789abcdef"[bytes[i] >> 4];
        text += "0123456789abcdef"[bytes[i] & 15];
    }
    return text;
}

}  // namespace androdos
