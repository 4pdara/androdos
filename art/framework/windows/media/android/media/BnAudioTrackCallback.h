// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): the local (Bn) side of android.media.IAudioTrackCallback.
// Without a Binder driver the "native" side is the interface itself.
#pragma once
#include <android/media/IAudioTrackCallback.h>

namespace android::media {
class BnAudioTrackCallback : public IAudioTrackCallback {};
}  // namespace android::media
