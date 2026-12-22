// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The app's side of the PC's microphone: ANDRODOS_MICROPHONE=<requests>,
// <answers>,<section>,<data> (engine/src/microphone.cpp). Without the
// variable (every run but the product's) there is no microphone. The sizes
// come from microphone_protocol.h, never from the section.
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <ctime>
#include <cwchar>
#include <mutex>
#include <thread>
#include <vector>
#include "microphone_client.h"

namespace androdos::microphone {
namespace {

struct Channel {
    HANDLE requests = nullptr, answers = nullptr, data = nullptr;
    const uint8_t* section = nullptr;
};
const Channel& channel() {
    static const Channel value = [] {
        Channel c{};
        wchar_t text[120]{};
        const DWORD length = GetEnvironmentVariableW(L"ANDRODOS_MICROPHONE", text, 120);
        unsigned long long h[4]{};
        wchar_t end = 0;
        if (length == 0 || length >= 120 || swscanf(text, L"%llu,%llu,%llu,%llu%lc", &h[0], &h[1], &h[2], &h[3], &end) != 4) return c;
        const auto handle = [&](int i) { return reinterpret_cast<HANDLE>(static_cast<uintptr_t>(h[i])); };
        for (int i = 0; i < 4; ++i)
            if (!h[i] || !SetHandleInformation(handle(i), HANDLE_FLAG_INHERIT, 0)) return c;
        c.section = static_cast<const uint8_t*>(MapViewOfFile(handle(2), FILE_MAP_READ, 0, 0, kSectionBytes));
        if (!c.section) return Channel{};
        c.requests = handle(0);
        c.answers = handle(1);
        c.data = handle(3);
        return c;
    }();
    return value;
}

// One request and its answer.
uint32_t ask(const Request& request, Answer& answer) {
    const Channel& c = channel();
    if (!c.requests) return kNoDevice;
    static std::mutex& turn = *new std::mutex;
    std::lock_guard<std::mutex> hold(turn);
    DWORD count = 0;
    if (!WriteFile(c.requests, &request, sizeof(request), &count, nullptr) || count != sizeof(request)) return kFailed;
    auto* at = reinterpret_cast<uint8_t*>(&answer);
    for (DWORD left = sizeof(answer); left; left -= count, at += count)
        if (!ReadFile(c.answers, at, left, &count, nullptr) || !count) return kFailed;
    return answer.magic == kMagic && answer.status <= kBadRequest ? answer.status : static_cast<uint32_t>(kFailed);
}

struct Recording {
    Sink* sink = nullptr;  // null: this stream is free
    Format format;
    uint32_t generation = 0;
    uint64_t read = 0;
};
struct Client {
    std::mutex lock;          // the recordings; held while a sink gets sound
    std::mutex changes;       // one start or stop at a time
    Recording recordings[kStreams];
    std::vector<uint8_t> block;
    std::atomic<bool> muted{false};
    bool running = false;
};
Client& client() {
    static Client& value = *new Client;  // its thread outlives main()
    return value;
}

int64_t monotonic(int64_t ticks) {
    LARGE_INTEGER now{}, second{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&second);
    timespec time{};
    clock_gettime(CLOCK_MONOTONIC, &time);
    const double age = static_cast<double>(now.QuadPart - ticks) * 1e9 / static_cast<double>(second.QuadPart);
    return static_cast<int64_t>(time.tv_sec) * INT64_C(1000000000) + time.tv_nsec - static_cast<int64_t>(age);
}

// The new sound of one recording (under Client::lock).
void pump(Client& c, uint32_t stream) {
    Recording& r = c.recordings[stream];
    const auto& header = *reinterpret_cast<const StreamHeader*>(channel().section + header_offset(stream));
    const uint8_t* ring = channel().section + ring_offset(stream);
    const size_t frame = frame_bytes(r.format.channels, r.format.sample);
    const uint64_t capacity = ring_frames(frame);
    uint64_t written = 0, lost = 0;
    int64_t ticks = 0;
    if (!observe(header, r.generation, written, ticks) || written <= r.read) return;
    // A quarter of the ring stays free of reading: the engine writes there next.
    const uint64_t most = capacity - capacity / 4;
    if (written - r.read > most) { lost = written - r.read - most; r.read += lost; }
    const uint64_t count = written - r.read;
    c.block.resize(static_cast<size_t>(count) * frame);
    ring_read(ring, r.read, c.block.data(), count, frame);
    uint64_t now = 0;
    int64_t later = 0;
    if (!observe(header, r.generation, now, later)) return;
    r.read = written;
    // The engine came round, or nearly, while this was read (the process was suspended).
    if (now - (written - count) > capacity - capacity / 8) { r.sink->sound(nullptr, 0, lost + count, monotonic(ticks)); return; }
    if (c.muted) std::memset(c.block.data(), 0, c.block.size());
    r.sink->sound(c.block.data(), static_cast<size_t>(count), lost, monotonic(ticks));
}

void run() {
    Client& c = client();
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    for (;;) {
        // Infinite without a recording: the engine signals only while one runs.
        WaitForSingleObject(channel().data, INFINITE);
        std::lock_guard<std::mutex> hold(c.lock);
        for (uint32_t i = 0; i < kStreams; ++i)
            if (c.recordings[i].sink) pump(c, i);
    }
}

}  // namespace

void prepare() { (void)channel(); }

bool present() {
    static std::mutex& lock = *new std::mutex;
    static ULONGLONG asked = 0;
    static bool answer = false;
    if (!channel().requests) return false;
    std::lock_guard<std::mutex> hold(lock);
    const ULONGLONG now = GetTickCount64();
    if (!asked || now - asked > 1000) {
        Answer info{};
        const uint32_t status = ask(Request{kMagic, kInfo, 0, 0, 0, 0, 0, 0}, info);
        answer = status == kOk && info.present;
        asked = now ? now : 1;
    }
    return answer;
}

uint32_t start(const Format& format, Sink* sink) {
    if (!channel().requests) return kNoDevice;
    Client& c = client();
    std::lock_guard<std::mutex> turn(c.changes);
    uint32_t stream = 0;
    {
        std::lock_guard<std::mutex> hold(c.lock);
        while (stream < kStreams && c.recordings[stream].sink) ++stream;
        if (stream == kStreams) return kFailed;
        if (!c.running) {
            c.running = true;
            std::thread(run).detach();
        }
    }
    Answer answer{};
    const uint32_t status = ask(Request{kMagic, kStart, stream, format.rate, format.channels, format.sample, format.use, 0}, answer);
    if (status != kOk) return status;
    std::lock_guard<std::mutex> hold(c.lock);
    c.recordings[stream] = Recording{sink, format, answer.generation, 0};
    return kOk;
}

void stop(Sink* sink) {
    Client& c = client();
    std::lock_guard<std::mutex> turn(c.changes);
    uint32_t stream = 0;
    {
        std::lock_guard<std::mutex> hold(c.lock);
        while (stream < kStreams && c.recordings[stream].sink != sink) ++stream;
        if (stream == kStreams) return;
        c.recordings[stream] = Recording{};
    }
    Answer answer{};
    ask(Request{kMagic, kStop, stream, 0, 0, 0, 0, 0}, answer);
}

void set_muted(bool muted) { client().muted = muted; }
bool muted() { return client().muted; }

}  // namespace androdos::microphone
