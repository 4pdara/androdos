// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libcamera_client's Camera as MediaRecorder's JNI names it (setCamera). The
// host has no native camera client: what stands for an opened
// android.hardware.Camera is its token (camera_runtime.cpp), which goes
// through get_native_camera (media_jni.cpp) to the recorder (media_recorder.cpp).
#pragma once
#include <utils/RefBase.h>
#include <cstdint>

namespace android {
namespace hardware {
class ICamera : public RefBase {
public:
    explicit ICamera(int64_t token) : token(token) {}
    const int64_t token;
};
}
class ICameraRecordingProxy : public RefBase {};
class Camera : public RefBase {
public:
    explicit Camera(int64_t token) : mRemote(new hardware::ICamera(token)) {}
    sp<hardware::ICamera> remote() const;
    sp<ICameraRecordingProxy> getRecordingProxy() const;
private:
    const sp<hardware::ICamera> mRemote;
};
}  // namespace android
