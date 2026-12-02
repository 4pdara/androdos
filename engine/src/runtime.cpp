#include "runtime.hpp"
#include <windows.h>
#include <atomic>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <optional>

namespace androdos {
namespace {
thread_local GuestRuntime* current_runtime = nullptr;
thread_local uint64_t current_thread = 0;
}
RuntimeBinding::RuntimeBinding(GuestRuntime& runtime, uint64_t thread_id) {
    if (current_runtime) throw ElfError("A resource runtime is already bound to this thread");
    current_runtime = &runtime; current_thread = thread_id;
}
RuntimeBinding::~RuntimeBinding() {
    if (current_runtime) current_runtime->palette_thread_exit();
    current_runtime = nullptr; current_thread = 0;
}
struct GuestRuntime::Task {
    std::thread thread;
    std::mutex mutex;
    std::condition_variable changed;
    bool ready = false, started = false, done = false;
    int64_t error = 0;
    uint64_t value = 0;
};
GuestRuntime::~GuestRuntime() { close(); }
int64_t GuestRuntime::create(uint64_t entry, uint64_t argument) {
    bool pinned = false;
    if (!image_.executable(entry)) {
        if (memory_.pin_executable(entry) != 0) return ADR_EACCES;
        pinned = true;
    }
    std::unique_lock lock(mutex_);
    if (closing_ || tasks_.size() >= 16 || live_ >= 7) {
        if (pinned) memory_.unpin_executable(entry);
        return closing_ ? ADR_EBUSY : ADR_EAGAIN;
    }
    const auto id = next_id_++;
    std::shared_ptr<Task> task;
    try { task = std::make_shared<Task>(); tasks_.emplace(id, task); }
    catch (...) { if (pinned) memory_.unpin_executable(entry); return ADR_ENOMEM; }
    ++live_;
    try {
        task->thread = std::thread([this, task, id, entry, argument, pinned] {
            bool started = false; int64_t error = 0; uint64_t value = 0;
            try {
                // Finish runtime/TLS attachment before create returns success.
                std::optional<TlsBinding> tls;
                if (image_.tls_domain()->modules() != 0) tls.emplace(*image_.tls_domain());
                RuntimeBinding binding(*this, id);
                { std::lock_guard state(task->mutex); task->started = task->ready = true; }
                task->changed.notify_all(); started = true;
                value = invoke_thread(reinterpret_cast<void*>(entry), argument);
                // Destructors can use TLS/resources; publish done only afterwards.
                image_.finalize_thread();
            } catch (...) { error = started ? ADR_EFAULT : ADR_EAGAIN; }
            if (pinned) memory_.unpin_executable(entry);
            { std::lock_guard runtime_lock(mutex_); --live_; }
            { std::lock_guard state(task->mutex);
              task->ready = task->done = true; task->error = error; task->value = value; }
            task->changed.notify_all();
        });
    } catch (...) {
        --live_; tasks_.erase(id);
        if (pinned) memory_.unpin_executable(entry);
        return ADR_EAGAIN;
    }
    stats_.peak_threads = std::max(stats_.peak_threads, live_);
    lock.unlock();
    { std::unique_lock state(task->mutex); task->changed.wait(state, [&] { return task->ready; });
      if (!task->started) { state.unlock(); uint64_t ignored = 0; (void)join(id, 5000, &ignored); return ADR_EAGAIN; } }
    { std::lock_guard runtime_lock(mutex_); ++stats_.threads_created; }
    return static_cast<int64_t>(id);
}
int64_t GuestRuntime::join(uint64_t id, uint64_t timeout_ms, uint64_t* result) {
    if (!result || timeout_ms > 5000) return ADR_EINVAL;
    if (id != 0 && id == current_thread) return ADR_EDEADLK;
    std::shared_ptr<Task> task;
    { std::lock_guard lock(mutex_); const auto found = tasks_.find(id);
      if (found == tasks_.end()) return ADR_ESRCH; task = found->second; }
    { std::unique_lock state(task->mutex);
      if (!task->changed.wait_for(state, std::chrono::milliseconds(timeout_ms), [&] { return task->done; })) return ADR_ETIMEDOUT; }
    std::lock_guard lock(mutex_);
    const auto found = tasks_.find(id);
    if (found == tasks_.end() || found->second != task) return ADR_ESRCH;
    // done is published after the worker releases all runtime/TLS resources.
    // It cannot re-enter the runtime while join holds this mutex.
    task->thread.join(); tasks_.erase(found); ++stats_.threads_joined;
    if (task->error) return task->error;
    *result = task->value; return 0;
}
void GuestRuntime::close() noexcept {
    { std::lock_guard lock(mutex_); closing_ = true; }
    for (;;) {
        std::shared_ptr<Task> task; uint64_t id = 0;
        { std::lock_guard lock(mutex_); if (tasks_.empty()) break;
          id = tasks_.begin()->first; task = tasks_.begin()->second; }
        { std::unique_lock state(task->mutex); task->changed.wait(state, [&] { return task->done; }); }
        std::lock_guard lock(mutex_);
        const auto found = tasks_.find(id);
        if (found == tasks_.end()) continue;
        task->thread.join(); tasks_.erase(found); ++stats_.threads_joined; ++stats_.automatic_joins;
    }
    if (!main_finalized_) {
        main_finalized_ = true;
        if (current_runtime == this && current_thread == 0) image_.finalize_thread();
        if (current_runtime == this && current_thread == 0) palette_thread_exit();
    }
    memory_.close();
}
int64_t GuestRuntime::sync_wait(uint64_t address, uint64_t expected, uint64_t timeout_ms) {
    const auto managed = memory_.wait(address, expected, timeout_ms);
    if (managed != ADR_ENOENT) return managed;
    if (!image_.writable(address, 4)) return ADR_EACCES;
    // Image lifetime extends past all worker joins. Its data cannot be unmapped
    // or reprotected by the resource ABI, so no arena lease is needed here.
    auto* word = reinterpret_cast<uint32_t*>(address);
    uint32_t compare = static_cast<uint32_t>(expected);
    if (std::atomic_ref<uint32_t>(*word).load(std::memory_order_acquire) != compare) return ADR_EAGAIN;
    { std::lock_guard lock(mutex_); ++stats_.waits; }
    if (WaitOnAddress(word, &compare, sizeof(compare), static_cast<DWORD>(timeout_ms))) return 0;
    return GetLastError() == ERROR_TIMEOUT ? ADR_ETIMEDOUT : ADR_EIO;
}
int64_t GuestRuntime::sync_wake(uint64_t address, uint64_t all) {
    const auto managed = memory_.wake(address, all);
    if (managed != ADR_ENOENT) return managed;
    if (!image_.writable(address, 4)) return ADR_EACCES;
    if (all) WakeByAddressAll(reinterpret_cast<void*>(address)); else WakeByAddressSingle(reinterpret_cast<void*>(address));
    { std::lock_guard lock(mutex_); ++stats_.wakes; }
    return 0;
}
int64_t GuestRuntime::sync_storage(uint64_t address, uint64_t size) {
    if ((address & 3) != 0 || size == 0 || size > 4 * 1024 * 1024) return ADR_EINVAL;
    return memory_.writable(address, size) || image_.writable(address, size) ? 0 : ADR_EACCES;
}
int64_t GuestRuntime::clock_ns(uint64_t clock_id) {
    constexpr uint64_t billion = 1000000000;
    if (clock_id == 0) {
        FILETIME time{}; GetSystemTimePreciseAsFileTime(&time);
        const uint64_t ticks = (uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
        constexpr uint64_t epoch = 116444736000000000;
        if (ticks < epoch || ticks - epoch > uint64_t(INT64_MAX) / 100) return ADR_EIO;
        return static_cast<int64_t>((ticks - epoch) * 100);
    }
    if (clock_id != 1) return ADR_EINVAL;
    LARGE_INTEGER ticks{}, frequency{};
    if (!QueryPerformanceCounter(&ticks) || !QueryPerformanceFrequency(&frequency) || ticks.QuadPart < 0 ||
        frequency.QuadPart <= 0 || frequency.QuadPart > static_cast<int64_t>(billion)) return ADR_EIO;
    const auto count = static_cast<uint64_t>(ticks.QuadPart), rate = static_cast<uint64_t>(frequency.QuadPart);
    const auto seconds = count / rate, fraction = (count % rate) * billion / rate;
    if (seconds > (uint64_t(INT64_MAX) - fraction) / billion) return ADR_EIO;
    return static_cast<int64_t>(seconds * billion + fraction);
}
GuestResourceStats GuestRuntime::stats() const {
    auto result = memory_.stats();
    std::lock_guard lock(mutex_);
    result.threads_created = stats_.threads_created; result.threads_joined = stats_.threads_joined;
    result.automatic_joins = stats_.automatic_joins; result.peak_threads = stats_.peak_threads;
    result.live_threads = live_; result.waits += stats_.waits; result.wakes += stats_.wakes; return result;
}
int64_t GuestRuntime::palette_call(uint64_t operation, uint64_t argument) {
    return palette_ ? palette_->call(operation, argument) : ADR_ENOSYS;
}
void GuestRuntime::palette_thread_exit() noexcept {
    if (palette_ && palette_->thread_exit() != 0) std::terminate();
}
// Every entry is a small typed ABI adapter, never a Windows DLL symbol lookup.
// Error translation stays inside the host; no C++ exception crosses guest code.
namespace {
template<class F> int64_t call_resource(F&& function) noexcept {
    if (!current_runtime) return ADR_EINVAL;
    try { return function(*current_runtime); }
    catch (const std::bad_alloc&) { return ADR_ENOMEM; }
    catch (...) { return ADR_EIO; }
}
}
extern "C" int64_t host_resource_map(uint64_t size, uint64_t flags) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.memory().map(size, flags); });
}
extern "C" int64_t host_resource_map_low4g(uint64_t size, uint64_t flags) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.memory().map_low4g(size, flags); });
}
extern "C" int64_t host_resource_protect(uint64_t address, uint64_t size, uint64_t flags) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.memory().protect(address, size, flags); });
}
extern "C" int64_t host_resource_unmap(uint64_t address, uint64_t size) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.memory().unmap(address, size); });
}
extern "C" int64_t host_resource_create(uint64_t entry, uint64_t argument) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.create(entry, argument); });
}
extern "C" int64_t host_resource_join(uint64_t id, uint64_t timeout, uint64_t* result) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.join(id, timeout, result); });
}
extern "C" int64_t host_resource_self() noexcept { return current_runtime ? static_cast<int64_t>(current_thread) : ADR_EINVAL; }
extern "C" int64_t host_resource_wait(uint64_t address, uint64_t expected, uint64_t timeout) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.memory().wait(address, expected, timeout); });
}
extern "C" int64_t host_resource_wake(uint64_t address, uint64_t all) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.memory().wake(address, all); });
}
extern "C" int64_t host_resource_sync_wait(uint64_t address, uint64_t expected, uint64_t timeout) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.sync_wait(address, expected, timeout); });
}
extern "C" int64_t host_resource_sync_wake(uint64_t address, uint64_t all) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.sync_wake(address, all); });
}
extern "C" int64_t host_resource_storage(uint64_t address, uint64_t size) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.sync_storage(address, size); });
}
extern "C" int64_t host_resource_clock(uint64_t clock) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.clock_ns(clock); });
}
extern "C" int64_t host_resource_art_dex(uint64_t operation) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.art_dex_call(operation); });
}
extern "C" int64_t host_resource_art_memmap(uint64_t operation) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.art_memmap_call(operation); });
}
extern "C" int64_t host_resource_palette(uint64_t operation, uint64_t argument) noexcept {
    return call_resource([&](GuestRuntime& r) { return r.palette_call(operation, argument); });
}
#if !defined(ANDRODOS_ARM64)
extern "C" int64_t guest_resource_map(uint64_t, uint64_t);
extern "C" int64_t guest_resource_map_low4g(uint64_t, uint64_t);
extern "C" int64_t guest_resource_protect(uint64_t, uint64_t, uint64_t);
extern "C" int64_t guest_resource_unmap(uint64_t, uint64_t);
extern "C" int64_t guest_resource_create(uint64_t, uint64_t);
extern "C" int64_t guest_resource_join(uint64_t, uint64_t, uint64_t*);
extern "C" int64_t guest_resource_self();
extern "C" int64_t guest_resource_wait(uint64_t, uint64_t, uint64_t);
extern "C" int64_t guest_resource_wake(uint64_t, uint64_t);
extern "C" int64_t guest_resource_sync_wait(uint64_t, uint64_t, uint64_t);
extern "C" int64_t guest_resource_sync_wake(uint64_t, uint64_t);
extern "C" int64_t guest_resource_storage(uint64_t, uint64_t);
extern "C" int64_t guest_resource_clock(uint64_t);
extern "C" int64_t guest_resource_palette(uint64_t, uint64_t);
extern "C" int64_t guest_resource_art_memmap(uint64_t);
extern "C" int64_t guest_resource_art_dex(uint64_t);
#endif
uintptr_t resource_import(const std::string& name) {
    struct Export { const char* name; uintptr_t address; };
#if defined(ANDRODOS_ARM64)
#define ADR_ADDRESS(key) reinterpret_cast<uintptr_t>(&host_resource_##key)
#else
#define ADR_ADDRESS(key) reinterpret_cast<uintptr_t>(&guest_resource_##key)
#endif
    const Export exports[] = {
        {"androdos_memory_map", ADR_ADDRESS(map)}, {"androdos_memory_protect", ADR_ADDRESS(protect)},
        {"androdos_memory_map_low4g", ADR_ADDRESS(map_low4g)},
        {"androdos_memory_unmap", ADR_ADDRESS(unmap)}, {"androdos_thread_create", ADR_ADDRESS(create)},
        {"androdos_thread_join", ADR_ADDRESS(join)}, {"androdos_thread_self", ADR_ADDRESS(self)},
        {"androdos_wait", ADR_ADDRESS(wait)}, {"androdos_wake", ADR_ADDRESS(wake)},
        {"androdos_sync_wait", ADR_ADDRESS(sync_wait)}, {"androdos_sync_wake", ADR_ADDRESS(sync_wake)},
        {"androdos_sync_storage", ADR_ADDRESS(storage)}, {"androdos_clock_ns", ADR_ADDRESS(clock)},
        {"androdos_art_palette", ADR_ADDRESS(palette)},
        {"androdos_art_memmap_test", ADR_ADDRESS(art_memmap)},
        {"androdos_art_dex_test", ADR_ADDRESS(art_dex)}
    };
#undef ADR_ADDRESS
    for (const auto& item : exports) if (name == item.name) return item.address;
    return 0;
}
}
