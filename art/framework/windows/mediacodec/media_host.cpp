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

// libutils' androidSetThreadPriority is Android-only (Threads.cpp, under
// __ANDROID__); MPEG4Writer (milestone 3) raises or lowers its writer
// threads with it. The Windows build gives the thread the matching Windows
// priority (tid 0 is the calling thread, as the writer passes); Linux, for
// the reference tool, leaves priorities as they are.
#include <utils/ThreadDefs.h>
#ifdef _WIN32
#include <windows.h>
#endif
extern "C" int androidSetThreadPriority(pid_t tid, int priority) {
#ifdef _WIN32
    if (tid != 0) return -1;
    const int level = priority <= android::PRIORITY_URGENT_AUDIO ? THREAD_PRIORITY_TIME_CRITICAL :
                      priority <= android::PRIORITY_AUDIO ? THREAD_PRIORITY_HIGHEST :
                      priority <= android::PRIORITY_DISPLAY ? THREAD_PRIORITY_ABOVE_NORMAL :
                      priority < android::PRIORITY_BACKGROUND ? THREAD_PRIORITY_NORMAL : THREAD_PRIORITY_BELOW_NORMAL;
    return SetThreadPriority(GetCurrentThread(), level) ? 0 : -1;
#else
    (void)tid;
    (void)priority;
    return 0;
#endif
}
