// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): libmediametrics' Item, a record the media framework
// sends to the media.metrics service. That service does not run here: items
// are kept in the object (AudioTrack.getMetrics() and MediaCodec.getMetrics()
// convert them to the PersistableBundle the app receives,
// MediaMetricsJNI::writeMetricsToBundle in audio_track.cpp) and never
// submitted (selfrecord() records nothing).
#pragma once
#include <cstdint>
#include <string>
#include <sys/types.h>
#include <utility>
#include <vector>
#include <binder/Parcel.h>
#include <utils/Errors.h>

// libmediametrics' C handle of an item (media/MediaMetrics.h).
typedef int64_t mediametrics_handle_t;

namespace android::mediametrics {
class Item {
public:
    // The C API's handle of an item and back (MediaMetricsItem.h's convert).
    static mediametrics_handle_t convert(Item* item) { return static_cast<mediametrics_handle_t>(reinterpret_cast<intptr_t>(item)); }
    static Item* convert(mediametrics_handle_t handle) { return reinterpret_cast<Item*>(static_cast<intptr_t>(handle)); }
    explicit Item(std::string key) : mKey(std::move(key)) {}
    explicit Item(const char* key = "") : mKey(key ? key : "") {}
    static Item* create(const char* key = "") { return new Item(key); }
    static Item* create(const std::string& key) { return new Item(key); }
    const std::string& getKey() const { return mKey; }
    Item& setInt32(const char* name, int32_t value) { set(mInts, name, value); return *this; }
    Item& setInt64(const char* name, int64_t value) { set(mLongs, name, value); return *this; }
    Item& setDouble(const char* name, double value) { set(mDoubles, name, value); return *this; }
    Item& setCString(const char* name, const char* value) { set(mStrings, name, std::string(value ? value : "")); return *this; }
    Item& setInt(const char* name, int32_t value) { return setInt32(name, value); }
    Item& addInt32(const char* name, int32_t value) { return setInt32(name, value); }
    Item& addInt64(const char* name, int64_t value) { return setInt64(name, value); }
    Item& addDouble(const char* name, double value) { return setDouble(name, value); }
    Item& setRate(const char* name, int64_t count, int64_t duration) {
        return setCString(name, (std::to_string(count) + "/" + std::to_string(duration)).c_str());
    }
    Item& setUid(int32_t uid) { mUid = uid; return *this; }
    Item& setPid(int32_t pid) { mPid = pid; return *this; }
    Item& setPkgName(const std::string& name) { mPackage = name; return *this; }
    Item& setTimestamp(int64_t timestamp) { mTimestamp = timestamp; return *this; }
    bool getInt32(const char* name, int32_t* value) const { return get(mInts, name, value); }
    bool getInt64(const char* name, int64_t* value) const { return get(mLongs, name, value); }
    bool getDouble(const char* name, double* value) const { return get(mDoubles, name, value); }
    size_t count() const { return mInts.size() + mLongs.size() + mDoubles.size() + mStrings.size(); }
    static bool isEnabled(bool = false) { return false; }
    bool selfrecord() { return false; }
    status_t writeToParcel(Parcel*) const { return NO_ERROR; }
    status_t readFromParcel(const Parcel&) { return NO_ERROR; }
    Item* dup() const { return new Item(*this); }
    void clear() { mInts.clear(); mLongs.clear(); mDoubles.clear(); mStrings.clear(); }
    const std::vector<std::pair<std::string, int32_t>>& ints() const { return mInts; }
    const std::vector<std::pair<std::string, int64_t>>& longs() const { return mLongs; }
    const std::vector<std::pair<std::string, double>>& doubles() const { return mDoubles; }
    const std::vector<std::pair<std::string, std::string>>& strings() const { return mStrings; }
private:
    template <typename T> static void set(std::vector<std::pair<std::string, T>>& list, const char* name, T value) {
        for (auto& entry : list) if (entry.first == name) { entry.second = std::move(value); return; }
        list.emplace_back(name, std::move(value));
    }
    template <typename T> static bool get(const std::vector<std::pair<std::string, T>>& list, const char* name, T* value) {
        for (const auto& entry : list) if (entry.first == name) { *value = entry.second; return true; }
        return false;
    }
    std::string mKey;
    std::vector<std::pair<std::string, int32_t>> mInts;
    std::vector<std::pair<std::string, int64_t>> mLongs;
    std::vector<std::pair<std::string, double>> mDoubles;
    std::vector<std::pair<std::string, std::string>> mStrings;
    int32_t mUid = 0;
    int32_t mPid = 0;
    std::string mPackage;
    int64_t mTimestamp = 0;
};
}  // namespace android::mediametrics

namespace android {
using MediaMetricsItem = mediametrics::Item;
}
