#pragma once
#include "fault_types.h"

namespace art::windows {
using FaultCallback = bool (*)(int, siginfo_t*, void*);

// The callback receives a native CONTEXT pointer. Installation and removal
// occur during serialized VM startup/shutdown. The containing image stays
// pinned, matching ART's library lifetime requirement across thread exit.
unsigned long InstallFaultHandler(FaultCallback callback) noexcept;
unsigned long RemoveFaultHandler() noexcept;
}  // namespace art::windows
