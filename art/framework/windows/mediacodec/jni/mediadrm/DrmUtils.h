#pragma once
// libmediadrmservice's DrmUtils as the media JNI and NuPlayer's DRM helper
// use it: the message of a DRM error, and the factories of DRM and crypto
// sessions. No DRM HAL is served here (mediadrm/ICrypto.h): no session can
// be made.
#include <string>
#include <mediadrm/ICrypto.h>
#include <mediadrm/IDrm.h>
#include <media/stagefright/MediaErrors.h>
#include <utils/Errors.h>
namespace android {
// The DRM frontends DrmUtils::MakeDrm names (libmediadrm).
enum IDrmFrontend : uint32_t { IDRM_JNI = 0, IDRM_NUPLAYER = 1, IDRM_NDK = 2 };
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
inline sp<IDrm> MakeDrm(IDrmFrontend, status_t* status) {
    if (status) *status = ERROR_UNSUPPORTED;
    return nullptr;
}
inline sp<ICrypto> MakeCrypto(status_t* status) {
    if (status) *status = ERROR_UNSUPPORTED;
    return nullptr;
}
}  // namespace DrmUtils
}  // namespace android
