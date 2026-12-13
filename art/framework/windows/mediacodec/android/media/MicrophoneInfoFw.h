// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The android.media.MicrophoneInfoFw parcelable (AIDL-generated on Android,
// av-types-aidl). libmedia's mediarecorder.h names it for
// MediaRecorder::getActiveMicrophones, which this engine does not serve
// (no audio capture); MediaMuxer's writers include that header for its
// output formats and recorder events only (milestone 3).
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
