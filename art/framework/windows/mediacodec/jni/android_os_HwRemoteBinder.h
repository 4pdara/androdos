#pragma once
// core/jni's JHwRemoteBinder: the native side of android.os.HwRemoteBinder,
// a HIDL Binder proxy (here: a MediaCas session given to MediaExtractor or
// MediaCodec). HIDL services do not exist in this process, so a Java
// HwRemoteBinder never carries a native binder: getBinder() is null, which
// the media JNI answers with BAD_VALUE (no conditional-access session).
#include <jni.h>
#include <hidl/HidlSupport.h>
#include <utils/RefBase.h>
namespace android {
class JHwRemoteBinder : public RefBase {
public:
    static sp<JHwRemoteBinder> GetNativeContext(JNIEnv*, jobject) { return sp<JHwRemoteBinder>::make(); }
    sp<hardware::IBinder> getBinder() { return nullptr; }
};
}  // namespace android
