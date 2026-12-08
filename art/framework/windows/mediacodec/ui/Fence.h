#pragma once
// libui's Fence: a kernel sync_file. C2Fence.cpp wraps such fences for
// buffers that come from hardware producers. In this process buffers carry
// no kernel fences: every fence made here is invalid, as a Fence over fd -1
// is on Android, and waiting on one returns at once.
#include <stdint.h>
#include <utils/Errors.h>
#include <utils/RefBase.h>
#include <utils/Timers.h>
namespace android {
class Fence : public LightRefBase<Fence> {
public:
    static const sp<Fence> NO_FENCE;
    enum class Status { Invalid, Unsignaled, Signaled };
    Fence() = default;
    explicit Fence(int fd) : mFd(fd) {}
    bool isValid() const { return mFd >= 0; }
    int get() const { return mFd; }
    int dup() const { return -1; }
    status_t wait(int /*timeout*/) { return isValid() ? INVALID_OPERATION : NO_ERROR; }
    status_t waitForever(const char* /*logname*/) { return wait(-1); }
    Status getStatus() const { return isValid() ? Status::Unsignaled : Status::Invalid; }
    nsecs_t getSignalTime() const { return -1; }
    static sp<Fence> merge(const char* /*name*/, const sp<Fence>& /*f1*/, const sp<Fence>& /*f2*/) { return NO_FENCE; }
private:
    int mFd = -1;
};
}  // namespace android
