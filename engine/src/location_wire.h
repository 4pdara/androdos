// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What passes between an app and the engine's location broker
// (art/framework/LOCATION-HOST.md): fixed-size records, little-endian, both
// ways. Used by engine/src/location.cpp and by the app's side
// (art/windows/java/framework_location.cpp). No Windows header is needed.
#pragma once
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace androdos::location_wire {

constexpr uint32_t kMagic = 0x31434C41;  // "ALC1"
constexpr uint32_t kShortestInterval = 1000, kLongestInterval = 24u * 60 * 60 * 1000;  // ms

enum Verb : uint32_t {
    kQuery = 1,   // whether the PC's location is on
    kListen = 2,  // positions, about every interval_ms; again: with new values
    kStop = 3,
};

// The app to the engine. Not trusted: anything else ends the service.
struct Command {
    uint32_t magic, verb, interval_ms, precise;
};
static_assert(sizeof(Command) == 16 && std::is_trivially_copyable_v<Command>);

inline bool valid(const Command& c) {
    if (c.magic != kMagic || c.precise > 1) return false;
    if (c.verb == kQuery || c.verb == kStop) return c.interval_ms == 0 && c.precise == 0;
    return c.verb == kListen && c.interval_ms >= kShortestInterval && c.interval_ms <= kLongestInterval;
}

enum Kind : uint32_t { kState = 1, kFix = 2 };
enum State : uint32_t {
    kOn = 1,           // location is on; a position may still never come
    kOff = 2,          // the user turned Windows' location off (for all, or for desktop apps)
    kUnavailable = 3,  // this Windows has no location service
    kRefused = 4,      // the user did not let this app have the location
};
// Where Windows says a position comes from.
enum Source : uint32_t { kUnknown = 0, kSatellite = 1, kWifi = 2, kCellular = 3, kAddress = 4, kDefault = 5, kBlurred = 6 };
enum Field : uint32_t { kAltitude = 1, kSeaLevelAltitude = 2, kSpeed = 4, kBearing = 8, kAltitudeAccuracy = 16, kAllFields = 31 };

// The engine to the app.
struct Record {
    uint32_t magic, kind, state, source, fields, reserved;
    int64_t unix_ms;  // when the position was measured
    int64_t age_ms;   // how long before this record was sent
    double latitude, longitude, accuracy, altitude, altitude_accuracy, speed, bearing;
};
static_assert(sizeof(Record) == 96 && std::is_trivially_copyable_v<Record>);

inline bool within(double value, double low, double high) { return std::isfinite(value) && value >= low && value <= high; }

inline bool valid(const Record& r) {
    if (r.magic != kMagic || r.reserved != 0) return false;
    if (r.kind == kState)
        return r.state >= kOn && r.state <= kRefused && r.source == 0 && r.fields == 0 && r.unix_ms == 0 && r.age_ms == 0 && r.latitude == 0 &&
               r.longitude == 0 && r.accuracy == 0 && r.altitude == 0 && r.altitude_accuracy == 0 && r.speed == 0 && r.bearing == 0;
    if (r.kind != kFix || r.state != kOn || r.source > kBlurred || (r.fields & ~static_cast<uint32_t>(kAllFields)) != 0) return false;
    if ((r.fields & kAltitude) && (r.fields & kSeaLevelAltitude)) return false;
    if ((r.fields & kAltitudeAccuracy) && !(r.fields & (kAltitude | kSeaLevelAltitude))) return false;
    // From 1970 to 9999, and at most a year old.
    if (r.unix_ms <= 0 || r.unix_ms > 253402300799999 || r.age_ms < 0 || r.age_ms > 366LL * 24 * 60 * 60 * 1000) return false;
    // The planet's circumference is 40,075 km: no accuracy is worse.
    return within(r.latitude, -90, 90) && within(r.longitude, -180, 180) && within(r.accuracy, 0, 20100000) &&
           within(r.altitude, -20000, 100000) && within(r.altitude_accuracy, 0, 1000000) && within(r.speed, 0, 100000) && within(r.bearing, 0, 360);
}

inline Command command(Verb verb, uint32_t interval_ms = 0, bool precise = false) {
    if (verb != kListen) return {kMagic, verb, 0, 0};
    const uint32_t interval = interval_ms < kShortestInterval ? kShortestInterval : interval_ms > kLongestInterval ? kLongestInterval : interval_ms;
    return {kMagic, verb, interval, precise ? 1u : 0u};
}

inline Record state_record(State state) {
    Record r{};
    r.magic = kMagic;
    r.kind = kState;
    r.state = state;
    return r;
}

inline Record fix_record(Source source, int64_t unix_ms, double latitude, double longitude, double accuracy) {
    Record r = state_record(kOn);
    r.kind = kFix;
    r.source = source;
    r.unix_ms = unix_ms;
    r.latitude = latitude;
    r.longitude = longitude;
    r.accuracy = accuracy;
    return r;
}

// ANDRODOS_LOCATION_TEST=1: a point in the Mediterranean, 150 km from any
// coast that is no place of anyone; each next position is about 111 m north
// of the one before, for a thousand of them.
constexpr double kTestLatitude = 33.512345, kTestLongitude = 32.487654, kTestStep = 0.001, kTestAccuracy = 25;
inline Record test_fix(uint32_t count, int64_t unix_ms) {
    return fix_record(kWifi, unix_ms, kTestLatitude + kTestStep * (count % 1000), kTestLongitude, kTestAccuracy);
}

}  // namespace androdos::location_wire
