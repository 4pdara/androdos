#pragma once
// HIDL android.hardware.media.bufferpool@2.0::IAccessor: the remote side of
// a buffer pool. No buffer-pool service here (bufferpool/ClientManager.h):
// only the interface type that C2PooledBlockPool::getAccessor names.
#include <utils/RefBase.h>
namespace android::hardware::media::bufferpool::V2_0 {
struct IAccessor : public virtual RefBase {
    virtual ~IAccessor() {}
};
}  // namespace android::hardware::media::bufferpool::V2_0
