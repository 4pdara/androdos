// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What the Bluetooth broker needs of a radio (art/framework/BLUETOOTH-HOST.md).
// Two of them: Windows' (bluetooth_windows.cpp) and the simulated device of the
// tests (bluetooth_simulated.cpp).
#pragma once
#include "bluetooth_wire.h"
#include <functional>
#include <memory>
#include <stop_token>

namespace androdos::bluetooth {

struct Facts {
    State state = kNone;  // kOn, kOff or kNone
    uint8_t features = 0;
};
struct Advert {
    Address address{};
    uint8_t flags = 0;
    int8_t rssi = 0, tx_power = kNoTxPower;
    Bytes data;
};
struct BondedDevice {
    Address address{};
    uint8_t kind = kLowEnergyOnly;
    std::string name;  // UTF-8
};

// What a connection says without being asked, from any thread.
struct PeerEvents {
    std::function<void(bool up)> link;
    std::function<void(uint16_t handle, Bytes value)> notified;
    std::function<void(uint16_t mtu)> mtu;
    std::function<void()> services_changed;
};

// One device an app is connected to, or connects to. One thread calls it; a
// call that waits ends soon after stop is requested. Its end closes the
// connection. Every number a call returns is a status (kSuccess...).
class Peer {
public:
    virtual ~Peer() = default;
    // Asks for the connection; events.link(true) tells when it is there. Not
    // kSuccess: this radio does not know the device (now).
    virtual uint8_t connect(std::stop_token stop) = 0;
    virtual uint16_t mtu() = 0;
    virtual uint8_t discover(std::stop_token stop, std::vector<Service>& services) = 0;
    virtual uint8_t read(std::stop_token stop, uint8_t what, uint16_t handle, Bytes& value) = 0;
    virtual uint8_t write(std::stop_token stop, uint8_t what, uint16_t handle, uint8_t type, const Bytes& value) = 0;
    // Whether this app's side listens; the device is told by writing kConfiguration.
    virtual uint8_t notify(uint16_t handle, bool on) = 0;
};

// Adverts while it exists.
class Scan {
public:
    virtual ~Scan() = default;
};

// A classic device nearby.
struct ClassicDevice {
    uint64_t address = 0;
    uint32_t device_class = kUncategorized;
    int8_t rssi = kNoRssi;
    std::string name;  // UTF-8
};
struct AudioDevice {
    uint64_t address = 0;
    uint8_t profiles = 0;  // kMedia, kCalls: what is connected
};

// An RFCOMM connection. One thread connects and reads, another writes, and
// what waits ends soon after stop is requested. Its end closes the connection.
class Stream {
public:
    virtual ~Stream() = default;
    virtual uint8_t connect(std::stop_token stop, uint8_t& channel) = 0;  // a status
    // At least one byte, at most as many; 0: no more come.
    virtual size_t read(std::stop_token stop, uint8_t* data, size_t most) = 0;
    virtual bool write(std::stop_token stop, const uint8_t* data, size_t size) = 0;  // all of it
};

// Several threads call it. Its functions may wait, and end soon after stop is requested.
class Radio {
public:
    virtual ~Radio() = default;
    virtual Facts facts() = 0;
    // Calls changed, from any thread, when facts() has changed. Once.
    virtual void watch(std::function<void()> changed) = 0;
    // null: the scan could not start. failed: it ended by itself.
    virtual std::unique_ptr<Scan> scan(bool active, bool extended, std::function<void(Advert)> found, std::function<void()> failed) = 0;
    virtual std::vector<BondedDevice> bonded(std::stop_token stop) = 0;
    virtual std::unique_ptr<Peer> peer(const Address& address, PeerEvents events) = 0;
    // Asks the user what the device wants to have confirmed. Whether they are paired now.
    virtual bool pair(std::stop_token stop, const Address& address) = 0;
    virtual bool paired(std::stop_token stop, const Address& address) = 0;
    // Looks for classic devices, as long as a phone does or until stop; a device
    // may be found more than once. false: it could not.
    virtual bool look(std::stop_token stop, const std::function<void(ClassicDevice)>& found) = 0;
    // The class of a classic device and its services; fresh: the device is asked,
    // else what is known here. false: it did not answer, or nothing is known.
    virtual bool details(std::stop_token stop, const Address& address, bool fresh, uint32_t& device_class, std::vector<Uuid>& uuids) = 0;
    // The devices connected for sound now, as far as it is known.
    virtual std::vector<AudioDevice> audio(std::stop_token stop) = 0;
    // Calls changed, from any thread, when audio() may have changed. Once.
    virtual void watch_audio(std::function<void()> changed) = 0;
    // channel 0: the one the device has for the service. secure: only when paired, encrypted.
    virtual std::unique_ptr<Stream> stream(uint64_t address, const Uuid& service, uint8_t channel, bool secure) = 0;
    // Asks the user, then turns the radio on.
    virtual bool turn_on(std::stop_token stop) = 0;
};

// ANDRODOS_BLUETOOTH_TEST=1 (a device is there), off (the radio is off) and none (no radio).
std::unique_ptr<Radio> simulated_radio(State state);

}  // namespace androdos::bluetooth
