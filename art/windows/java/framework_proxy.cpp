// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// com.androdos.host.HostProxy natives: the proxy that apps of a PC with a
// proxy are given (art/framework/FILTERED-NETWORK.md). It listens on the
// loopback address inside the app's own process, where Windows lets only this
// app connect. For every connection the engine says which proxy Windows would
// use; the engine connects to that one and hands the socket over (proxy.cpp),
// and an address without a proxy the app's process connects to itself, with its
// own rights. No thread here is one of the runtime's.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "proxy_request.h"
#include "../sites/site_names.hpp"

namespace {
constexpr int kMostConnections = 256;
constexpr DWORD kHeadMillis = 60000;
std::mutex pipes_lock;
HANDLE requests = nullptr, answers = nullptr;
std::atomic<int> connections{0};
SOCKET listener = INVALID_SOCKET;

bool move_all(HANDLE pipe, char* bytes, size_t size, bool write) {
    for (DWORD count = 0; size; bytes += count, size -= count)
        if (!(write ? WriteFile(pipe, bytes, static_cast<DWORD>(size), &count, nullptr) : ReadFile(pipe, bytes, static_cast<DWORD>(size), &count, nullptr)) || !count) return false;
    return true;
}

// One message to the engine, one back (AppChannel's framing).
std::string exchange(const std::string& message) {
    const std::lock_guard<std::mutex> turn(pipes_lock);
    if (!requests) return "failed";
    std::string bytes(4, '\0');
    for (int i = 0; i < 4; ++i) bytes[static_cast<size_t>(i)] = static_cast<char>(message.size() >> (8 * i));
    bytes += message;
    unsigned char length[4]{};
    uint32_t size = 0;
    if (move_all(requests, bytes.data(), bytes.size(), true) && move_all(answers, reinterpret_cast<char*>(length), 4, false)) {
        for (int i = 3; i >= 0; --i) size = size << 8 | length[i];
        std::string answer(size <= 65536 ? size : 0, '\0');
        if (size <= 65536 && move_all(answers, answer.data(), size, false)) return answer;
    }
    requests = nullptr;  // the engine is gone
    return "failed";
}

struct Socket {
    SOCKET value = INVALID_SOCKET;
    ~Socket() { if (value != INVALID_SOCKET) closesocket(value); }
    Socket() = default;
    explicit Socket(SOCKET s) : value(s) {}
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
};

bool send_all(SOCKET s, const char* bytes, size_t size) {
    while (size) {
        const int sent = send(s, bytes, static_cast<int>(size < 65536 ? size : 65536), 0);
        if (sent <= 0) return false;
        bytes += sent;
        size -= static_cast<size_t>(sent);
    }
    return true;
}

int digit(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

// The engine's connection to a proxy, as this process's own socket.
SOCKET through(const std::string& place) {
    const std::string answer = exchange("connect " + place);
    const size_t number = answer.compare(0, 7, "socket ") == 0 ? answer.find(' ', 7) : std::string::npos;
    if (number == std::string::npos || answer.size() != number + 1 + 2 * sizeof(WSAPROTOCOL_INFOW)) return INVALID_SOCKET;
    WSAPROTOCOL_INFOW info{};
    auto* bytes = reinterpret_cast<unsigned char*>(&info);
    for (size_t i = 0; i < sizeof(info); ++i) {
        const int high = digit(answer[number + 1 + 2 * i]), low = digit(answer[number + 2 + 2 * i]);
        if (high < 0 || low < 0) return INVALID_SOCKET;
        bytes[i] = static_cast<unsigned char>(high << 4 | low);
    }
    const SOCKET s = WSASocketW(FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, &info, 0, WSA_FLAG_OVERLAPPED);
    exchange("taken " + answer.substr(7, number - 7));
    return s;
}

SOCKET directly(const std::string& host, const std::string& port) {
    addrinfo wanted{}, *found = nullptr;
    wanted.ai_family = AF_UNSPEC;
    wanted.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), port.c_str(), &wanted, &found) != 0) return INVALID_SOCKET;
    SOCKET s = INVALID_SOCKET;
    for (const addrinfo* one = found; one && s == INVALID_SOCKET; one = one->ai_next) {
        s = WSASocketW(one->ai_family, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
        if (s != INVALID_SOCKET && connect(s, one->ai_addr, static_cast<int>(one->ai_addrlen)) != 0) {
            closesocket(s);
            s = INVALID_SOCKET;
        }
    }
    freeaddrinfo(found);
    return s;
}

// Until one side is done; the other side is told so, and its own direction goes on.
void pump(SOCKET from, SOCKET to) {
    std::vector<char> bytes(32768);
    for (;;) {
        const int count = recv(from, bytes.data(), static_cast<int>(bytes.size()), 0);
        if (count <= 0 || !send_all(to, bytes.data(), static_cast<size_t>(count))) {
            if (count != 0) {  // broken: neither direction has a use any more
                shutdown(from, SD_BOTH);
                shutdown(to, SD_BOTH);
            } else shutdown(to, SD_SEND);
            return;
        }
    }
}

void refuse(SOCKET s, const char* status) {
    const std::string text = std::string("HTTP/1.1 ") + status + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    send_all(s, text.data(), text.size());
    shutdown(s, SD_SEND);
}

void serve(SOCKET accepted) {
    const Socket app(accepted);
    DWORD patience = kHeadMillis;
    setsockopt(app.value, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&patience), sizeof(patience));
    std::string head;
    size_t end = std::string::npos;
    while (end == std::string::npos) {
        char bytes[8192];
        const int count = recv(app.value, bytes, sizeof(bytes), 0);
        if (count <= 0 || head.size() > adr_proxy::kLongestHead) return;
        const size_t from = head.size() < 3 ? 0 : head.size() - 3;
        head.append(bytes, static_cast<size_t>(count));
        end = head.find("\r\n\r\n", from);
    }
    patience = 0;
    setsockopt(app.value, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&patience), sizeof(patience));
    const std::string more = head.substr(end + 4);
    adr_proxy::Request request;
    if (!adr_proxy::parse(head.substr(0, end + 4), request)) return refuse(app.value, "400 Bad Request");
    // An app with a proxy looks up no name of its own: what it may not reach is refused here (docs/ADS.md, docs/SITES.md).
    const std::wstring name(request.host.begin(), request.host.end());
    if (AndroDosArtVmRefusedName(name.c_str(), name.size())) return refuse(app.value, "403 Forbidden");
    const std::string route = exchange("resolve " + request.url);
    Socket out;
    const bool via = route.compare(0, 4, "via ") == 0;
    if (via) {
        for (size_t at = 4; at <= route.size() && out.value == INVALID_SOCKET;) {
            const size_t space = std::min(route.find(' ', at), route.size());
            out.value = through(route.substr(at, space - at));
            at = space + 1;
        }
    } else out.value = directly(request.host, request.port);
    if (out.value == INVALID_SOCKET) return refuse(app.value, "502 Bad Gateway");
    const BOOL now = TRUE;
    for (const SOCKET s : {app.value, out.value}) setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&now), sizeof(now));
    static const std::string connected = "HTTP/1.1 200 Connection established\r\n\r\n";
    const std::string& first = via ? request.proxy : request.direct;
    if (request.tunnel && !via) {
        if (!send_all(app.value, connected.data(), connected.size())) return;
    } else if (!send_all(out.value, first.data(), first.size())) return;
    if (!send_all(out.value, more.data(), more.size())) return;
    std::thread up(pump, app.value, out.value);
    pump(out.value, app.value);
    up.join();
}

DWORD WINAPI accept_all(void*) {
    for (;;) {
        const SOCKET one = accept(listener, nullptr, nullptr);
        if (one == INVALID_SOCKET) {
            const int error = WSAGetLastError();
            if (error == WSAENOTSOCK || error == WSANOTINITIALISED || error == WSAEINVAL) return 0;
            Sleep(20);
            continue;
        }
        u_long off = 0;
        ioctlsocket(one, FIONBIO, &off);
        if (connections.fetch_add(1) >= kMostConnections) {
            closesocket(one);
            --connections;
            continue;
        }
        try {
            std::thread([one] {
                try { serve(one); } catch (const std::exception&) {}  // no memory: this connection ends
                --connections;
            }).detach();
        } catch (const std::exception&) {
            closesocket(one);
            --connections;
        }
    }
}

void proxy_start(JNIEnv*, jclass, jlong request_pipe, jlong answer_pipe) {
    const std::lock_guard<std::mutex> turn(pipes_lock);
    requests = reinterpret_cast<HANDLE>(static_cast<intptr_t>(request_pipe));
    answers = reinterpret_cast<HANDLE>(static_cast<intptr_t>(answer_pipe));
}

jboolean proxy_on(JNIEnv*, jclass) { return exchange("proxy") == "on" ? JNI_TRUE : JNI_FALSE; }

jint proxy_listen(JNIEnv*, jclass) {
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return 0;
    const SOCKET s = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
    sockaddr_in here{};
    here.sin_family = AF_INET;
    here.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(here);
    if (s == INVALID_SOCKET || bind(s, reinterpret_cast<const sockaddr*>(&here), sizeof(here)) != 0 || listen(s, SOMAXCONN) != 0 ||
        getsockname(s, reinterpret_cast<sockaddr*>(&here), &size) != 0) {
        if (s != INVALID_SOCKET) closesocket(s);
        return 0;
    }
    listener = s;
    const HANDLE thread = CreateThread(nullptr, 0, accept_all, nullptr, 0, nullptr);
    if (!thread) {
        closesocket(s);
        return 0;
    }
    CloseHandle(thread);
    return ntohs(here.sin_port);
}

JNINativeMethod proxy_methods[] = {
    MAKE_JNI_NATIVE_METHOD("start", "(JJ)V", proxy_start),
    MAKE_JNI_NATIVE_METHOD("on", "()Z", proxy_on),
    MAKE_JNI_NATIVE_METHOD("listen", "()I", proxy_listen),
};
}  // namespace

// Registered by the activity host (framework_activity.cpp) with the host jar's other natives.
bool AndroDosRegisterHostProxy(JNIEnv* env) {
    auto type = env->FindClass("com/androdos/host/HostProxy");
    if (!type) return false;
    const bool okay = env->RegisterNatives(type, proxy_methods, sizeof(proxy_methods) / sizeof(proxy_methods[0])) == JNI_OK;
    env->DeleteLocalRef(type);
    return okay && !env->ExceptionCheck();
}
