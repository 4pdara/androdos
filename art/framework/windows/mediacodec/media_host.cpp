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
//
// RemoteMediaExtractor closes its data source when it is destroyed, by
// default on a "mediaCloser" thread of its own (debug.mediaextractor.delayedclose,
// default 1). On Android that runs in the media.extractor service, and an
// app's MediaDataSource (the JNI's JMediaDataSource, which deletes its Java
// references when destroyed) is released in the app by its Binder threads,
// which are attached to the VM. In process here, the last reference would
// fall on that raw pthread, which is not (the app crashed there: run
// 48114524378). The immediate scheme it supports (0) closes the source on the
// thread that releases the extractor: the app's own.
#include <android-base/properties.h>
#include <media/stagefright/MediaExtractorFactory.h>
#include <mutex>

extern "C" void AndroDosMediaHostInit() {
    static std::once_flag once;
    std::call_once(once, [] {
        android::base::SetProperty("media.stagefright.extractremote", "false");
        android::base::SetProperty("debug.mediaextractor.delayedclose", "0");
        android::MediaExtractorFactory::LoadExtractors();
    });
}
