// Exercises the host port through the unchanged production dlopen/dlsym client.
#include "palette/palette.h"
#include <dlfcn.h>
#include <array>
#include <iostream>
#include <stdexcept>
static void check(bool ok) { if (!ok) throw std::runtime_error("palette host contract failed"); }
int main() {
  try {
    bool enabled = false;
    check(PaletteTraceEnabled(&enabled) == PALETTE_STATUS_OK && enabled);
    check(PaletteTraceEnabled(nullptr) == PALETTE_STATUS_INVALID_ARGUMENT);
    check(PaletteTraceEnd() == PALETTE_STATUS_INVALID_ARGUMENT);
    check(PaletteTraceBegin(nullptr) == PALETTE_STATUS_INVALID_ARGUMENT);
    for (unsigned i = 0; i < 64; ++i) check(PaletteTraceBegin("original-palette-host-contract") == PALETTE_STATUS_OK);
    check(PaletteTraceBegin("overflow") == PALETTE_STATUS_INVALID_ARGUMENT);
    for (unsigned i = 0; i < 64; ++i) check(PaletteTraceEnd() == PALETTE_STATUS_OK);
    int32_t priority = 777;
    check(PaletteSchedGetPriority(0, &priority) == PALETTE_STATUS_NOT_SUPPORTED && priority == 777);
    void* handle = dlopen("libartpalette-system.so", RTLD_NOW | RTLD_NOLOAD);
    check(handle != nullptr);
    auto snapshot = reinterpret_cast<void (*)(uint64_t*)>(dlsym(handle, "AndroDosPaletteSnapshot"));
    check(snapshot != nullptr);
    std::array<uint64_t, 6> stats{};
    snapshot(stats.data());
    check(stats[0] == 64 && stats[1] == 64 && stats[2] == 0 && stats[3] == 4 && stats[4] > 0 && stats[5] > 0);
    dlclose(handle);
    std::cout << "{\"passed\":true,\"original_palette_client\":true,\"traces\":64,"
                 "\"invalid_calls_rejected\":4,\"unsupported_api_rejected\":true,"
                 "\"java_executed\":false,\"windows_execution\":false}\n";
    return 0;
  } catch (...) { std::cerr << "Palette host port contract failed\n"; return 1; }
}
