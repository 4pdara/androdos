// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libstagefright's VideoFrameScheduler (VideoFrameScheduler.cpp) asks
// SurfaceFlinger (ISurfaceComposer.getDisplayStats) for the display's last
// vsync time and its period. NuPlayer's renderer uses them twice: it wakes up
// to queue a picture two vsyncs before the picture is due (the BufferQueue
// then holds it until its present time), and VideoFrameSchedulerBase snaps
// render times to the display's vsyncs.
//
// There is no SurfaceFlinger here (art/framework/MEDIA-HOST.md, milestone 3).
// The display the compositor presents on is the host's: its refresh rate is
// the period (Windows' current display mode; 60 Hz where the host reports
// none, as on a display-less runner, and in the Linux reference tool). Its
// phase is not known: the time of the first query stands for a vsync. The
// codec's renderer holds each picture until its present time
// (jni/media_codec.cpp), as SurfaceFlinger does a buffer's desired present
// time. With a period of 0 (the earlier stand-in) the renderer woke up only
// when a picture was due, so a picture was dropped as late (more than 40 ms)
// whenever its thread ran late: 3 of the 15 pictures after the seek on a
// Linux runner in run 48409329278; the Windows runs before showed 24 or 25
// of 30.
#ifdef _WIN32
// The core builds with NOUSER/NOGDI (ART's names collide with them); the
// display mode query needs both (as framework_surface.cpp, which presents).
#undef NOUSER
#undef NOGDI
#include <windows.h>
#endif
#include <utils/RefBase.h>
namespace android::gui {
class ISurfaceComposer : public virtual RefBase {};
}  // namespace android::gui
#include <media/stagefright/VideoFrameScheduler.h>
#include <utils/Timers.h>

namespace android {

namespace {
nsecs_t DisplayPeriod() {
    unsigned hz = 60;
#ifdef _WIN32
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1 && mode.dmDisplayFrequency <= 1000) {
        hz = mode.dmDisplayFrequency;
    }
#endif
    return 1000000000LL / hz;
}
}  // namespace

VideoFrameScheduler::VideoFrameScheduler() : VideoFrameSchedulerBase() {}

void VideoFrameScheduler::updateVsync() {
    const nsecs_t now = systemTime(SYSTEM_TIME_MONOTONIC);
    mVsyncRefreshAt = now + kVsyncRefreshPeriod;
    const nsecs_t period = DisplayPeriod();
    // One vsync grid for the scheduler's lifetime (SurfaceFlinger reports
    // the latest vsync, on the same grid): set at the first query, and again
    // only if the period changes.
    if (mVsyncTime == 0 || period != mVsyncPeriod) mVsyncTime = now;
    mVsyncPeriod = period;
}

void VideoFrameScheduler::release() { mComposer.clear(); }

VideoFrameScheduler::~VideoFrameScheduler() { release(); }

}  // namespace android
