// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): the C++ shape of the AIDL interface
// android.media.IAudioTrackCallback (frameworks/av aidl), which the original
// android_media_AudioTrackCallback.cpp implements. In process only: the host
// AudioTrack (media/AudioTrack.h) calls it directly, no Parcel, no Binder.
#pragma once
#include <cstdint>
#include <vector>
#include <binder/Status.h>
#include <utils/RefBase.h>

namespace android::media {
class IAudioTrackCallback : public virtual RefBase {
public:
    virtual binder::Status onCodecFormatChanged(const std::vector<uint8_t>& audioMetadata) = 0;
};
}  // namespace android::media
