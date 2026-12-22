// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The android.media.MicrophoneInfoFw parcelable (AIDL-generated on Android,
// av-types-aidl). AudioRecord's and MediaRecorder's getActiveMicrophones name
// it; the host does not describe the microphone this way and fills none
// (audio_record.cpp).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace android::media {
struct MicrophoneInfoFw {
    std::string deviceId;
    int32_t portId = 0;
    int32_t index = 0;
};
}  // namespace android::media
