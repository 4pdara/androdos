// Windows implementations of the original ART Thread platform methods.
#include "thread.h"
#include "base/logging.h"
#include "thread_platform.h"

namespace art {
void Thread::SetUpAlternateSignalStack() {
    // VEH runs on the OS thread stack. Windows reserves exception headroom
    // rather than installing a Unix sigaltstack mapping.
    size_t guaranteed = 0;
    CHECK_EQ(windows::EnsureExceptionStackReserve(32 * 1024, &guaranteed), 0UL);
    CHECK_GE(guaranteed, 32u * 1024u);
}

void Thread::TearDownAlternateSignalStack() {
    // Windows cannot shrink this guarantee. The OS retains it across ART
    // detach/reattach and releases it with the OS thread's stack reservation.
    size_t guaranteed = 0;
    CHECK_EQ(windows::EnsureExceptionStackReserve(0, &guaranteed), 0UL);
}

void Thread::MadviseAwayAlternateSignalStack() {
    // There is no separate signal-stack mapping to discard. Never decommit the
    // Windows stack or its moving guard/exception reserve from a suspend check.
}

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
