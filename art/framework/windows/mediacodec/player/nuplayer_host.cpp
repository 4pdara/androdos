// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Host parts of NuPlayer (art/framework/MEDIA-HOST.md, milestone 3): the
// sources this engine cannot open (network_sources.h), the wake lock
// (AWakeLock.h) and the display timing of libstagefright's video frame
// scheduler. NuPlayer, its decoders, renderer, GenericSource and DRM helper
// are the original libmediaplayerservice code.
#include "network_sources.h"
#include "AWakeLock.h"

#include <drm/DrmManagerClient.h>
#include <gui/Surface.h>
#include <media/Metadata.h>
#include <media/mediaplayer.h>
#include <media/stagefright/SurfaceUtils.h>
#include <media/stagefright/MediaErrors.h>
#include <media/stagefright/foundation/ABuffer.h>
#include <utils/Log.h>
#include <utils/Timers.h>

namespace android {

// ---- Network and stream sources: refused when prepared.
AndroDosUnsupportedSource::AndroDosUnsupportedSource(const sp<AMessage>& notify, const char* kind) : Source(notify), mKind(kind) {}
status_t AndroDosUnsupportedSource::getBufferingSettings(BufferingSettings* buffering) {
    *buffering = BufferingSettings();
    return OK;
}
status_t AndroDosUnsupportedSource::setBufferingSettings(const BufferingSettings&) { return OK; }
void AndroDosUnsupportedSource::prepareAsync() {
    ALOGE("%s sources are not served by this engine", mKind);
    // NuPlayer's Source::notifyPrepared with an error: the player reports
    // MEDIA_ERROR / MEDIA_ERROR_UNSUPPORTED to the app.
    notifyPrepared(ERROR_UNSUPPORTED);
}
status_t AndroDosUnsupportedSource::feedMoreTSData() { return ERROR_UNSUPPORTED; }
status_t AndroDosUnsupportedSource::dequeueAccessUnit(bool, sp<ABuffer>*) { return ERROR_UNSUPPORTED; }

NuPlayer::HTTPLiveSource::HTTPLiveSource(const sp<AMessage>& notify, const sp<IMediaHTTPService>&, const char*,
                                         const KeyedVector<String8, String8>*)
    : AndroDosUnsupportedSource(notify, "HTTP live streaming") {}
NuPlayer::RTSPSource::RTSPSource(const sp<AMessage>& notify, const sp<IMediaHTTPService>&, const char*,
                                 const KeyedVector<String8, String8>*, bool, uid_t, bool)
    : AndroDosUnsupportedSource(notify, "RTSP") {}
NuPlayer::RTPSource::RTPSource(const sp<AMessage>& notify, const String8&) : AndroDosUnsupportedSource(notify, "RTP") {}
NuPlayer::StreamingSource::StreamingSource(const sp<AMessage>& notify, const sp<IStreamSource>&)
    : AndroDosUnsupportedSource(notify, "MPEG-2 TS stream") {}

// ---- The wake lock: no device sleep to hold off on Windows.
AWakeLock::AWakeLock() : mWakeLockCount(0) {}
AWakeLock::~AWakeLock() {}
bool AWakeLock::acquire() {
    ++mWakeLockCount;
    return true;
}
void AWakeLock::release(bool force) {
    if (mWakeLockCount == 0) return;
    mWakeLockCount = force ? 0 : mWakeLockCount - 1;
}

// ---- The DRM framework (drmserver): not present. libmediaplayerservice's
// file and HTTP data sources ask it for a decrypt session for forward-locked
// content; none is opened, so they read the file as it is.
class DrmManagerClientImpl : public RefBase {};  // no client to the service
DrmManagerClient::DrmManagerClient() : mUniqueId(0) {}
DrmManagerClient::~DrmManagerClient() {}
sp<DecryptHandle> DrmManagerClient::openDecryptSession(int, off64_t, off64_t, const char*) { return nullptr; }
sp<DecryptHandle> DrmManagerClient::openDecryptSession(const char*, const char*) { return nullptr; }
status_t DrmManagerClient::closeDecryptSession(sp<DecryptHandle>&) { return OK; }
ssize_t DrmManagerClient::pread(sp<DecryptHandle>&, void*, ssize_t, off64_t) { return -1; }

// ---- libmedia's Metadata (MediaPlayer.getMetadata, a hidden API): no
// records are written (a native Parcel holds no data here).
namespace media {
Metadata::Metadata(Parcel* p) : mData(p), mBegin(0) {}
Metadata::~Metadata() {}
bool Metadata::appendBool(Type, bool) { return false; }
}  // namespace media

// ---- libstagefright's SurfaceUtils connect and disconnect: the decoder's
// output Surface is a host producer on the compositor's queue
// (jni/host_surface.h), which has no producer API to connect.
status_t nativeWindowConnect(ANativeWindow*, const char*) { return OK; }
status_t nativeWindowDisconnect(ANativeWindow*, const char*) { return OK; }

}  // namespace android
