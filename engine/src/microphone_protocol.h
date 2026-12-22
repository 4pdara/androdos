// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The microphone between the engine (microphone.cpp, outside the AppContainer)
// and the app's process (art/framework/windows/microphone_client.cpp), see
// art/framework/MEDIA-HOST.md, "The microphone". No Windows header: the
// checks and the ring also run in engine/tests/microphone_tests.cpp.
//
// The app writes a Request on one pipe and reads an Answer on another, in
// turn. Sound goes through a section the app can only read: kStreams rings,
// each behind a StreamHeader. The engine never waits for the app and reads
// nothing from it but requests: a reader that falls behind loses the oldest
// frames and sees it from the count.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace androdos::microphone {

constexpr uint32_t kMagic = 0x314D4441;  // "ADM1"
constexpr uint32_t kStreams = 4;         // recordings of one app at the same time
constexpr size_t kRingBytes = 512 * 1024;
constexpr uint32_t kLowestRate = 4000, kHighestRate = 192000, kMostChannels = 2;

enum Command : uint32_t { kInfo = 1, kStart = 2, kStop = 3 };
enum Sample : uint32_t { kPcm16 = 1, kFloat = 2 };
enum Use : uint32_t { kGeneral = 0, kCall = 1 };  // which of Windows' default devices
enum Status : uint32_t {
    kOk = 0,
    kNotAllowed = 1,  // the user did not allow this app the microphone
    kNoDevice = 2,
    kBlocked = 3,     // Windows' own privacy setting refuses desktop programs
    kFailed = 4,
    kBadRequest = 5
};

struct Request {
    uint32_t magic, command, stream, rate, channels, sample, use, reserved;
};
struct Answer {
    uint32_t magic, status;
    uint32_t present;     // kInfo: a capture device exists
    uint32_t generation;  // kStart: the recording this stream's header now counts
};
static_assert(sizeof(Request) == 32 && sizeof(Answer) == 16);

// Written by the engine only. sequence is odd while it changes the rest.
struct StreamHeader {
    std::atomic<uint32_t> sequence;
    std::atomic<uint32_t> generation;
    std::atomic<uint64_t> frames;  // written to the ring since the recording started
    std::atomic<int64_t> ticks;    // QueryPerformanceCounter when the last of them was recorded
    std::atomic<uint32_t> running;
    uint32_t padding[9];
};
static_assert(sizeof(StreamHeader) == 64 && std::atomic<uint64_t>::is_always_lock_free);

constexpr size_t kSectionBytes = kStreams * (sizeof(StreamHeader) + kRingBytes);
constexpr size_t header_offset(uint32_t stream) { return stream * sizeof(StreamHeader); }
constexpr size_t ring_offset(uint32_t stream) { return kStreams * sizeof(StreamHeader) + stream * kRingBytes; }

constexpr size_t frame_bytes(uint32_t channels, uint32_t sample) { return channels * (sample == kFloat ? 4u : 2u); }
constexpr uint64_t ring_frames(size_t frame) { return kRingBytes / frame; }

// Every field of a request is the app's and is checked before it is used.
inline bool valid(const Request& r) {
    if (r.magic != kMagic || r.reserved != 0) return false;
    if (r.command == kInfo) return true;
    if (r.stream >= kStreams) return false;
    if (r.command == kStop) return true;
    return r.command == kStart && r.rate >= kLowestRate && r.rate <= kHighestRate && r.channels >= 1 && r.channels <= kMostChannels &&
           (r.sample == kPcm16 || r.sample == kFloat) && (r.use == kGeneral || r.use == kCall);
}

// count frames at position at (frames from the start) into the ring; null: silence.
inline void ring_write(uint8_t* ring, uint64_t at, const void* frames, uint64_t count, size_t frame) {
    const uint64_t capacity = ring_frames(frame);
    const auto* from = static_cast<const uint8_t*>(frames);
    while (count) {
        const uint64_t place = at % capacity, part = std::min(count, capacity - place);
        const size_t bytes = static_cast<size_t>(part) * frame;
        if (from) { std::memcpy(ring + place * frame, from, bytes); from += bytes; }
        else std::memset(ring + place * frame, 0, bytes);
        at += part;
        count -= part;
    }
}
inline void ring_read(const uint8_t* ring, uint64_t at, void* frames, uint64_t count, size_t frame) {
    const uint64_t capacity = ring_frames(frame);
    auto* to = static_cast<uint8_t*>(frames);
    while (count) {
        const uint64_t place = at % capacity, part = std::min(count, capacity - place);
        const size_t bytes = static_cast<size_t>(part) * frame;
        std::memcpy(to, ring + place * frame, bytes);
        to += bytes;
        at += part;
        count -= part;
    }
}

// What the engine publishes after it wrote frames into the ring.
inline void publish(StreamHeader& h, uint64_t frames, int64_t ticks) {
    h.sequence.fetch_add(1, std::memory_order_acq_rel);
    h.frames.store(frames, std::memory_order_release);
    h.ticks.store(ticks, std::memory_order_release);
    h.sequence.fetch_add(1, std::memory_order_acq_rel);
}
// frames and ticks of one moment; false when the header kept changing.
inline bool observe(const StreamHeader& h, uint32_t generation, uint64_t& frames, int64_t& ticks) {
    for (int attempt = 0; attempt < 1000; ++attempt) {
        const uint32_t before = h.sequence.load(std::memory_order_acquire);
        if (before & 1) continue;
        frames = h.frames.load(std::memory_order_acquire);
        ticks = h.ticks.load(std::memory_order_acquire);
        const uint32_t which = h.generation.load(std::memory_order_acquire);
        if (h.sequence.load(std::memory_order_acquire) == before) return which == generation;
    }
    return false;
}

// The test source (ANDRODOS_MICROPHONE_TEST=1 in the engine's environment): a
// sine of 1000 Hz from the recording's first frame, a quarter of full scale in
// the first channel (8192 of 32768) and half of that in the second.
constexpr double kToneHertz = 1000.0, kToneLevel = 0.25;
inline double tone(uint64_t frame, uint32_t rate, uint32_t channel) {
    // The phase from the frame's number modulo one second: exact for hours of tone.
    return kToneLevel / (channel + 1) * std::sin(6.283185307179586 * kToneHertz * static_cast<double>(frame % rate) / rate);
}
// ANDRODOS_MICROPHONE_TEST=2: silent for the first fifth of every second of the
// performance counter, as the test camera's pictures are grey then (camera_frame.h).
inline bool tone_rests(int64_t ticks, int64_t second) { return ticks % second < second / 5; }

}  // namespace androdos::microphone
