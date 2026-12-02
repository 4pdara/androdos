#pragma once
#include "memmap_abi.h"
#include <windows.h>
#include <cstdint>
namespace androdos {
class ArtMemMapBridge {
    HMODULE module_ = nullptr;
    using Call = int64_t (*)(uint64_t);
    using Read = void (*)(AdrMemMapStats*);
    Call call_ = nullptr;
    Read read_ = nullptr;
public:
    ArtMemMapBridge();
    ~ArtMemMapBridge();
    ArtMemMapBridge(const ArtMemMapBridge&) = delete;
    int64_t call(uint64_t operation) const { return call_(operation); }
    AdrMemMapStats stats() const;
};
}
