#pragma once
// libmediadrmservice's ICrypto: the DRM HAL's decryption session behind
// android.media.MediaCrypto. No DRM HAL is served here (MediaCrypto's
// natives are not registered), so no ICrypto ever exists.
#include <media/hardware/CryptoAPI.h>
#include <utils/RefBase.h>
namespace android {
struct ICrypto : public RefBase {
    virtual ~ICrypto() {}
};
}  // namespace android
