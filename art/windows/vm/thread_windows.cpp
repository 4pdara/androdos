// Native implementations of the original ART Thread CPU-time methods.
#include "thread.h"
#include "base/logging.h"
#include "thread_platform.h"

namespace art {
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
