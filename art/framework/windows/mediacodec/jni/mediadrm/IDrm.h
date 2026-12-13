#pragma once
// libmediadrm's IDrm: the DRM HAL's session behind android.media.MediaDrm,
// which NuPlayer's DRM helper (NuPlayerDrm.cpp, original) names. No DRM HAL
// is served here (mediadrm/ICrypto.h): DrmUtils::MakeDrm makes none, so
// nothing below is ever called; the one method NuPlayerDrm calls keeps the
// original signature.
#include <media/drm/DrmAPI.h>
#include <utils/Errors.h>
#include <utils/RefBase.h>
#include <utils/String8.h>
namespace android {
struct IDrm : public virtual RefBase {
    virtual ~IDrm() {}
    virtual status_t isCryptoSchemeSupported(const uint8_t uuid[16], const String8& mimeType,
                                             DrmPlugin::SecurityLevel securityLevel, bool* result) = 0;
};
}  // namespace android
