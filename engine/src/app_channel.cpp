// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "app_channel.h"
#include <cstdint>
#include <cstring>

namespace androdos {
namespace {

bool read_all(HANDLE pipe, char* bytes, size_t size) {
    for (DWORD count = 0; size; bytes += count, size -= count)
        if (!ReadFile(pipe, bytes, static_cast<DWORD>(size), &count, nullptr) || count == 0) return false;
    return true;
}

}  // namespace

AppChannel::~AppChannel() {
    for (HANDLE h : {requests_, answers_, events_})
        if (h) CloseHandle(h);
}

std::string AppChannel::open(HANDLE app, bool events) {
    if (requests_ || finished_) return "failed";
    HANDLE theirs[3]{};
    const bool made = CreatePipe(&requests_, &theirs[0], nullptr, 65536) && CreatePipe(&theirs[1], &answers_, nullptr, 65536) &&
        (!events || CreatePipe(&theirs[2], &events_, nullptr, 65536));
    std::string values = made ? "handles" : "";
    for (HANDLE h : theirs) {
        if (!h) continue;
        HANDLE value = nullptr;
        // The app's copy; ours closes either way.
        if (!DuplicateHandle(GetCurrentProcess(), h, app, &value, 0, FALSE, DUPLICATE_SAME_ACCESS | DUPLICATE_CLOSE_SOURCE)) values.clear();
        else if (!values.empty()) values += " " + std::to_string(reinterpret_cast<uintptr_t>(value));
    }
    if (values.empty()) return "failed";
    thread_ = std::thread([this] { serve(); });
    return values;
}

void AppChannel::serve() {
    std::string message;
    while (!finished_ && receive(message) && send(answers_, handler_(message))) {}
}

bool AppChannel::finish() {
    finished_ = true;
    if (!thread_.joinable()) return true;
    // The app is gone, so its end of the pipe is closed and the read ends by itself.
    const HANDLE thread = reinterpret_cast<HANDLE>(thread_.native_handle());
    for (int attempt = 0; attempt < 100 && WaitForSingleObject(thread, 50) == WAIT_TIMEOUT; ++attempt) CancelSynchronousIo(thread);
    if (WaitForSingleObject(thread, 0) != WAIT_OBJECT_0) return false;
    thread_.join();
    return true;
}

bool AppChannel::receive(std::string& message) {
    unsigned char length[4]{};
    if (!read_all(requests_, reinterpret_cast<char*>(length), 4)) return false;
    uint32_t size = 0;
    for (int i = 3; i >= 0; --i) size = size << 8 | length[i];
    if (size > longest_) return false;
    message.resize(size);
    return read_all(requests_, message.data(), size);
}

bool AppChannel::send(HANDLE pipe, const std::string& message) {
    const uint32_t size = static_cast<uint32_t>(message.size());
    std::string bytes(4, '\0');
    for (int i = 0; i < 4; ++i) bytes[static_cast<size_t>(i)] = static_cast<char>(size >> (8 * i));
    bytes += message;
    DWORD written = 0;
    return pipe && WriteFile(pipe, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size();
}

bool AppChannel::event(const std::string& message) {
    const std::lock_guard<std::mutex> turn(event_turn_);
    return send(events_, message);
}

}  // namespace androdos
