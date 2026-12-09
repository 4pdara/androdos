// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// NuPlayer's AWakeLock (libmediaplayerservice nuplayer/AWakeLock.h): a
// PARTIAL_WAKE_LOCK taken through the power manager service while a player
// plays without a screen. This engine runs the app as a Windows process with
// no device sleep to hold off (art/framework/MEDIA-HOST.md, milestone 3): the
// lock is counted and always granted (player/nuplayer_host.cpp). Same class,
// same methods as the original.
#ifndef A_WAKELOCK_H_
#define A_WAKELOCK_H_

#include <media/stagefright/foundation/ABase.h>
// The original header reaches the trace macros (cutils/trace.h) through the
// power manager's headers; NuPlayerRenderer.cpp uses them.
#include <cutils/trace.h>
#include <utils/RefBase.h>

namespace android {

class AWakeLock : public RefBase {
public:
    AWakeLock();
    // returns true if wakelock was acquired
    bool acquire();
    void release(bool force = false);
    virtual ~AWakeLock();

private:
    uint32_t mWakeLockCount;
    DISALLOW_EVIL_CONSTRUCTORS(AWakeLock);
};

}  // namespace android

#endif  // A_WAKELOCK_H_
