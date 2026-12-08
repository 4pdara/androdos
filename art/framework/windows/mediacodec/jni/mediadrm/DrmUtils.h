#pragma once
// libmediadrmservice's DrmUtils as the media JNI uses it: the message of a
// DRM error. No DRM session exists here (mediadrm/ICrypto.h).
#include <string>
#include <mediadrm/ICrypto.h>
#include <utils/Errors.h>
namespace android {
// libmediadrm's DrmStatus: a status_t with the DRM HAL's error message.
struct DrmStatus {
    DrmStatus(status_t status, const char* message = nullptr) : mStatus(status), mMessage(message ? message : "") {}
    operator status_t() const { return mStatus; }
    const std::string& getErrorMessage() const { return mMessage; }
    int32_t getCdmErr() const { return 0; }
    int32_t getOemErr() const { return 0; }
    int32_t getContext() const { return 0; }
private:
    status_t mStatus;
    std::string mMessage;
};
namespace DrmUtils {
inline std::string GetExceptionMessage(const DrmStatus& status, const char* message, const sp<ICrypto>&) {
    return std::string(message ? message : "") + " (" + std::to_string(static_cast<status_t>(status)) + ")";
}
}  // namespace DrmUtils
}  // namespace android
