// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// An RFCOMM connection of the broker (art/framework/BLUETOOTH-HOST.md) with
// Windows' Bluetooth sockets: connect() finds the channel of a service by
// itself. The socket does not block; what waits looks for stop ten times a second.
#include "bluetooth_rfcomm.h"
#include <winsock2.h>
#include <ws2bth.h>
#include <windows.h>
#include <algorithm>

namespace androdos::bluetooth {
namespace {

class WindowsStream final : public Stream {
public:
    WindowsStream(uint64_t address, const Uuid& service, uint8_t channel, bool secure) : secure_(secure) {
        name_.addressFamily = AF_BTH;
        name_.btAddr = address;
        name_.port = channel;  // 0: Windows asks the device for the one of the service
        if (!channel) {
            GUID& id = name_.serviceClassId;
            for (size_t i = 0; i < 4; ++i) id.Data1 = id.Data1 << 8 | service[i];
            id.Data2 = static_cast<USHORT>(service[4] << 8 | service[5]);
            id.Data3 = static_cast<USHORT>(service[6] << 8 | service[7]);
            std::copy(service.begin() + 8, service.end(), std::begin(id.Data4));
        }
        WSADATA data{};
        started_ = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }
    ~WindowsStream() override {
        if (socket_ != INVALID_SOCKET) {
            shutdown(socket_, SD_BOTH);
            closesocket(socket_);
        }
        if (started_) WSACleanup();
    }

    uint8_t connect(std::stop_token stop, uint8_t& channel) override {
        if (!started_) return kError;
        socket_ = socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM);
        if (socket_ == INVALID_SOCKET) return kError;
        ULONG yes = TRUE;
        if (secure_ && (setsockopt(socket_, SOL_RFCOMM, static_cast<int>(SO_BTH_AUTHENTICATE), reinterpret_cast<const char*>(&yes), sizeof(yes)) ||
                        setsockopt(socket_, SOL_RFCOMM, static_cast<int>(SO_BTH_ENCRYPT), reinterpret_cast<const char*>(&yes), sizeof(yes)))) return kError;
        if (ioctlsocket(socket_, static_cast<long>(FIONBIO), &yes)) return kError;
        if (::connect(socket_, reinterpret_cast<const sockaddr*>(&name_), sizeof(name_))) {
            const int error = WSAGetLastError();
            if (error != WSAEWOULDBLOCK) return status_of(error);
            if (!wait(stop, true)) return kError;
            int failed = 0, size = sizeof(failed);
            if (getsockopt(socket_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&failed), &size)) return kError;
            if (failed) return status_of(failed);
        }
        SOCKADDR_BTH there{};
        int size = sizeof(there);
        // Not connected after all says so here.
        if (getpeername(socket_, reinterpret_cast<sockaddr*>(&there), &size)) return kError;
        channel = there.port >= 1 && there.port <= kMostChannel ? static_cast<uint8_t>(there.port) : name_.port ? static_cast<uint8_t>(name_.port) : uint8_t{1};
        return kSuccess;
    }
    size_t read(std::stop_token stop, uint8_t* data, size_t most) override {
        while (!stop.stop_requested()) {
            const int size = recv(socket_, reinterpret_cast<char*>(data), static_cast<int>(most), 0);
            if (size >= 0) return static_cast<size_t>(size);
            if (WSAGetLastError() != WSAEWOULDBLOCK || !wait(stop, false)) return 0;
        }
        return 0;
    }
    bool write(std::stop_token stop, const uint8_t* data, size_t size) override {
        while (size && !stop.stop_requested()) {
            const int sent = send(socket_, reinterpret_cast<const char*>(data), static_cast<int>(size), 0);
            if (sent > 0) {
                data += sent;
                size -= static_cast<size_t>(sent);
            } else if (sent == 0 || WSAGetLastError() != WSAEWOULDBLOCK || !wait(stop, true)) {
                return false;
            }
        }
        return size == 0;
    }

private:
    static uint8_t status_of(int error) {
        return error == WSAEACCES ? kInsufficientAuthentication : error == WSAETIMEDOUT ? kConnectTimeout : kError;
    }
    // Until the socket can be written to (or did not connect), or read from. false: stop.
    bool wait(std::stop_token stop, bool write) const {
        while (!stop.stop_requested()) {
            fd_set ready{}, failed{};
            ready.fd_count = failed.fd_count = 1;
            ready.fd_array[0] = failed.fd_array[0] = socket_;
            timeval time{0, 100'000};
            const int count = select(0, write ? nullptr : &ready, write ? &ready : nullptr, &failed, &time);
            if (count) return count > 0;
        }
        return false;
    }

    SOCKADDR_BTH name_{};
    const bool secure_;
    bool started_ = false;
    SOCKET socket_ = INVALID_SOCKET;
};

}  // namespace

std::unique_ptr<Stream> windows_stream(uint64_t address, const Uuid& service, uint8_t channel, bool secure) {
    return std::make_unique<WindowsStream>(address, service, channel, secure);
}

}  // namespace androdos::bluetooth
