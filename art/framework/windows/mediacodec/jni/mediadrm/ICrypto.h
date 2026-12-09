#pragma once
// libmediadrmservice's ICrypto: the DRM HAL's decryption session behind
// android.media.MediaCrypto. No DRM HAL is served here (MediaCrypto's
// natives are not registered), so no ICrypto ever exists. The methods
// NuPlayer calls (milestone 3) keep the original signatures.
#include <media/hardware/CryptoAPI.h>
#include <utils/Errors.h>
#include <utils/RefBase.h>
namespace android {
struct ICrypto : public RefBase {
    virtual ~ICrypto() {}
    virtual status_t createPlugin(const uint8_t uuid[16], const void* data, size_t size) = 0;
    virtual bool requiresSecureDecoderComponent(const char* mime) const = 0;
};
}  // namespace android
