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

// The time all processors were idle and the processor time this process used,
// so far (-1: not known): what a gap in a playback was spent on
// (ANDRODOS_VIDEO_FRAME, jni/media_codec.cpp).
extern "C" void AndroDosMediaCpuTimes(int64_t* idleUs, int64_t* processUs) {
    *idleUs = *processUs = -1;
#ifdef _WIN32
    const auto us = [](const FILETIME& t) { return static_cast<int64_t>((static_cast<uint64_t>(t.dwHighDateTime) << 32 | t.dwLowDateTime) / 10); };
    FILETIME idle, created, ended, kernel, user;
    if (GetSystemTimes(&idle, nullptr, nullptr)) *idleUs = us(idle);
    if (GetProcessTimes(GetCurrentProcess(), &created, &ended, &kernel, &user)) *processUs = us(kernel) + us(user);
#endif
}

// The codec's Surface renderer (jni/media_codec.cpp) holds a picture until
// its present time, as SurfaceFlinger latches a buffer at the first vsync on
// or after its desired present time. A plain sleep on Windows wakes at the
// system timer's tick (up to 15.6 ms late), which moved the shown time of
// pictures by that much from their present time; a high-resolution waitable
// timer (as bionic_runtime.cpp's nanosleep) wakes within a fraction of a
// millisecond. Linux (the reference tool) sleeps to the absolute time.
#include <utils/Timers.h>
#include <cerrno>
#include <time.h>
extern "C" void AndroDosMediaWaitUntil(int64_t monotonicNs) {
    const int64_t wait = monotonicNs - systemTime(SYSTEM_TIME_MONOTONIC);
    if (wait <= 0 || wait >= 1000000000LL) return;   // due, or not within a second (as before)
#ifdef _WIN32
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
    // One timer per renderer thread, closed when the thread ends.
    struct Timer {
        HANDLE handle = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        ~Timer() { if (handle) CloseHandle(handle); }
    };
    static thread_local Timer owned;
    const HANDLE timer = owned.handle;
    LARGE_INTEGER due;
    due.QuadPart = -((wait + 99) / 100);
    if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) && WaitForSingleObject(timer, INFINITE) == WAIT_OBJECT_0) return;
    Sleep(static_cast<DWORD>((wait + 999999) / 1000000));
#else
    timespec until{static_cast<time_t>(monotonicNs / 1000000000LL), static_cast<long>(monotonicNs % 1000000000LL)};
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &until, nullptr) == EINTR) {}
#endif
}
