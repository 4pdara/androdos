// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Where the mixer's sound goes (audio_flinger.cpp, art/framework/MEDIA-HOST.md
// "An output that goes away"): an output device while there is one, else the
// capture sink, which only keeps the 48 kHz clock. A device can go away at any
// moment (headphones taken out, Bluetooth headphones switched off, Windows'
// audio service restarted) and another can come later: the mixer goes from one
// to the other between two periods, so the tracks' positions go on.
// Portable: nothing of Windows is named here, the clock is given
// (engine/tests/audio_output_tests.cpp).
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace androdos::audio {

constexpr int64_t kSecondNs = INT64_C(1000000000);

// An output device that is open. Every call but the destructor can find that
// the device is gone (false); it is closed then and never used again.
class Endpoint {
public:
    virtual ~Endpoint() = default;
    virtual size_t bufferFrames() const = 0;
    virtual bool start() = 0;
    virtual void stop() = 0;                             // and empties it
    virtual bool queued(size_t& frames) = 0;             // written and not played yet
    virtual bool write(const int16_t* frames, size_t count) = 0;
};

// The mixer thread's output. rate: frames a second; period: the mixer's.
class Output {
public:
    // A device that takes nothing for this long is as good as gone (a driver
    // that stalls instead of failing).
    static constexpr int64_t kStalled = 3 * kSecondNs;

    Output(uint32_t rate, size_t period, int64_t (*clock)()) : rate_(rate), period_(period), clock_(clock) {}
    bool device() const { return device_ != nullptr; }
    size_t bufferFrames() const { return device_ ? device_->bufferFrames() : 0; }
    // How many times a device went away.
    unsigned lost() const { return lost_; }

    // A device was opened: the sound goes there from now on.
    void attach(std::unique_ptr<Endpoint> device) {
        device_ = std::move(device);
        roomy_ = clock_();
        if (started_ && device_ && !device_->start()) lose(0);
    }
    // The output starts empty: a device takes its whole buffer at once, and the
    // capture sink one period at once (its clock starts a period back), so a
    // track that becomes ready is played, and has a position, at once.
    void start() {
        if (started_) return;
        started_ = true;
        roomy_ = clock_();
        origin_ = roomy_ - static_cast<int64_t>(period_) * kSecondNs / rate_;
        frames_ = 0;
        if (device_ && !device_->start()) lose(0);
    }
    void stop() {
        if (!started_) return;
        started_ = false;
        if (device_) device_->stop();
    }
    // Frames the output can take now.
    size_t writable() {
        if (device_) {
            size_t queued = 0;
            const int64_t now = clock_();
            if (!device_->queued(queued)) lose(0);
            else {
                const size_t room = queued < device_->bufferFrames() ? device_->bufferFrames() - queued : 0;
                if (room >= period_) roomy_ = now;
                if (now - roomy_ <= kStalled) return room;
                lose(0);
            }
        }
        const double due = static_cast<double>(clock_() - origin_) * rate_ / static_cast<double>(kSecondNs);
        return due > static_cast<double>(frames_)
            ? static_cast<size_t>(std::min<uint64_t>(static_cast<uint64_t>(due) - frames_, 4 * period_)) : 0;
    }
    void write(const int16_t* frames, size_t count) {
        if (device_) {
            if (device_->write(frames, count)) return;
            // The tracks gave these already: they count as played, and the clock waits for them.
            lose(count);
            return;
        }
        frames_ += count;
    }

private:
    void lose(uint64_t ahead) {
        device_.reset();
        ++lost_;
        origin_ = clock_();
        frames_ = ahead;
    }

    const uint32_t rate_;
    const size_t period_;
    int64_t (*const clock_)();
    std::unique_ptr<Endpoint> device_;
    bool started_ = false;
    unsigned lost_ = 0;
    int64_t origin_ = 0;    // the capture sink's clock: when frame 0 was due
    uint64_t frames_ = 0;   // what the capture sink took since
    int64_t roomy_ = 0;     // when the device last had room for a period
};

// When to try for a device again while sound plays without one: at once after
// one went away (Windows has usually chosen another by then), then after half a
// second, one and two, and every two seconds from there. Windows also says when
// the default device changes (soon()).
class Retry {
public:
    static constexpr int64_t kFirst = kSecondNs / 2, kMost = 2 * kSecondNs;
    void lost(int64_t now) { next_ = now; pause_ = kFirst; }
    void absent(int64_t now) { next_ = now + kMost; pause_ = kMost; }  // there was none to begin with
    void failed(int64_t now) { next_ = now + pause_; pause_ = std::min(2 * pause_, kMost); }
    void soon(int64_t now) { next_ = std::min(next_, now); }
    int64_t left(int64_t now) const { return std::max<int64_t>(0, next_ - now); }

private:
    int64_t next_ = 0, pause_ = kFirst;
};

// Tests only (ANDRODOS_AUDIO_TEST, audio_flinger.cpp): a device that plays at
// the right pace into nothing and goes away after it played for `life`
// nanoseconds (0: never), since a CI machine has no sound device.
class TestEndpoint final : public Endpoint {
public:
    TestEndpoint(uint32_t rate, size_t buffer, int64_t life, int64_t (*clock)()) : rate_(rate), buffer_(buffer), life_(life), clock_(clock) {}
    size_t bufferFrames() const override { return buffer_; }
    bool start() override {
        if (gone_) return false;
        since_ = clock_();
        written_ = 0;
        return playing_ = true;
    }
    void stop() override {
        if (playing_) played_ += clock_() - since_;
        playing_ = false;
        written_ = 0;
    }
    bool queued(size_t& frames) override {
        const int64_t now = clock_();
        if (life_ && playing_ && played_ + now - since_ >= life_) gone_ = true;
        if (gone_) return false;
        const uint64_t out = playing_ ? static_cast<uint64_t>(static_cast<double>(now - since_) * rate_ / static_cast<double>(kSecondNs)) : 0;
        if (out > written_) {  // it ran dry: silence was heard
            since_ += static_cast<int64_t>(static_cast<double>(out - written_) * static_cast<double>(kSecondNs) / rate_);
            frames = 0;
        } else frames = static_cast<size_t>(written_ - out);
        return true;
    }
    bool write(const int16_t*, size_t count) override {
        size_t waiting = 0;
        if (!queued(waiting) || waiting + count > buffer_) return false;
        written_ += count;
        return true;
    }

private:
    const uint32_t rate_;
    const size_t buffer_;
    const int64_t life_;
    int64_t (*const clock_)();
    int64_t since_ = 0, played_ = 0;
    uint64_t written_ = 0;
    bool playing_ = false, gone_ = false;
};

}  // namespace androdos::audio
