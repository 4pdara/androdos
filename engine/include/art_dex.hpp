#pragma once
#include "dex_abi.h"
#include <windows.h>
#include <cstdint>
namespace androdos {
class ArtDexBridge {
    HMODULE module_ = nullptr;
    using Call = int64_t (*)(uint64_t);
    using Read = void (*)(AdrDexStats*);
    Call call_ = nullptr;
    Read read_ = nullptr;
public:
    ArtDexBridge();
    ~ArtDexBridge();
    ArtDexBridge(const ArtDexBridge&) = delete;
    int64_t call(uint64_t operation) const { return call_(operation); }
    AdrDexStats stats() const;
};
}
