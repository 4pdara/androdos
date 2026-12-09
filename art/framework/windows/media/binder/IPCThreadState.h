#pragma once
// libbinder's IPCThreadState: the identity of the Binder caller. Media calls
// here are direct calls inside the app's process, so the caller is the app
// itself (an application uid, see android/binder_ibinder.h).
#include <sys/types.h>
#include <unistd.h>
#include <android/binder_ibinder.h>
namespace android {
class IPCThreadState {
public:
    static IPCThreadState* self() { static IPCThreadState state; return &state; }
    uid_t getCallingUid() const { return static_cast<uid_t>(AIBinder_getCallingUid()); }
    pid_t getCallingPid() const { return getpid(); }
    int64_t clearCallingIdentity() { return 0; }
    void restoreCallingIdentity(int64_t) {}
    // Pending commands of this thread to the Binder driver (none in process).
    void flushCommands() {}
};
}  // namespace android
