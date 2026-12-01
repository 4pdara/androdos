#include "palette/palette.h"
#include <cerrno>
#include <climits>
#include <cstdio>
#include <sys/resource.h>

int main() {
  int checks = 0;
  auto check = [&](bool ok, const char* name) {
    if (!ok) std::fprintf(stderr, "palette VM host check failed: %s (errno=%d)\n", name, errno);
    ++checks;
    return ok;
  };
  int priority = 777;
  if (!check(PaletteSchedGetPriority(0, &priority) == PALETTE_STATUS_OK && priority >= 1 && priority <= 10, "current OS priority")) return 1;
  if (!check(PaletteSchedGetPriority(0, nullptr) == PALETTE_STATUS_INVALID_ARGUMENT, "null output")) return 2;
  if (!check(PaletteSchedGetPriority(-1, &priority) == PALETTE_STATUS_INVALID_ARGUMENT, "negative thread")) return 3;
  if (!check(PaletteSchedSetPriority(0, 0) == PALETTE_STATUS_INVALID_ARGUMENT, "below Java range")) return 4;
  if (!check(PaletteSchedSetPriority(0, 11) == PALETTE_STATUS_INVALID_ARGUMENT, "above Java range")) return 5;
  priority = 777;
  errno = 0;
  if (!check(PaletteSchedGetPriority(INT_MAX, &priority) == PALETTE_STATUS_CHECK_ERRNO && errno == ESRCH && priority == 777, "missing thread preserves errno/output")) return 6;
  if (!check(PaletteSchedSetPriority(0, 1) == PALETTE_STATUS_OK, "lower actual kernel priority")) return 7;
  errno = 0;
  int actual_nice = getpriority(PRIO_PROCESS, 0);
  if (!check(errno == 0 && actual_nice == 19, "independent kernel nice verification")) return 8;
  if (!check(PaletteSchedGetPriority(0, &priority) == PALETTE_STATUS_OK && priority == 1, "Java priority roundtrip")) return 9;
  errno = 0;
  auto raised = PaletteSchedSetPriority(0, 5);
  const bool permission_denied = raised == PALETTE_STATUS_CHECK_ERRNO && (errno == EACCES || errno == EPERM);
  if (!check(raised == PALETTE_STATUS_OK || permission_denied, "privilege result propagated")) return 10;
  errno = 0;
  actual_nice = getpriority(PRIO_PROCESS, 0);
  if (!check(errno == 0 && actual_nice == (raised == PALETTE_STATUS_OK ? 0 : 19), "failed priority change is never reported as success")) return 11;
  bool unsupported_output = true;
  if (!check(PaletteShouldReportJniInvocations(&unsupported_output) == PALETTE_STATUS_NOT_SUPPORTED && unsupported_output, "unimplemented API stays unsupported")) return 12;
  int fd = 777;
  if (!check(PaletteAshmemCreateRegion("probe", 4096, &fd) == PALETTE_STATUS_NOT_SUPPORTED && fd == 777, "ashmem remains unsupported")) return 13;
  bool trace = false;
  if (!check(PaletteTraceEnabled(&trace) == PALETTE_STATUS_OK && trace, "real host trace enabled")) return 14;
  if (!check(PaletteTraceBegin("palette-vm-probe") == PALETTE_STATUS_OK && PaletteTraceEnd() == PALETTE_STATUS_OK, "actual timed span")) return 15;
  std::printf("{\"status\":\"linux-host-palette-verified\",\"checks\":%d,\"kernel_nice_verified\":true,\"errno_propagated\":true,\"unsupported_preserved\":true,\"priority_raise_denied\":%s}\n", checks, permission_denied ? "true" : "false");
  return 0;
}
