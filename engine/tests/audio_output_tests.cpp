// SPDX-License-Identifier: Apache-2.0
// The mixer's output while devices come and go (art/framework/windows/audio_output.h),
// on a clock of the test's own: the frames taken keep real time through every
// change, whatever goes wrong first, and a device is asked for with pauses.
#include "../../art/framework/windows/audio_output.h"
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

using namespace androdos::audio;

namespace {
constexpr uint32_t kRate = 48000;
constexpr size_t kPeriod = 480, kBuffer = 1920;
constexpr int64_t kMs = 1000000;
int64_t now = 5 * kSecondNs;
int64_t clock_now() { return now; }

// A device that fails where the test says.
struct Faulty : Endpoint {
    bool start_ok = true, queued_ok = true, write_ok = true, stalled = false;
    size_t waiting = 0;
    int* closed = nullptr;
    ~Faulty() override { if (closed) ++*closed; }
    size_t bufferFrames() const override { return kBuffer; }
    bool start() override { return start_ok; }
    void stop() override { waiting = 0; }
    bool queued(size_t& frames) override { frames = stalled ? kBuffer : waiting; return queued_ok; }
    bool write(const int16_t*, size_t count) override { if (write_ok) waiting += count; return write_ok; }
};

// The mixer's loop (audio_flinger.cpp) for a time: what it took, and the longest time without taking any.
struct Took { uint64_t frames = 0; int64_t longest = 0; bool even = true; };
Took play(Output& output, int64_t time, int64_t step = 2 * kMs) {
    Took took;
    std::vector<int16_t> silence(4 * kBuffer * 2);
    int64_t last = now;
    for (const int64_t end = now + time; now < end;) {
        output.start();
        size_t frames = output.writable();
        if (frames < kPeriod) { now += step; continue; }
        frames -= frames % kPeriod;
        took.even = took.even && frames * 2 <= silence.size();
        output.write(silence.data(), frames);
        took.frames += frames;
        took.longest = std::max(took.longest, now - last);
        last = now;
    }
    took.longest = std::max(took.longest, now - last);
    return took;
}
bool near(uint64_t frames, int64_t time, size_t most) {
    const double want = static_cast<double>(time) * kRate / static_cast<double>(kSecondNs);
    return std::abs(static_cast<double>(frames) - want) <= static_cast<double>(most);
}
}  // namespace

int main() {
    int failures = 0;
    const auto expect = [&](bool ok, const char* what) {
        if (!ok) { std::printf("FAILED %s\n", what); ++failures; }
    };

    {   // No device at all: the capture sink keeps the clock, one period ahead.
        Output output(kRate, kPeriod, clock_now);
        output.start();
        expect(!output.device() && output.writable() == kPeriod, "the sink takes a period at once");
        const Took took = play(output, 3 * kSecondNs);
        expect(near(took.frames, 3 * kSecondNs, kPeriod) && took.longest <= 14 * kMs && took.even, "the sink's pace");
        now += 10 * kSecondNs;  // the mixer thread did not run for a while
        expect(output.writable() == 4 * kPeriod, "the sink asks for no more than four periods at once");
    }
    {   // A device goes away while it plays, and another comes 700 ms later.
        Output output(kRate, kPeriod, clock_now);
        output.attach(std::make_unique<TestEndpoint>(kRate, kBuffer, 500 * kMs, clock_now));
        Took took = play(output, 400 * kMs);
        expect(output.device() && output.lost() == 0 && near(took.frames, 400 * kMs, kBuffer), "the device plays");
        took = play(output, 800 * kMs);
        expect(!output.device() && output.lost() == 1, "the device went away");
        expect(near(took.frames, 800 * kMs, 2 * kPeriod) && took.longest <= 24 * kMs, "time goes on without a device");
        output.attach(std::make_unique<TestEndpoint>(kRate, kBuffer, 0, clock_now));
        took = play(output, 5 * kSecondNs);
        expect(output.device() && output.lost() == 1 && near(took.frames, 5 * kSecondNs, kBuffer + kPeriod) && took.longest <= 14 * kMs, "the next device plays on");
        // A pause and a start on the same device.
        output.stop();
        now += 3 * kSecondNs;
        took = play(output, kSecondNs);
        expect(output.device() && near(took.frames, kSecondNs, kBuffer), "the device after a pause");
    }
    {   // Failing at each call: it is closed at once, and nothing stops or is counted twice.
        for (int where = 0; where < 4; ++where) {
            int closed = 0;
            Output output(kRate, kPeriod, clock_now);
            auto device = std::make_unique<Faulty>();
            Faulty* const faulty = device.get();
            faulty->closed = &closed;
            if (where == 0) faulty->start_ok = false;
            if (where == 1) faulty->queued_ok = false;
            if (where == 2) faulty->write_ok = false;
            if (where == 3) faulty->stalled = true;
            output.attach(std::move(device));
            const int64_t before = where == 3 ? Output::kStalled + 100 * kMs : 0;
            const Took dead = play(output, before + 2 * kMs);
            expect(closed == 1 && !output.device() && output.lost() == 1, "a failing device is closed");
            const Took took = play(output, 2 * kSecondNs);
            expect(near(took.frames, 2 * kSecondNs, 4 * kPeriod) && took.longest <= 52 * kMs, "time goes on after a failure");
            expect(where == 3 || dead.frames <= kBuffer, "no frames twice");
        }
    }
    {   // A device that comes while nothing plays waits for the next start.
        Output output(kRate, kPeriod, clock_now);
        auto device = std::make_unique<Faulty>();
        device->start_ok = false;
        output.attach(std::move(device));
        expect(output.device(), "an idle device is not asked");
        output.start();
        expect(!output.device() && output.writable() == 0, "gone at the start: the clock begins there");
    }
    {   // The tries: at once after a loss, then further apart, never in a loop.
        Retry retry;
        retry.lost(now);
        int tries = 0;
        for (const int64_t end = now + 20 * kSecondNs; now < end; now += 10 * kMs)
            if (!retry.left(now)) { ++tries; retry.failed(now); }
        expect(tries == 12, "at 0, 0.5 and 1.5 seconds, then every two");
        retry.soon(now);
        expect(retry.left(now) == 0, "a new default device is tried at once");
        retry.absent(now);
        expect(retry.left(now) == Retry::kMost, "none to begin with: not at once");
        retry.soon(now + kMs);
        expect(retry.left(now) == kMs, "soon() only makes it sooner");
    }
    std::printf("%s\n", failures ? "audio output: FAILED" : "audio output: ok");
    return failures ? 1 : 0;
}
