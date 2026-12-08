#pragma once
// The HIDL bufferpool (android.hardware.media.bufferpool@2.0, libstagefright_bufferpool@2.0.1)
// shares buffers between a codec HAL process and its clients over FMQ.
// Codecs run in the app's process here and use the basic block pools; the
// pooled block pool finds no buffer-pool service (ClientManager::getInstance
// returns null) and reports C2_NO_INIT, as on a device without the service.
// The declarations are the subset of the original BufferPoolTypes.h and
// ClientManager.h that the Codec2 vndk uses.
#include <cutils/native_handle.h>
#include <utils/RefBase.h>
#include <memory>
#include <vector>
#include <stdint.h>
#include <stddef.h>

namespace android {
namespace hardware {
namespace media {
namespace bufferpool {

struct BufferPoolData {
    int64_t mConnectionId;
    uint32_t mId;
    BufferPoolData() : mConnectionId(0), mId(0) {}
    BufferPoolData(int64_t connectionId, uint32_t id) : mConnectionId(connectionId), mId(id) {}
    ~BufferPoolData() {}
};

namespace V2_0 {
enum class ResultStatus : int32_t { OK = 0, NO_MEMORY = 1, ALREADY_EXISTS = 2, NOT_FOUND = 3, CRITICAL_ERROR = 4 };

namespace implementation {
typedef uint32_t BufferId;
typedef uint64_t TransactionId;
typedef int64_t ConnectionId;
enum : ConnectionId { INVALID_CONNECTIONID = 0 };

struct BufferPoolAllocation {
    const native_handle_t* mHandle;
    const native_handle_t* handle() { return mHandle; }
    BufferPoolAllocation(const native_handle_t* handle) : mHandle(handle) {}
    ~BufferPoolAllocation() {}
};

class BufferPoolAllocator {
public:
    virtual ResultStatus allocate(const std::vector<uint8_t>& params,
                                  std::shared_ptr<BufferPoolAllocation>* alloc, size_t* allocSize) = 0;
    virtual bool compatible(const std::vector<uint8_t>& newParams, const std::vector<uint8_t>& oldParams) = 0;
protected:
    BufferPoolAllocator() = default;
    virtual ~BufferPoolAllocator() = default;
};

class ClientManager : public RefBase {
public:
    static sp<ClientManager> getInstance() { return nullptr; }
    ResultStatus create(const std::shared_ptr<BufferPoolAllocator>&, ConnectionId*) { return ResultStatus::CRITICAL_ERROR; }
    ResultStatus close(ConnectionId) { return ResultStatus::CRITICAL_ERROR; }
    ResultStatus allocate(ConnectionId, const std::vector<uint8_t>&, native_handle_t**,
                          std::shared_ptr<BufferPoolData>*) { return ResultStatus::CRITICAL_ERROR; }
};
}  // namespace implementation
}  // namespace V2_0
}  // namespace bufferpool
}  // namespace media
}  // namespace hardware
}  // namespace android
