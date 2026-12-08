// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The media configuration of this host, set once before the media framework
// runs (art/framework/MEDIA-HOST.md, milestone 2). Android lets a device run
// MediaExtractor in the calling process instead of the media.extractor
// service (media.stagefright.extractremote=false); there is no media server
// here, so that is this host's configuration. The properties live in
// libbase's host property store, which libcutils' property_get reads.
// The media.extractor service registers the extractor plugins when it starts
// (MediaExtractorService calls MediaExtractorFactory::LoadExtractors); with
// extractors in this process the host does that once here.
#include <android-base/properties.h>
#include <media/stagefright/MediaExtractorFactory.h>
#include <mutex>

extern "C" void AndroDosMediaHostInit() {
    static std::once_flag once;
    std::call_once(once, [] {
        android::base::SetProperty("media.stagefright.extractremote", "false");
        android::MediaExtractorFactory::LoadExtractors();
    });
}
