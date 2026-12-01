#pragma once
#include "image.hpp"
#include "memory.hpp"
#include <condition_variable>
#include <thread>

namespace androdos {
class GuestRuntime {
    struct Task;
    Image& image_;
    MemoryArena memory_;
    mutable std::mutex mutex_;
    std::map<uint64_t, std::shared_ptr<Task>> tasks_;
    uint64_t next_id_ = 1, live_ = 0;
    bool closing_ = false, main_finalized_ = false;
    GuestResourceStats stats_{};
public:
    explicit GuestRuntime(Image& image) : image_(image) {}
    ~GuestRuntime();
    GuestRuntime(const GuestRuntime&) = delete;
    MemoryArena& memory() { return memory_; }
    int64_t create(uint64_t entry, uint64_t argument);
    int64_t join(uint64_t id, uint64_t timeout_ms, uint64_t* result);
    int64_t sync_wait(uint64_t address, uint64_t expected, uint64_t timeout_ms);
    int64_t sync_wake(uint64_t address, uint64_t all);
    int64_t sync_storage(uint64_t address, uint64_t size);
    int64_t clock_ns(uint64_t clock_id);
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
