// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): the android.content.AttributionSourceState parcelable
// (frameworks/native permission AIDL) as the original audio JNI reads it from
// the Java Parcel that AttributionSource.asScopedParcelState() wrote. An AIDL
// structured parcelable starts with its total size; pid and uid follow. The
// rest (package, tag, token, renounced permissions, device, next) is skipped
// by size: the in-process host checks permissions in Java (HostPermissions).
// packageName and token are the fields native callers fill in themselves
// (SoundPool's Stream); nothing reads them back here.
#pragma once
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>
#include <binder/IInterface.h>
#include <binder/Parcel.h>

namespace android::content {
struct AttributionSourceState {
    int32_t pid = -1;
    int32_t uid = -1;
    std::optional<std::string> packageName;
    sp<IBinder> token;
    status_t readFromParcel(const Parcel* parcel) {
        if (!parcel) return BAD_VALUE;
        int32_t size = 0;
        status_t status = parcel->readInt32(&size);
        if (status != OK) return status;
        if (size < 4 || size > (1 << 20)) return BAD_VALUE;
        std::vector<uint8_t> body(static_cast<size_t>(size) - 4);
        if (!body.empty() && (status = parcel->read(body.data(), body.size())) != OK) return status;
        if (body.size() >= 8) {
            std::memcpy(&pid, body.data(), 4);
            std::memcpy(&uid, body.data() + 4, 4);
        }
        return OK;
    }
};
}  // namespace android::content
