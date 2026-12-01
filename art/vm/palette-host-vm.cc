// AndroDos Linux VM-host tracing and actual OS nice-priority backend.
// This is not Android's system service and is never part of the Windows engine.
// Missing APIs deliberately use the client's PALETTE_STATUS_NOT_SUPPORTED fallback.
#include "palette/palette.h"
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cstdint>

namespace {
struct Span { uint64_t start = 0; };
thread_local std::array<Span, 64> spans{};
thread_local uint64_t depth = 0;
std::atomic<uint64_t> begins{0}, ends{0}, elapsed{0}, errors{0}, name_bytes{0};
uint64_t now() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count());
}
}
extern "C" palette_status_t PaletteTraceEnabled(bool* enabled) {
  if (!enabled) { ++errors; return PALETTE_STATUS_INVALID_ARGUMENT; }
  *enabled = true;
  return PALETTE_STATUS_OK;
}
extern "C" palette_status_t PaletteTraceBegin(const char* name) {
  if (!name || depth == spans.size()) { ++errors; return PALETTE_STATUS_INVALID_ARGUMENT; }
  const auto length = strnlen(name, 4097);
  if (length == 0 || length > 4096) { ++errors; return PALETTE_STATUS_INVALID_ARGUMENT; }
  spans[depth++].start = now();
  name_bytes += length; ++begins;
  return PALETTE_STATUS_OK;
}
extern "C" palette_status_t PaletteTraceEnd() {
  if (depth == 0) { ++errors; return PALETTE_STATUS_INVALID_ARGUMENT; }
  const auto stop = now(), start = spans[--depth].start;
  elapsed += stop >= start ? stop - start : 0;
  ++ends;
  return PALETTE_STATUS_OK;
}
// Host-test introspection, resolved only after the original palette client dlopens us.
// No direct DT_NEEDED dependency from libdexfile or the smoke program to this backend.
extern "C" void AndroDosPaletteSnapshot(uint64_t values[6]) {
  values[0] = begins.load(); values[1] = ends.load();
  values[2] = depth; values[3] = errors.load();
  values[4] = elapsed.load(); values[5] = name_bytes.load();
}

#include <cerrno>
#include <cstdlib>
#include <sys/resource.h>

namespace {
// Explicit Linux host policy for Java's ten advisory priority levels.
constexpr int kNiceValues[] = {19, 10, 5, 1, 0, -2, -4, -8, -16, -20};
}
extern "C" palette_status_t PaletteSchedSetPriority(int32_t tid, int32_t priority) {
  if (tid < 0 || priority < 1 || priority > 10) return PALETTE_STATUS_INVALID_ARGUMENT;
  if (setpriority(PRIO_PROCESS, static_cast<id_t>(tid), kNiceValues[priority - 1]) != 0)
    return PALETTE_STATUS_CHECK_ERRNO;
  return PALETTE_STATUS_OK;
}
extern "C" palette_status_t PaletteSchedGetPriority(int32_t tid, int32_t* priority) {
  if (tid < 0 || priority == nullptr) return PALETTE_STATUS_INVALID_ARGUMENT;
  errno = 0;
  const int actual = getpriority(PRIO_PROCESS, static_cast<id_t>(tid));
  if (actual == -1 && errno != 0) return PALETTE_STATUS_CHECK_ERRNO;
  int nearest = 0;
  for (int i = 1; i < 10; ++i)
    if (std::abs(actual - kNiceValues[i]) < std::abs(actual - kNiceValues[nearest])) nearest = i;
  *priority = nearest + 1;
  return PALETTE_STATUS_OK;
}
