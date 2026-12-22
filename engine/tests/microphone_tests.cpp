// SPDX-License-Identifier: Apache-2.0
// The checks of an app's microphone requests, the ring the sound goes through
// and the test tone (engine/src/microphone_protocol.h).
#include "../src/microphone_protocol.h"
#include <atomic>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>

using namespace androdos::microphone;

int main() {
    int failures = 0;
    const auto expect = [&](bool ok, const char* what) {
        if (!ok) { std::printf("FAILED %s\n", what); ++failures; }
    };
    const Request good{kMagic, kStart, 0, 48000, 1, kPcm16, kGeneral, 0};
    expect(valid(good), "a good request");
    const auto refused = [&](auto change, const char* what) {
        Request r = good;
        change(r);
        expect(!valid(r), what);
    };
    refused([](Request& r) { r.magic = 0; }, "magic");
    refused([](Request& r) { r.command = 0; }, "no command");
    refused([](Request& r) { r.command = 4; }, "unknown command");
    refused([](Request& r) { r.stream = kStreams; }, "stream");
    refused([](Request& r) { r.stream = 0xFFFFFFFF; }, "stream -1");
    refused([](Request& r) { r.command = kStop; r.stream = kStreams; }, "stop of no stream");
    refused([](Request& r) { r.rate = 0; }, "rate 0");
    refused([](Request& r) { r.rate = kHighestRate + 1; }, "rate");
    refused([](Request& r) { r.channels = 0; }, "no channels");
    refused([](Request& r) { r.channels = kMostChannels + 1; }, "channels");
    refused([](Request& r) { r.sample = 0; }, "sample");
    refused([](Request& r) { r.use = 2; }, "use");
    refused([](Request& r) { r.reserved = 1; }, "reserved");
    expect(header_offset(kStreams) == ring_offset(0) && ring_offset(kStreams) == kSectionBytes, "the section's layout");

    // The ring over its end, for every frame size, and the silence of no data.
    for (uint32_t channels : {1u, 2u}) {
        for (uint32_t sample : {uint32_t(kPcm16), uint32_t(kFloat)}) {
            const size_t frame = frame_bytes(channels, sample);
            const uint64_t capacity = ring_frames(frame);
            expect(capacity * frame == kRingBytes, "whole frames");
            std::vector<uint8_t> ring(kRingBytes), in(1000 * frame), out(1000 * frame);
            for (size_t i = 0; i < in.size(); ++i) in[i] = static_cast<uint8_t>(i * 7 + 1);
            ring_write(ring.data(), 5 * capacity - 300, in.data(), 1000, frame);
            ring_read(ring.data(), 5 * capacity - 300, out.data(), 1000, frame);
            expect(in == out, "the ring's end");
            ring_write(ring.data(), 5 * capacity - 300, nullptr, 1000, frame);
            ring_read(ring.data(), 5 * capacity - 300, out.data(), 1000, frame);
            expect(out == std::vector<uint8_t>(1000 * frame), "silence");
        }
    }

    // One writer that never waits, one reader: what it reads is right, or it knows that it was late.
    auto header = std::make_unique<StreamHeader>();
    header->generation = 3;
    std::vector<uint8_t> ring(kRingBytes);
    constexpr uint64_t kTotal = 4000000;
    std::thread writer([&] {
        std::vector<int16_t> block(480);
        for (uint64_t at = 0; at < kTotal; at += block.size()) {
            for (size_t i = 0; i < block.size(); ++i) block[i] = static_cast<int16_t>((at + i) * 31);
            ring_write(ring.data(), at, block.data(), block.size(), 2);
            publish(*header, at + block.size(), static_cast<int64_t>((at + block.size()) * 10));
            if (at % 48000 == 0) std::this_thread::yield();
        }
    });
    uint64_t read = 0, wrong = 0, lost = 0;
    std::vector<int16_t> block(4096);
    while (read < kTotal / 480 * 480) {
        uint64_t frames = 0;
        int64_t ticks = 0;
        if (!observe(*header, 3, frames, ticks)) continue;
        if (ticks != static_cast<int64_t>(frames * 10)) ++wrong;
        // Half the ring behind at most, so that the writer does not reach what is being read.
        if (frames - read > ring_frames(2) / 2) { lost += frames - ring_frames(2) / 2 - read; read = frames - ring_frames(2) / 2; }
        const uint64_t count = std::min<uint64_t>(frames - read, block.size());
        ring_read(ring.data(), read, block.data(), count, 2);
        uint64_t now = 0;
        if (!observe(*header, 3, now, ticks) || now - read > ring_frames(2) - 480) { read += count; lost += count; continue; }
        for (uint64_t i = 0; i < count; ++i) wrong += block[i] != static_cast<int16_t>((read + i) * 31);
        read += count;
    }
    writer.join();
    expect(wrong == 0, "frames of one writer");
    uint64_t frames = 0;
    int64_t ticks = 0;
    expect(!observe(*header, 2, frames, ticks), "another recording's header");

    // The tone: 1000 Hz, its levels, and the same an hour later.
    expect(std::lrint(tone(12, 48000, 0) * 32768) == 8192 && std::lrint(tone(36, 48000, 0) * 32768) == -8192 &&
           std::lrint(tone(12, 48000, 1) * 32768) == 4096 && tone(0, 44100, 0) == 0, "the tone's level");
    expect(tone(3600ull * 44100 + 17, 44100, 0) == tone(17, 44100, 0), "the tone after an hour");
    expect(tone_rests(50000000, 10000000) && tone_rests(51999999, 10000000) && !tone_rests(52000000, 10000000) && !tone_rests(59999999, 10000000), "the tone's rests");
    std::printf("%s lost=%llu\n", failures ? "microphone: FAILED" : "microphone: ok", static_cast<unsigned long long>(lost));
    return failures ? 1 : 0;
}
