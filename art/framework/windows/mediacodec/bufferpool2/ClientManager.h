#pragma once
// The AIDL bufferpool (android.hardware.media.bufferpool2, libstagefright_aidl_bufferpool2):
// as for the HIDL one (bufferpool/ClientManager.h), no buffer-pool service
// exists here; the subset of the original types the Codec2 vndk uses.
#include <cutils/native_handle.h>
#include <memory>
#include <vector>
#include <stdint.h>
#include <stddef.h>

namespace aidl::android::hardware::media::bufferpool2 {
// An AIDL parcelable of int32 constants, as the NDK backend generates it.
struct ResultStatus { enum : int32_t { OK = 0, NO_MEMORY = 1, ALREADY_EXISTS = 2, NOT_FOUND = 3, CRITICAL_ERROR = 4 }; };
struct BufferPoolData {
    int64_t mConnectionId;
    uint32_t mId;
    BufferPoolData() : mConnectionId(0), mId(0) {}
    BufferPoolData(int64_t connectionId, uint32_t id) : mConnectionId(connectionId), mId(id) {}
    ~BufferPoolData() {}
};
namespace implementation {
typedef uint32_t BufferId;
typedef uint64_t TransactionId;
typedef int64_t ConnectionId;
typedef int32_t BufferPoolStatus;
enum : ConnectionId { INVALID_CONNECTIONID = 0 };
struct BufferPoolAllocation {
    const native_handle_t* mHandle;
    const native_handle_t* handle() { return mHandle; }
    BufferPoolAllocation(const native_handle_t* handle) : mHandle(handle) {}
    ~BufferPoolAllocation() {}
};
class BufferPoolAllocator {
public:
    virtual BufferPoolStatus allocate(const std::vector<uint8_t>& params,
                                      std::shared_ptr<BufferPoolAllocation>* alloc, size_t* allocSize) = 0;
    virtual bool compatible(const std::vector<uint8_t>& newParams, const std::vector<uint8_t>& oldParams) = 0;
protected:
    BufferPoolAllocator() = default;
    virtual ~BufferPoolAllocator() = default;
};
class ClientManager {
public:
    static std::shared_ptr<ClientManager> getInstance() { return nullptr; }
    BufferPoolStatus create(const std::shared_ptr<BufferPoolAllocator>&, ConnectionId*) { return ResultStatus::CRITICAL_ERROR; }
    BufferPoolStatus close(ConnectionId) { return ResultStatus::CRITICAL_ERROR; }
    BufferPoolStatus allocate(ConnectionId, const std::vector<uint8_t>&, native_handle_t**,
                              std::shared_ptr<BufferPoolData>*) { return ResultStatus::CRITICAL_ERROR; }
};
}  // namespace implementation
}  // namespace aidl::android::hardware::media::bufferpool2
