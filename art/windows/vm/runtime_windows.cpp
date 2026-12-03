#include "runtime.h"
#include "runtime_common.h"
#include "runtime_platform.h"

namespace art {
void Runtime::InitPlatformSignalHandlers() {
    // FaultManager separately installs VEH for ART access violations. Windows
    // owns terminal native exception dispatch; POSIX signal handlers are absent.
    CHECK_EQ(windows::InitializeCrashDiagnostics(),0UL);
}
void FlagRuntimeAbort() {windows::FlagCrashAbort();}
}
