#pragma once
// libhidlbase's HybridInterface: converting a HIDL Binder to its interface
// and to a token another process can resolve. With no HIDL Binders in this
// process (hidl/HidlSupport.h) no conversion succeeds.
#include <cstdint>
#include <vector>
#include <hidl/HidlSupport.h>
namespace android {
typedef std::vector<uint8_t> HalToken;
typedef ::android::hidl::base::V1_0::IBase HInterface;
template <typename I>
inline bool createHalToken(const sp<I>&, HalToken*) { return false; }
namespace hardware {
template <typename I, typename BP, typename BN>
inline sp<I> fromBinder(const sp<IBinder>&) { return nullptr; }
}  // namespace hardware
}  // namespace android
