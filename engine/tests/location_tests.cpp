// SPDX-License-Identifier: Apache-2.0
// The records between an app and the engine's location broker
// (engine/src/location_wire.h): what each side takes and refuses.
#include "../src/location_wire.h"
#include <cstdio>
#include <initializer_list>
#include <limits>

int main() {
    using namespace androdos::location_wire;
    int failures = 0;
    const auto expect = [&](bool ok, const char* what) {
        if (!ok) { std::printf("FAILED %s\n", what); ++failures; }
    };
    expect(valid(command(kQuery)) && valid(command(kStop)) && valid(command(kListen, 1000, true)), "commands");
    expect(command(kListen, 0).interval_ms == kShortestInterval && command(kListen, 0xFFFFFFFF).interval_ms == kLongestInterval, "intervals are bounded");
    for (const Command& bad : {Command{0, kStop, 0, 0}, Command{kMagic, 0, 0, 0}, Command{kMagic, 4, 1000, 0}, Command{kMagic, kListen, 999, 0},
                               Command{kMagic, kListen, kLongestInterval + 1, 0}, Command{kMagic, kListen, 1000, 2}, Command{kMagic, kStop, 1000, 0},
                               Command{kMagic, kQuery, 0, 1}})
        expect(!valid(bad), "a bad command");
    for (State state : {kOn, kOff, kUnavailable, kRefused}) expect(valid(state_record(state)), "states");
    expect(!valid(state_record(static_cast<State>(0))) && !valid(state_record(static_cast<State>(5))), "unknown states");
    constexpr int64_t now = 1798000000000;
    const Record good = test_fix(3, now);
    expect(valid(good) && good.latitude > 33.515 && good.latitude < 33.516 && good.longitude == kTestLongitude, "the test position");
    expect(valid(test_fix(0xFFFFFFFF, now)), "every test position");
    const auto changed = [&](auto change) { Record r = good; change(r); return valid(r); };
    const double nan = std::numeric_limits<double>::quiet_NaN(), infinity = std::numeric_limits<double>::infinity();
    expect(changed([](Record& r) { r.latitude = -90; r.longitude = 180; r.accuracy = 0; }), "the ends of the ranges");
    expect(changed([](Record& r) { r.fields = kAltitude | kAltitudeAccuracy | kSpeed | kBearing; r.altitude = 700; r.altitude_accuracy = 3; r.speed = 2; r.bearing = 359.5; }), "all fields");
    expect(!changed([](Record& r) { r.magic = 0; }), "magic");
    expect(!changed([](Record& r) { r.kind = 3; }), "kind");
    expect(!changed([](Record& r) { r.reserved = 1; }), "reserved");
    expect(!changed([](Record& r) { r.state = kOff; }), "a position while off");
    expect(!changed([](Record& r) { r.source = kBlurred + 1; }), "source");
    expect(!changed([](Record& r) { r.fields = 32; }), "fields");
    expect(!changed([](Record& r) { r.fields = kAltitude | kSeaLevelAltitude; }), "two altitudes");
    expect(!changed([](Record& r) { r.fields = kAltitudeAccuracy; }), "the accuracy of no altitude");
    expect(!changed([](Record& r) { r.latitude = 90.0001; }) && !changed([](Record& r) { r.longitude = -180.0001; }), "off the globe");
    for (const double bad : {nan, infinity, -infinity}) {
        expect(!changed([bad](Record& r) { r.latitude = bad; }) && !changed([bad](Record& r) { r.longitude = bad; }), "no number");
        expect(!changed([bad](Record& r) { r.accuracy = bad; }) && !changed([bad](Record& r) { r.speed = bad; }), "no number");
        expect(!changed([bad](Record& r) { r.altitude = bad; }) && !changed([bad](Record& r) { r.bearing = bad; }), "no number");
    }
    expect(!changed([](Record& r) { r.accuracy = -1; }), "accuracy");
    expect(!changed([](Record& r) { r.unix_ms = 0; }) && !changed([](Record& r) { r.age_ms = -1; }), "times");
    Record state = state_record(kOff);
    state.latitude = 1;
    expect(!valid(state), "a state never carries a position");
    std::printf("%s\n", failures ? "location records: FAILED" : "location records: ok");
    return failures ? 1 : 0;
}
