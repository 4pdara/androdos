// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// frameworks/base core/jni android_media_MicrophoneInfo.h's conversion: the
// host's getActiveMicrophones fills no MicrophoneInfoFw (audio_record.cpp), so
// there is none to convert.
#pragma once
#include <jni.h>
#include <android/media/MicrophoneInfoFw.h>

namespace android {
inline jint convertMicrophoneInfoFromNative(JNIEnv*, jobject*, const media::MicrophoneInfoFw*) { return -1; /* AUDIO_JAVA_ERROR */ }
}  // namespace android
