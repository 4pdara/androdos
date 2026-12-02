#pragma once
#include <ctime>

namespace art::windows {
// Private, process-local 32-bit wait words used by ART mutexes and conditions.
int Wait(volatile int* address, int expected, const timespec* relative_timeout) noexcept;
// Absolute Unix realtime deadline, rechecked across bounded native waits.
int WaitUntil(volatile int* address, int expected, const timespec* absolute_timeout) noexcept;
void Wake(volatile int* address, bool all) noexcept;
}  // namespace art::windows
