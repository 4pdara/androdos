// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// NuPlayer's network and stream sources as this engine serves them
// (art/framework/MEDIA-HOST.md, milestone 3): HTTP live streaming
// (HTTPLiveSource over libstagefright_httplive), RTSP and SDP (RTSPSource over
// libstagefright_rtsp), RTP (RTPSource) and MPEG-2 TS streams pushed by an
// IStreamSource (StreamingSource over ATSParser). Their libraries are not
// built yet; NuPlayer still constructs these classes for such URLs, and each
// here reports MEDIA_ERROR_UNSUPPORTED when prepared, as a source that cannot
// connect does. GenericSource (files, descriptors, MediaDataSource,
// progressive HTTP) is the original. The declarations keep the original
// constructors; HTTPLiveSource.h, RTSPSource.h, RTPSource.h and
// StreamingSource.h of this directory include this header in place of the
// originals.
#pragma once
#include <media/BufferingSettings.h>
#include <media/IMediaHTTPService.h>
#include <utils/Vector.h>
#include <binder/IMemory.h>
#include <media/IStreamSource.h>
#include <media/stagefright/foundation/AMessage.h>
#include <utils/KeyedVector.h>
#include <utils/String8.h>
#include "NuPlayer.h"
#include "NuPlayerSource.h"

namespace android {

// The RTP session events NuPlayer forwards to the app (libstagefright_rtsp's
// ARTPSource.h values).
struct ARTPSource {
    enum {
        RTP_FIRST_PACKET = 100,
        RTCP_FIRST_PACKET = 101,
        RTP_QUALITY = 102,
        RTP_QUALITY_EMC = 103,
        RTP_QUALITY_CD = 104,
        RTCP_SR = 200,
        RTCP_RR = 201,
        RTCP_TSFB = 205,
        RTCP_PSFB = 206,
        RTP_CVO = 300,
        RTP_AUTODOWN = 400,
    };
};

// A source this engine cannot open: prepareAsync reports the error.
struct AndroDosUnsupportedSource : public NuPlayer::Source {
    explicit AndroDosUnsupportedSource(const sp<AMessage>& notify, const char* kind);
    status_t getBufferingSettings(BufferingSettings* buffering) override;
    status_t setBufferingSettings(const BufferingSettings& buffering) override;
    void prepareAsync() override;
    void start() override {}
    status_t feedMoreTSData() override;
    status_t dequeueAccessUnit(bool audio, sp<ABuffer>* accessUnit) override;

private:
    const char* mKind;
};

struct NuPlayer::HTTPLiveSource : public AndroDosUnsupportedSource {
    HTTPLiveSource(const sp<AMessage>& notify, const sp<IMediaHTTPService>& httpService, const char* url,
                   const KeyedVector<String8, String8>* headers);
};

struct NuPlayer::RTSPSource : public AndroDosUnsupportedSource {
    RTSPSource(const sp<AMessage>& notify, const sp<IMediaHTTPService>& httpService, const char* url,
               const KeyedVector<String8, String8>* headers, bool uidValid = false, uid_t uid = 0, bool isSDP = false);
};

struct NuPlayer::RTPSource : public AndroDosUnsupportedSource {
    RTPSource(const sp<AMessage>& notify, const String8& rtpParams);
};

struct NuPlayer::StreamingSource : public AndroDosUnsupportedSource {
    StreamingSource(const sp<AMessage>& notify, const sp<IStreamSource>& source);
};

}  // namespace android
