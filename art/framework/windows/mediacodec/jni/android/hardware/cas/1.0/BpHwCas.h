#pragma once
// The HIDL android.hardware.cas@1.0 (MediaCas, conditional access) interface
// as the media JNI names it. No CAS HAL exists here (hidl/HidlSupport.h).
#include <hidl/HidlSupport.h>
namespace android::hardware::cas::V1_0 {
struct ICas : public ::android::hidl::base::V1_0::IBase {};
struct BpHwCas : public ICas {};
struct BnHwCas : public ICas {};
}  // namespace android::hardware::cas::V1_0
