#pragma once
// libbinder's service manager as the media units see it: no media server
// (media.extractor, media.codec, media.metrics...) is registered in this
// process, so every lookup finds none, as on a device where the service is
// not running. The media host configures the in-process paths instead.
#include <binder/IInterface.h>
namespace android {
class IServiceManager : public virtual RefBase {
public:
    sp<IBinder> getService(const String16&) const { return nullptr; }
    sp<IBinder> checkService(const String16&) const { return nullptr; }
    sp<IBinder> waitForService(const String16&) { return nullptr; }
};
inline sp<IServiceManager> defaultServiceManager() {
    static sp<IServiceManager> manager = sp<IServiceManager>::make();
    return manager;
}
}  // namespace android
