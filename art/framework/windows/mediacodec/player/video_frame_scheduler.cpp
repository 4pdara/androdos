// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libstagefright's VideoFrameScheduler (VideoFrameScheduler.cpp) asks
// SurfaceFlinger (ISurfaceComposer.getDisplayStats) for the display's vsync
// time and period, to snap NuPlayer's render times to vsync. There is no
// SurfaceFlinger service here (art/framework/MEDIA-HOST.md, milestone 3): the
// period is unknown (0), which the original VideoFrameSchedulerBase treats
// as it does a failed query on Android: render times are used as given and
// the compositor presents each frame at its time (jni/media_codec.cpp).
#include <utils/RefBase.h>
namespace android::gui {
class ISurfaceComposer : public virtual RefBase {};
}  // namespace android::gui
#include <media/stagefright/VideoFrameScheduler.h>
#include <utils/Timers.h>

namespace android {

VideoFrameScheduler::VideoFrameScheduler() : VideoFrameSchedulerBase() {}

void VideoFrameScheduler::updateVsync() {
    mVsyncRefreshAt = systemTime(SYSTEM_TIME_MONOTONIC) + kVsyncRefreshPeriod;
    mVsyncTime = 0;
    mVsyncPeriod = 0;
}

void VideoFrameScheduler::release() { mComposer.clear(); }

VideoFrameScheduler::~VideoFrameScheduler() { release(); }

}  // namespace android
