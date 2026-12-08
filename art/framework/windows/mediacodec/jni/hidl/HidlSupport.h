#pragma once
// libhidlbase's types as the media JNI names them. HIDL (the HAL interface
// system of Android 8-13) has no services in this process: MediaCas,
// descramblers and HIDL shared memory for encrypted input never exist here,
// so these are the types only (hidl_vec and hidl_string as the standard
// containers they convert to) and fromHeap makes no memory.
#include <cstdint>
#include <string>
#include <vector>
#include <binder/IMemory.h>
#include <utils/RefBase.h>
namespace android {
namespace hardware {
class IBinder : public virtual RefBase {
public:
    virtual ~IBinder() {}
};
template <typename T> using hidl_vec = std::vector<T>;
using hidl_string = std::string;
class HidlMemory : public RefBase {
public:
    size_t size() const { return 0; }
};
inline sp<HidlMemory> fromHeap(const sp<IMemoryHeap>&) { return nullptr; }
}  // namespace hardware
namespace hidl::base::V1_0 {
struct IBase : public virtual RefBase {
    virtual ~IBase() {}
};
}  // namespace hidl::base::V1_0
}  // namespace android
