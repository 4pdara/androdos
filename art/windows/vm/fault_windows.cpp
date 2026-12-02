#include "fault_handler.h"
#include <windows.h>

namespace art {
uintptr_t FaultManager::GetFaultPc(siginfo_t*, void* context) {
    const auto* native = static_cast<const CONTEXT*>(context);
    return native->Rsp == 0 ? 0 : native->Rip;
}

uintptr_t FaultManager::GetFaultSp(void* context) {
    return static_cast<const CONTEXT*>(context)->Rsp;
}
}  // namespace art
