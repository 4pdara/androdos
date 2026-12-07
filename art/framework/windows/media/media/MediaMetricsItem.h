// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): the mediametrics::Item subset behind AudioTrack.getMetrics().
// There is no media.metrics service; the host AudioTrack fills an item with
// its own properties and MediaMetricsJNI::writeMetricsToBundle (host,
// audio_track.cpp) converts it to the PersistableBundle the app receives.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace android::mediametrics {
class Item {
public:
    explicit Item(std::string key) : mKey(std::move(key)) {}
    const std::string& getKey() const { return mKey; }
    Item& setInt32(const char* name, int32_t value) { mInts.emplace_back(name, value); return *this; }
    Item& setInt64(const char* name, int64_t value) { mLongs.emplace_back(name, value); return *this; }
    Item& setDouble(const char* name, double value) { mDoubles.emplace_back(name, value); return *this; }
    Item& setCString(const char* name, const char* value) { mStrings.emplace_back(name, value); return *this; }
    const std::vector<std::pair<std::string, int32_t>>& ints() const { return mInts; }
    const std::vector<std::pair<std::string, int64_t>>& longs() const { return mLongs; }
    const std::vector<std::pair<std::string, double>>& doubles() const { return mDoubles; }
    const std::vector<std::pair<std::string, std::string>>& strings() const { return mStrings; }
private:
    std::string mKey;
    std::vector<std::pair<std::string, int32_t>> mInts;
    std::vector<std::pair<std::string, int64_t>> mLongs;
    std::vector<std::pair<std::string, double>> mDoubles;
    std::vector<std::pair<std::string, std::string>> mStrings;
};
}  // namespace android::mediametrics
