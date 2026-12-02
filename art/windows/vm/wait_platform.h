#pragma once
#include <ctime>

namespace art::windows {
// Private, process-local 32-bit wait words used by ART mutexes and conditions.
int Wait(volatile int* address, int expected, const timespec* relative_timeout) noexcept;
void Wake(volatile int* address, bool all) noexcept;
}  // namespace art::windows
