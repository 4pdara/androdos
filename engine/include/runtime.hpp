#pragma once
#include "image.hpp"
#include "memory.hpp"
#include "palette.hpp"
#include "art_memmap.hpp"
#include "art_dex.hpp"
#include <condition_variable>
#include <thread>

namespace androdos {
class GuestRuntime {
    struct Task;
    Image& image_;
    MemoryArena memory_;
    std::unique_ptr<PaletteBridge> palette_;
    std::unique_ptr<ArtMemMapBridge> art_memmap_;
    std::unique_ptr<ArtDexBridge> art_dex_;
    mutable std::mutex mutex_;
    std::map<uint64_t, std::shared_ptr<Task>> tasks_;
    uint64_t next_id_ = 1, live_ = 0;
    bool closing_ = false, main_finalized_ = false;
    GuestResourceStats stats_{};
public:
    explicit GuestRuntime(Image& image) : image_(image), palette_(image.uses_palette ? std::make_unique<PaletteBridge>() : nullptr),
        art_memmap_(image.uses_art_memmap ? std::make_unique<ArtMemMapBridge>() : nullptr),
        art_dex_(image.uses_art_dex ? std::make_unique<ArtDexBridge>() : nullptr) {}
    ~GuestRuntime();
    GuestRuntime(const GuestRuntime&) = delete;
    MemoryArena& memory() { return memory_; }
    int64_t create(uint64_t entry, uint64_t argument);
    int64_t join(uint64_t id, uint64_t timeout_ms, uint64_t* result);
    int64_t sync_wait(uint64_t address, uint64_t expected, uint64_t timeout_ms);
    int64_t sync_wake(uint64_t address, uint64_t all);
    int64_t sync_storage(uint64_t address, uint64_t size);
    int64_t clock_ns(uint64_t clock_id);
    int64_t palette_call(uint64_t operation, uint64_t argument);
    void palette_thread_exit() noexcept;
    int64_t art_memmap_call(uint64_t operation) { return art_memmap_ ? art_memmap_->call(operation) : ADR_ENOSYS; }
    AdrMemMapStats art_memmap_stats() const { return art_memmap_ ? art_memmap_->stats() : AdrMemMapStats{}; }
    int64_t art_dex_call(uint64_t operation) { return art_dex_ ? art_dex_->call(operation) : ADR_ENOSYS; }
    AdrDexStats art_dex_stats() const { return art_dex_ ? art_dex_->stats() : AdrDexStats{}; }
    AdrPaletteStats palette_stats() const { return palette_ ? palette_->stats() : AdrPaletteStats{}; }
    void close() noexcept;
    GuestResourceStats stats() const;
};
class RuntimeBinding {
public:
    RuntimeBinding(GuestRuntime& runtime, uint64_t thread_id);
    ~RuntimeBinding();
    RuntimeBinding(const RuntimeBinding&) = delete;
};
uint64_t invoke_thread(void* entry, uint64_t argument);
uintptr_t resource_import(const std::string& name);
}
