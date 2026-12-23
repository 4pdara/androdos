// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// ANDRODOS_BLUETOOTH_TEST: a Bluetooth radio that is not there, with one Low
// Energy device and one classic one a test knows everything about (art/framework/BLUETOOTH-HOST.md, "The
// simulated device"). The engine's own environment turns it on, never the
// manager. It replaces Windows' radio, not the user's decision; only the
// questions about pairing and about turning the radio on are answered Yes.
#include "bluetooth_radio.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace androdos::bluetooth {
namespace {

using std::chrono::milliseconds;

// "AndroDos test", at a random static address; a second device only advertises.
constexpr uint64_t kDevice = 0xF0ADD0510001, kBeacon = 0xF0ADD0510002;
constexpr const char* kName = "AndroDos test";
// "AndroDos echo", headphones with a service that sends back what it gets.
constexpr uint64_t kHeadphones = 0x00ADD0510003;
constexpr const char* kHeadphonesName = "AndroDos echo";
constexpr uint32_t kHeadphonesClass = 0x240418;  // sound and rendering; headphones
constexpr uint8_t kEchoChannel = 5;
constexpr uint16_t kMtuValue = 247;
enum Handle : uint16_t { kAccess = 1, kNameValue = 3, kTest = 16, kReadable = 18, kWritable = 20, kDescribed = 21, kNotifying = 23, kSwitch = 24, kSecret = 26 };

// a9d05100-0000-4000-8000-00616e64726f, and the same with 5101 to 5104; 5120 is the echo, 5121 a service that never answers.
Uuid test_uuid(uint8_t number) { return {0xA9, 0xD0, 0x51, number, 0, 0, 0x40, 0, 0x80, 0, 0, 0x61, 0x6E, 0x64, 0x72, 0x6F}; }

void field(Bytes& data, uint8_t type, const Bytes& value) {
    data.push_back(static_cast<uint8_t>(value.size() + 1));
    data.push_back(type);
    data.insert(data.end(), value.begin(), value.end());
}
Bytes text(const std::string& s) { return Bytes(s.begin(), s.end()); }

// Calls something at a pace until its end.
class Ticker {
public:
    Ticker(milliseconds pace, std::function<void()> tick)
        : thread_([this, pace, tick = std::move(tick)](std::stop_token stop) {
              std::unique_lock<std::mutex> hold(lock_);
              while (!changed_.wait_for(hold, stop, pace, [] { return false; }) && !stop.stop_requested()) tick();
          }) {}

private:
    std::mutex lock_;
    std::condition_variable_any changed_;
    std::jthread thread_;
};

void pause(std::stop_token stop, milliseconds time) {
    std::mutex lock;
    std::condition_variable_any changed;
    std::unique_lock<std::mutex> hold(lock);
    changed.wait_for(hold, stop, time, [] { return false; });
}

struct Device {  // what stays between connections
    std::atomic<bool> paired{false};
};

class SimulatedScan final : public Scan {
public:
    SimulatedScan(bool active, std::function<void(Advert)> found)
        : ticker_(milliseconds(100), [active, found = std::move(found)] {
              Advert a{{kDevice, kRandom}, kConnectable | kScannable, -50, kNoTxPower, {}};
              field(a.data, 0x01, {0x06});  // general discoverable, no classic Bluetooth
              const Uuid service = test_uuid(0);
              field(a.data, 0x07, Bytes(service.rbegin(), service.rend()));
              found(a);
              if (active) {
                  Advert r{{kDevice, kRandom}, kConnectable | kScannable | kResponse, -51, kNoTxPower, {}};
                  field(r.data, 0x09, text(kName));
                  field(r.data, 0xFF, {0xFF, 0xFF, 1, 2, 3});  // the company number for tests
                  found(r);
              }
              Advert b{{kBeacon, kRandom}, 0, -80, 4, {}};
              field(b.data, 0x09, text("AndroDos beacon"));
              found(b);
          }) {}

private:
    Ticker ticker_;
};

class SimulatedPeer final : public Peer {
public:
    SimulatedPeer(uint64_t address, PeerEvents events, std::shared_ptr<Device> device)
        : known_(address == kDevice), events_(std::move(events)), device_(std::move(device)) {}

    uint8_t connect(std::stop_token stop) override {
        if (!known_) return kError;
        pause(stop, milliseconds(50));
        events_.link(true);
        return kSuccess;
    }
    uint16_t mtu() override { return kMtuValue; }
    uint8_t discover(std::stop_token, std::vector<Service>& services) override {
        services = {{short_uuid(0x1800), kAccess, true, {}, {{short_uuid(0x2A00), kNameValue, 0x02, {}}}},
                    {test_uuid(0), kTest, true, {},
                     {{test_uuid(1), kReadable, 0x02, {}},
                      {test_uuid(2), kWritable, 0x0E, {{short_uuid(0x2901), kDescribed}}},
                      {test_uuid(3), kNotifying, 0x30, {{short_uuid(kConfiguration), kSwitch}}},
                      {test_uuid(4), kSecret, 0x02, {}}}}};
        return kSuccess;
    }
    uint8_t read(std::stop_token, uint8_t what, uint16_t handle, Bytes& value) override {
        const std::lock_guard<std::mutex> hold(lock_);
        if (what == kDescriptor) {
            if (handle == kDescribed) value = text("What was written last");
            else if (handle == kSwitch) value = {switch_, 0};
            else return kInvalidHandle;
            return kSuccess;
        }
        switch (handle) {
        case kNameValue: value = text(kName); return kSuccess;
        case kReadable: value = text("readable"); return kSuccess;
        case kWritable: value = written_; return kSuccess;
        case kSecret:
            if (!device_->paired) return kInsufficientAuthentication;
            value = text("secret");
            return kSuccess;
        case kNotifying: return kReadNotPermitted;
        default: return kInvalidHandle;
        }
    }
    // Writing "bye" makes the device go away, "again" makes it say that its services changed.
    uint8_t write(std::stop_token, uint8_t what, uint16_t handle, uint8_t, const Bytes& value) override {
        std::unique_lock<std::mutex> hold(lock_);
        if (what == kDescriptor) {
            if (handle == kDescribed) return kWriteNotPermitted;
            if (handle != kSwitch) return kInvalidHandle;
            if (value.size() != 2 || value[0] > 2 || value[1] != 0) return kNotSupported;
            switch_ = value[0];
            restart(hold);
            return kSuccess;
        }
        if (handle != kWritable) return handle == kReadable || handle == kNotifying || handle == kSecret || handle == kNameValue ? kWriteNotPermitted : kInvalidHandle;
        written_ = value;
        hold.unlock();
        if (value == text("bye")) events_.link(false);
        if (value == text("again")) events_.services_changed();
        return kSuccess;
    }
    uint8_t notify(uint16_t handle, bool on) override {
        if (handle != kNotifying) return kInvalidHandle;
        std::unique_lock<std::mutex> hold(lock_);
        listening_ = on;
        restart(hold);
        return kSuccess;
    }

private:
    // One, two, three... every 100 ms while the device was told to and the app listens.
    void restart(std::unique_lock<std::mutex>& hold) {
        const bool wanted = switch_ != 0 && listening_;
        std::unique_ptr<Ticker> old;
        if (!wanted) old = std::move(ticker_);
        else if (!ticker_) ticker_ = std::make_unique<Ticker>(milliseconds(100), [this] { events_.notified(kNotifying, {++count_}); });
        hold.unlock();
        old.reset();
    }
    const bool known_;
    const PeerEvents events_;
    const std::shared_ptr<Device> device_;
    std::mutex lock_;
    Bytes written_;
    uint8_t switch_ = 0, count_ = 0;
    bool listening_ = false;
    std::unique_ptr<Ticker> ticker_;
};

// The echo keeps 16 KiB; what the app writes beyond that waits until the app
// has read. "bye", written by itself, makes the device close the socket.
class SimulatedStream final : public Stream {
public:
    SimulatedStream(bool echo, bool answers) : echo_(echo), answers_(answers) {}
    uint8_t connect(std::stop_token stop, uint8_t& channel) override {
        pause(stop, echo_ ? milliseconds(50) : milliseconds(answers_ ? 50 : 30000));
        channel = kEchoChannel;
        return echo_ && !stop.stop_requested() ? kSuccess : kError;
    }
    size_t read(std::stop_token stop, uint8_t* data, size_t most) override {
        std::unique_lock<std::mutex> hold(lock_);
        if (!changed_.wait(hold, stop, [this] { return over_ || !kept_.empty(); }) || kept_.empty()) return 0;
        const size_t size = std::min(most, kept_.size());
        std::copy_n(kept_.begin(), size, data);
        kept_.erase(kept_.begin(), kept_.begin() + static_cast<std::ptrdiff_t>(size));
        changed_.notify_all();
        return size;
    }
    bool write(std::stop_token stop, const uint8_t* data, size_t size) override {
        std::unique_lock<std::mutex> hold(lock_);
        if (!changed_.wait(hold, stop, [this] { return over_ || kept_.size() < 16 * 1024; }) || over_) return false;
        if (std::string(data, data + size) == "bye") over_ = true;
        else kept_.insert(kept_.end(), data, data + size);
        changed_.notify_all();
        return true;
    }

private:
    const bool echo_, answers_;
    std::mutex lock_;
    std::condition_variable_any changed_;
    std::deque<uint8_t> kept_;
    bool over_ = false;
};

class SimulatedRadio final : public Radio {
public:
    explicit SimulatedRadio(State state) : state_(state), device_(std::make_shared<Device>()) {}
    Facts facts() override {
        const State now = state_;
        return {now, static_cast<uint8_t>(now == kNone ? 0 : kLowEnergy | kClassic)};
    }
    void watch(std::function<void()> changed) override { changed_ = std::move(changed); }
    std::unique_ptr<Scan> scan(bool active, bool, std::function<void(Advert)> found, std::function<void()>) override {
        if (state_ != kOn) return nullptr;
        return std::make_unique<SimulatedScan>(active, std::move(found));
    }
    std::vector<BondedDevice> bonded(std::stop_token) override {
        std::vector<BondedDevice> result;
        if (state_ == kOn && device_->paired) result.push_back({{kDevice, kRandom}, kLowEnergyOnly, kName});
        if (state_ == kOn && headphones_) result.push_back({{kHeadphones, kPublic}, kClassicOnly, kHeadphonesName});
        return result;
    }
    std::unique_ptr<Peer> peer(const Address& address, PeerEvents events) override {
        return std::make_unique<SimulatedPeer>(state_ == kOn ? address.value : 0, std::move(events), device_);
    }
    bool pair(std::stop_token stop, const Address& address) override {
        // As in Windows a device is found only as what it is.
        const bool device = address.value == kDevice && address.type != kClassicType;
        if (state_ != kOn || (!device && (address.value != kHeadphones || address.type == kRandom))) return false;
        pause(stop, milliseconds(50));
        if (device) {
            device_->paired = true;
            return true;
        }
        // Headphones connect for sound once they are paired.
        std::function<void()> changed;
        {
            const std::lock_guard<std::mutex> hold(lock_);
            headphones_ = true;
            changed = audio_changed_;
        }
        if (changed) changed();
        return true;
    }
    bool paired(std::stop_token, const Address& address) override { return address.value == kDevice ? device_->paired.load() : address.value == kHeadphones && headphones_; }
    bool look(std::stop_token stop, const std::function<void(ClassicDevice)>& found) override {
        if (state_ != kOn) return false;
        for (int i = 0; i < 3 && !stop.stop_requested(); ++i) {
            pause(stop, milliseconds(200));
            if (!stop.stop_requested()) found({kHeadphones, kHeadphonesClass, -60, i ? kHeadphonesName : ""});  // the name comes after the device
        }
        pause(stop, milliseconds(400));
        return true;
    }
    bool details(std::stop_token stop, const Address& address, bool fresh, uint32_t& device_class, std::vector<Uuid>& uuids) override {
        if (state_ != kOn || address.value != kHeadphones || (!fresh && !headphones_)) return false;
        if (fresh) pause(stop, milliseconds(100));
        device_class = kHeadphonesClass;
        uuids = {short_uuid(0x110B), short_uuid(0x111E), test_uuid(0x20), test_uuid(0x21)};
        return true;
    }
    std::vector<AudioDevice> audio(std::stop_token) override {
        if (state_ != kOn || !headphones_) return {};
        return {{kHeadphones, kMedia | kCalls}};
    }
    void watch_audio(std::function<void()> changed) override {
        const std::lock_guard<std::mutex> hold(lock_);
        audio_changed_ = std::move(changed);
    }
    std::unique_ptr<Stream> stream(uint64_t address, const Uuid& service, uint8_t channel, bool) override {
        const bool here = state_ == kOn && address == kHeadphones;
        return std::make_unique<SimulatedStream>(here && (channel ? channel == kEchoChannel : service == test_uuid(0x20)), !here || channel || service != test_uuid(0x21));
    }
    bool turn_on(std::stop_token) override {
        if (state_ == kNone) return false;
        state_ = kOn;
        if (changed_) changed_();
        return true;
    }

private:
    std::atomic<State> state_;
    std::function<void()> changed_;
    const std::shared_ptr<Device> device_;
    std::mutex lock_;
    std::function<void()> audio_changed_;
    std::atomic<bool> headphones_{false};  // paired
};

}  // namespace

std::unique_ptr<Radio> simulated_radio(State state) { return std::make_unique<SimulatedRadio>(state); }

}  // namespace androdos::bluetooth
