#pragma once
#include "palette_abi.h"
#include <windows.h>

namespace androdos {
class PaletteBridge {
    using Call = int64_t (*)(uint64_t, uint64_t);
    using Exit = int64_t (*)();
    using Read = int64_t (*)(AdrPaletteStats*);
    HMODULE module_ = nullptr;
    Call call_ = nullptr;
    Exit exit_ = nullptr;
    Read read_ = nullptr;
public:
    PaletteBridge();
    ~PaletteBridge();
    PaletteBridge(const PaletteBridge&) = delete;
    int64_t call(uint64_t operation, uint64_t argument) noexcept { return call_(operation, argument); }
    int64_t thread_exit() noexcept { return exit_(); }
    AdrPaletteStats stats() const;
};
}
