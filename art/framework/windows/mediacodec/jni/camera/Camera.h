// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libcamera_client's Camera as MediaRecorder's JNI names it (setCamera). The
// host has no native camera client (get_native_camera, media_jni.cpp), so none
// of these is ever made.
#pragma once
#include <utils/RefBase.h>

namespace android {
namespace hardware { class ICamera : public RefBase {}; }
class ICameraRecordingProxy : public RefBase {};
class Camera : public RefBase {
public:
    sp<hardware::ICamera> remote() const;
    sp<ICameraRecordingProxy> getRecordingProxy() const;
};
}  // namespace android
