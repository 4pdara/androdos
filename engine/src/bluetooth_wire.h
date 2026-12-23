// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What passes between an app and the engine's Bluetooth broker
// (art/framework/BLUETOOTH-HOST.md): frames of a 16-byte head and a payload,
// little-endian. Used by engine/src/bluetooth_session.cpp, by the app's natives
// (art/windows/java/framework_bluetooth.cpp, the heads only) and written by hand
// in HostBluetoothSource.java. No Windows header is needed.
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace androdos::bluetooth {

constexpr uint32_t kMagic = 0x31544241;  // "ABT1"
constexpr uint32_t kMostCommand = 600, kMostEvent = 64 * 1024;  // payloads
constexpr uint32_t kMostValue = 512;                            // of an attribute
constexpr uint32_t kMostId = 0x7FFFFFFF;
constexpr uint64_t kMostAddress = 0xFFFFFFFFFFFF;

enum Verb : uint32_t {
    kQuery = 1,       // -
    kScan = 2,        // u8 active, u8 extended
    kStopScan = 3,    // -
    kBonded = 4,      // -
    kPair = 5,        // u48 address (in a u64), u8 type
    kTurnOn = 6,      // -
    kLook = 7,        // - (classic devices nearby)
    kStopLooking = 8, // -
    kDetails = 9,     // u64 address, u8 type, u8 fresh: ask the device itself
    kAudio = 10,      // -
    kConnect = 16,    // u64 address, u8 type, u8 direct
    kDisconnect = 17, // -
    kDiscover = 18,   // -
    kRead = 19,       // u16 handle, u8 what, u8 authenticate
    kWrite = 20,      // u16 handle, u8 what, u8 authenticate, u8 type, value
    kNotify = 21,     // u16 handle, u8 on
    // Sockets (RFCOMM). Their numbers are apart from the connections'.
    kOpenSocket = 32,   // u64 address, u8 secure, u8 channel (0: by the service), uuid
    kSocketWrite = 33,  // data
    kSocketMore = 34,   // u32 bytes the app has taken: so many more may come
    kCloseSocket = 35,  // -
};
enum Kind : uint32_t {
    kState = 1,          // u8 state, u8 features
    kAdvert = 2,         // u64 address, u8 type, u8 flags, i8 rssi, i8 tx power, data
    kScanEnded = 3,      // u8 reason
    kBondedList = 4,     // u16 count; each u64 address, u8 type, u8 kind, u8 length, name
    kBond = 5,           // u64 address, u8 type, u8 bond
    kTurnedOn = 6,       // u8 yes
    kFound = 7,          // u64 address, u32 class, i8 rssi, name
    kLookEnded = 8,      // u8 reason, as kScanEnded
    kDetailsList = 9,    // u64 address, u8 status, u8 fresh, u32 class, u16 count, uuids
    kAudioList = 10,     // u16 count; each u64 address, u8 profiles
    kConnected = 16,     // u16 mtu
    kDisconnected = 17,  // u8 status
    kServices = 18,      // u8 status, u16 count, services (write_services)
    kReadDone = 19,      // u8 status, u16 handle, u8 what, value
    kWriteDone = 20,     // u8 status, u16 handle, u8 what
    kNotified = 21,      // u16 handle, value
    kMtu = 22,           // u16 mtu
    kServicesChanged = 23,
    kSocketOpened = 32,  // u8 channel
    kSocketData = 33,    // data
    kSocketTaken = 34,   // u32 bytes the device has taken: so many more may be written
    kSocketClosed = 35,  // u8 status; the last about it
};
enum State : uint8_t { kOn = 1, kOff = 2, kNone = 3, kRefused = 4 };
constexpr uint8_t kLowEnergy = 1, kClassic = 2, kExtended = 4;               // features
constexpr uint8_t kPublic = 0, kRandom = 1, kUnknownType = 2;                // types of an address
constexpr uint8_t kClassicType = 3;  // the device is meant as a classic one (kPair, kDetails)
constexpr uint8_t kConnectable = 1, kScannable = 2, kResponse = 4, kLong = 8;  // flags of an advert
enum ScanEnd : uint8_t { kStopped = 0, kScanRefused = 1, kScanFailed = 2 };
constexpr uint8_t kClassicOnly = 1, kLowEnergyOnly = 2, kBoth = 3;           // kinds of a bonded device
enum Bond : uint8_t { kNotBonded = 0, kBonding = 1, kIsBonded = 2 };
constexpr uint8_t kCharacteristic = 0, kDescriptor = 1;
constexpr uint8_t kNoResponse = 1, kWithResponse = 2, kSigned = 4;           // how to write, Android's numbers
// The ATT protocol's and Android's own numbers for how something ended.
constexpr uint8_t kSuccess = 0, kInvalidHandle = 0x01, kReadNotPermitted = 0x02, kWriteNotPermitted = 0x03, kInsufficientAuthentication = 0x05,
                  kNotSupported = 0x06, kError = 0x85, kConnectTimeout = 0x93, kLinkTimeout = 0x08;  // the last: the device went out of reach
constexpr int8_t kNoTxPower = 127, kNoRssi = 127;
constexpr uint32_t kUncategorized = 0x1F00;             // class of a device that says none
constexpr uint8_t kMedia = 1, kCalls = 2;               // profiles: A2DP, HFP
constexpr uint8_t kMostChannel = 30;                    // of RFCOMM
constexpr uint32_t kSocketWindow = 64 * 1024;           // bytes on their way, each direction of a socket
constexpr uint32_t kMostData = 4096;                    // of a kSocketData

using Bytes = std::vector<uint8_t>;
using Uuid = std::array<uint8_t, 16>;  // as it is written: most significant byte first

struct Head {
    uint32_t magic, verb, id, size;
};
static_assert(sizeof(Head) == 16);

// A command's head and payload size; the payload's fields are checked by parse().
inline bool valid_command(const Head& h) {
    if (h.magic != kMagic || h.size > kMostCommand) return false;
    if (h.verb >= kQuery && h.verb <= kAudio) return h.id == 0;
    return ((h.verb >= kConnect && h.verb <= kNotify) || (h.verb >= kOpenSocket && h.verb <= kCloseSocket)) && h.id >= 1 && h.id <= kMostId;
}
inline bool valid_event(const Head& h) {
    if (h.magic != kMagic || h.size > kMostEvent) return false;
    if (h.verb >= kState && h.verb <= kAudioList) return h.id == 0;
    return ((h.verb >= kConnected && h.verb <= kServicesChanged) || (h.verb >= kSocketOpened && h.verb <= kSocketClosed)) && h.id >= 1 && h.id <= kMostId;
}

class Writer {
public:
    Writer(uint32_t verb, uint32_t id = 0) {
        for (const uint32_t value : {kMagic, verb, id, 0u}) number(value, 4);
    }
    Writer& u8(uint32_t v) { return number(v, 1); }
    Writer& u16(uint32_t v) { return number(v, 2); }
    Writer& u32(uint32_t v) { return number(v, 4); }
    Writer& u64(uint64_t v) { return number(v, 8); }
    Writer& raw(const uint8_t* data, size_t size) {
        if (size) bytes_.insert(bytes_.end(), data, data + size);
        return *this;
    }
    Writer& raw(const Bytes& data) { return raw(data.data(), data.size()); }
    Writer& uuid(const Uuid& data) { return raw(data.data(), data.size()); }
    size_t payload() const { return bytes_.size() - sizeof(Head); }
    Bytes take() {
        const uint32_t size = static_cast<uint32_t>(payload());
        for (size_t i = 0; i < 4; ++i) bytes_[12 + i] = static_cast<uint8_t>(size >> (8 * i));
        return std::move(bytes_);
    }
    Bytes take_payload() const { return Bytes(bytes_.begin() + sizeof(Head), bytes_.end()); }

private:
    Writer& number(uint64_t v, int size) {
        for (int i = 0; i < size; ++i) bytes_.push_back(static_cast<uint8_t>(v >> (8 * i)));
        return *this;
    }
    Bytes bytes_;
};

// Reads a payload; past its end everything is 0 and done() is false.
class Reader {
public:
    Reader(const uint8_t* data, size_t size) : data_(data), left_(size) {}
    explicit Reader(const Bytes& data) : Reader(data.data(), data.size()) {}
    uint8_t u8() { return static_cast<uint8_t>(number(1)); }
    uint16_t u16() { return static_cast<uint16_t>(number(2)); }
    uint32_t u32() { return static_cast<uint32_t>(number(4)); }
    uint64_t u64() { return number(8); }
    Bytes raw(size_t size) {
        if (size > left_) { short_ = true; size = 0; }
        Bytes result(data_, data_ + size);
        data_ += size;
        left_ -= size;
        return result;
    }
    Bytes rest() { return raw(left_); }
    Uuid uuid() {
        Uuid result{};
        const Bytes data = raw(result.size());
        if (data.size() == result.size()) std::memcpy(result.data(), data.data(), result.size());
        return result;
    }
    bool okay() const { return !short_; }
    bool done() const { return !short_ && left_ == 0; }

private:
    uint64_t number(size_t size) {
        if (size > left_) { short_ = true; left_ = 0; return 0; }
        uint64_t v = 0;
        for (size_t i = 0; i < size; ++i) v |= static_cast<uint64_t>(data_[i]) << (8 * i);
        data_ += size;
        left_ -= size;
        return v;
    }
    const uint8_t* data_;
    size_t left_;
    bool short_ = false;
};

struct Address {
    uint64_t value = 0;
    uint8_t type = kUnknownType;
};

// A command as the broker uses it.
struct Command {
    uint32_t verb = 0, id = 0;
    Address address{};
    uint16_t handle = 0;
    uint8_t what = 0, type = 0, channel = 0;
    uint32_t count = 0;
    Uuid uuid{};
    bool active = false, extended = false, direct = false, authenticate = false, on = false, fresh = false, secure = false;
    Bytes value;
};

// false for anything that is not exactly as written above. The app is not trusted.
inline bool parse(const Head& head, const Bytes& payload, Command& c) {
    if (!valid_command(head) || payload.size() != head.size) return false;
    Reader in(payload);
    bool flags = true;  // every yes or no is 0 or 1
    const auto yes = [&] {
        const uint8_t v = in.u8();
        flags = flags && v <= 1;
        return v == 1;
    };
    const auto address = [&](uint8_t most) {
        c.address.value = in.u64();
        c.address.type = in.u8();
        flags = flags && c.address.value != 0 && c.address.value <= kMostAddress && c.address.type <= most;
    };
    const auto attribute = [&] {
        c.handle = in.u16();
        c.what = in.u8();
        flags = flags && c.what <= kDescriptor;
        c.authenticate = yes();
    };
    c.verb = head.verb;
    c.id = head.id;
    switch (head.verb) {
    case kScan: c.active = yes(); c.extended = yes(); break;
    case kPair: address(kClassicType); break;
    case kDetails: address(kClassicType); c.fresh = yes(); break;
    case kConnect: address(kUnknownType); c.direct = yes(); break;
    case kRead: attribute(); break;
    case kWrite:
        attribute();
        c.type = in.u8();
        c.value = in.rest();
        flags = flags && (c.type == kNoResponse || c.type == kWithResponse || c.type == kSigned) && c.value.size() <= kMostValue;
        break;
    case kNotify: c.handle = in.u16(); c.on = yes(); break;
    case kOpenSocket:
        c.address = {in.u64(), kClassicType};
        c.secure = yes();
        c.channel = in.u8();
        c.uuid = in.uuid();
        flags = flags && c.address.value != 0 && c.address.value <= kMostAddress && c.channel <= kMostChannel && (c.channel != 0 || c.uuid != Uuid{});
        break;
    case kSocketWrite: c.value = in.rest(); flags = !c.value.empty() && c.value.size() <= kMostValue; break;
    case kSocketMore: c.count = in.u32(); flags = c.count != 0 && c.count <= kSocketWindow; break;
    default: break;
    }
    return flags && in.done();
}

struct Descriptor {
    Uuid uuid{};
    uint16_t handle = 0;
};
struct Characteristic {
    Uuid uuid{};
    uint16_t handle = 0, properties = 0;  // the properties as Bluetooth numbers them, the extended ones from bit 8
    std::vector<Descriptor> descriptors;
};
struct Included {
    Uuid uuid{};
    uint16_t handle = 0;
};
struct Service {
    Uuid uuid{};
    uint16_t handle = 0;
    bool primary = true;
    std::vector<Included> included;
    std::vector<Characteristic> characteristics;
};

// The services a device has; what no longer fits in an event is left out, whole services only.
inline Bytes services_event(uint32_t id, uint8_t status, const std::vector<Service>& services) {
    std::vector<Bytes> parts;
    size_t size = 3;
    for (const Service& s : services) {
        Writer part(0);
        part.uuid(s.uuid).u16(s.handle).u8(s.primary);
        const size_t included = s.included.size() < 255 ? s.included.size() : 255;
        part.u8(static_cast<uint32_t>(included));
        for (size_t i = 0; i < included; ++i) part.uuid(s.included[i].uuid).u16(s.included[i].handle);
        const size_t characteristics = s.characteristics.size() < 65535 ? s.characteristics.size() : 65535;
        part.u16(static_cast<uint32_t>(characteristics));
        for (size_t i = 0; i < characteristics; ++i) {
            const Characteristic& c = s.characteristics[i];
            const size_t descriptors = c.descriptors.size() < 255 ? c.descriptors.size() : 255;
            part.uuid(c.uuid).u16(c.handle).u16(c.properties).u8(static_cast<uint32_t>(descriptors));
            for (size_t d = 0; d < descriptors; ++d) part.uuid(c.descriptors[d].uuid).u16(c.descriptors[d].handle);
        }
        if (size + part.payload() > kMostEvent || parts.size() == 65535) break;
        size += part.payload();
        parts.push_back(part.take());
    }
    Writer event(kServices, id);
    event.u8(status).u16(static_cast<uint32_t>(parts.size()));
    for (const Bytes& part : parts) event.raw(part.data() + sizeof(Head), part.size() - sizeof(Head));
    return event.take();
}

inline Bytes state_event(State state, uint8_t features) { return Writer(kState).u8(state).u8(features).take(); }

// "0000xxxx-0000-1000-8000-00805f9b34fb", a UUID Bluetooth gave a short number.
inline Uuid short_uuid(uint32_t number) {
    return {static_cast<uint8_t>(number >> 24), static_cast<uint8_t>(number >> 16), static_cast<uint8_t>(number >> 8), static_cast<uint8_t>(number),
            0, 0, 0x10, 0, 0x80, 0, 0, 0x80, 0x5F, 0x9B, 0x34, 0xFB};
}
constexpr uint32_t kConfiguration = 0x2902;  // the descriptor that turns notifications on

}  // namespace androdos::bluetooth
