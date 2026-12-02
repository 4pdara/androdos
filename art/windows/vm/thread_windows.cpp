// Windows implementations of the original ART Thread platform methods.
#include "thread.h"
#include "base/logging.h"
#include "thread_platform.h"

namespace art {
void Thread::InitCpu() {
    // GS belongs to the Windows TEB. C++ ART accesses the native TLS slot via
    // Thread::Current. Managed assembly entry points still require their port.
    tlsPtr_.self = this;
}

void Thread::CleanupCpu() {
    CHECK_EQ(tlsPtr_.self, this);
}

uint64_t Thread::GetCpuMicroTime() const {
    return GetCpuNanoTime() / 1000;
}

uint64_t Thread::GetCpuNanoTime() const {
    uint64_t time = 0;
    const auto error = windows::ThreadCpuNanoseconds(tlsPtr_.pthread_self, &time);
    CHECK_EQ(error, 0UL) << "GetThreadTimes failed";
    return time;
}
}  // namespace art
