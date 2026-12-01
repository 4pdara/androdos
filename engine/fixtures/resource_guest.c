#include "probe.h"
extern _Thread_local uint64_t androdos_tls_counter;
extern _Thread_local uint64_t androdos_tls_zero;
extern uint64_t androdos_tls_tick(void);
static _Thread_local uint64_t local_counter = 17;
static uint64_t constructor_page, constructor_value, constructor_join;
static uint64_t small_worker(uint64_t argument) { return local_counter * 1000 + androdos_tls_counter + argument; }
__attribute__((constructor)) static void initialize_resources(void) {
    local_counter += 3;
    const int64_t page = androdos_memory_map(4096, ADR_READ | ADR_WRITE);
    if (page <= 0) return;
    constructor_page = (uint64_t)page;
    *(uint64_t*)constructor_page = UINT64_C(0x616e64726f646f73);
    const int64_t thread = androdos_thread_create((uint64_t)&small_worker, 0);
    if (thread > 0) constructor_join = (uint64_t)androdos_thread_join((uint64_t)thread, 1000, &constructor_value);
}
typedef struct Shared Shared;
typedef struct Job { Shared* shared; uint64_t index; } Job;
struct Shared {
    uint32_t gate, ready;
    const ProbeApi* api;
    Job jobs[7];
    uint64_t denied[7], tls[7], self_join[7];
};
static uint32_t load(uint32_t* word) { return __atomic_load_n(word, __ATOMIC_ACQUIRE); }
static void store(uint32_t* word, uint32_t value) { __atomic_store_n(word, value, __ATOMIC_RELEASE); }
static uint64_t work(uint64_t argument) {
    Job* job = (Job*)argument; Shared* shared = job->shared; const uint64_t index = job->index;
    const uint64_t initial = local_counter * 1000 + androdos_tls_counter;
    uint64_t ignored = 0;
    const int64_t self = androdos_thread_self();
    shared->self_join[index] = self > 0 && androdos_thread_join((uint64_t)self, 0, &ignored) == ADR_EDEADLK;
    char bytes[64];
    shared->denied[index] = (shared->api->read_file(shared->api->host_path, bytes, sizeof(bytes)) == -5) +
                           (shared->api->read_file(shared->api->peer_path, bytes, sizeof(bytes)) == -5);
    shared->tls[index] = initial == 17037 && androdos_tls_zero == 0;
    for (uint64_t i = 0; i < 1000; ++i) { ++local_counter; if (androdos_tls_tick() != androdos_tls_counter) return 0; }
    shared->tls[index] &= local_counter == 1017 && androdos_tls_counter == 1037 && androdos_tls_zero == 1000;
    __atomic_fetch_add(&shared->ready, 1, __ATOMIC_RELEASE);
    (void)androdos_wake((uint64_t)&shared->ready, 1);
    while (load(&shared->gate) == 0) {
        const int64_t status = androdos_wait((uint64_t)&shared->gate, 0, 1000);
        if (status != 0 && status != ADR_EAGAIN) return 0;
    }
    return initial + index;
}
static uint64_t hanging_worker(uint64_t argument) {
    (void)argument;
    for (;;) __asm__ volatile("" ::: "memory");
    __builtin_unreachable();
}
#define CHECK(expression) do { if (!(expression)) { result->resource_failure_line = __LINE__; return 0; } } while (0)
#define ERROR(expression) do { CHECK(expression); ++result->resource_errors; } while (0)
uint64_t androdos_resource_probe(const ProbeApi* api, ProbeResult* result) {
    CHECK(constructor_page && *(uint64_t*)constructor_page == UINT64_C(0x616e64726f646f73));
    CHECK(constructor_join == 0 && constructor_value == 17037);
    result->resource_ctor = constructor_value;
    CHECK(local_counter == 20 && androdos_tls_counter == 42);
#ifdef ANDRODOS_RESOURCE_HANG
    CHECK(androdos_thread_create((uint64_t)&hanging_worker, 0) > 0);
    result->resource_workers = result->resource_tls = 3;
    return ANDRODOS_PROBE_MAGIC; // Cleanup must wait; the controller must kill the job.
#endif
    (void)hanging_worker;
    const int64_t allocation = androdos_memory_map(4096, ADR_READ | ADR_WRITE);
    CHECK(allocation > 0); const uint64_t page = (uint64_t)allocation;
    unsigned char* bytes = (unsigned char*)page;
    for (uint64_t i = 0; i < 4096; ++i) CHECK(bytes[i] == 0);
    *(uint64_t*)page = 1234567;
    CHECK(androdos_memory_protect(page, 4096, ADR_READ) == 0 && *(uint64_t*)page == 1234567);
#ifdef ANDRODOS_RESOURCE_READONLY_WRITE
    *(volatile uint64_t*)page = 1;
#endif
    CHECK(androdos_memory_protect(page, 4096, ADR_READ | ADR_WRITE) == 0);
    ERROR(androdos_memory_map(0, 3) == ADR_EINVAL);
    ERROR(androdos_memory_map(1, 3) == ADR_EINVAL);
    ERROR(androdos_memory_map(4096, ADR_READ | ADR_WRITE | ADR_EXEC) == ADR_EACCES);
    ERROR(androdos_memory_protect(page, 4096, 7) == ADR_EACCES);
    ERROR(androdos_memory_protect(page + 1, 4096, 1) == ADR_EINVAL);
    ERROR(androdos_memory_protect((uint64_t)&androdos_resource_probe & ~UINT64_C(4095), 4096, 3) == ADR_ENOENT);
    ERROR(androdos_memory_unmap(page, 8192) == ADR_EINVAL);
    ERROR(androdos_thread_create(1, 0) == ADR_EACCES);
    ERROR(androdos_thread_create(page, 0) == ADR_EACCES);
    uint64_t value = 0;
    ERROR(androdos_thread_join(UINT64_MAX, 0, &value) == ADR_ESRCH);
    ERROR(androdos_thread_join(UINT64_MAX, 0, 0) == ADR_EINVAL);
    *(uint32_t*)page = 0;
    ERROR(androdos_wait(page, 1, 0) == ADR_EAGAIN);
    ERROR(androdos_wait(page, 0, 1) == ADR_ETIMEDOUT);
    ERROR(androdos_wait(page + 1, 0, 1) == ADR_EINVAL);
    ERROR(androdos_wait(page, 0, 5001) == ADR_EINVAL);
    ERROR(androdos_wake(1, 1) == ADR_EINVAL);
    // Prove the RW -> RX transition with real same-architecture code.
#if defined(__aarch64__)
    const unsigned char code[] = {0x60,0x02,0x80,0xd2,0xc0,0x03,0x5f,0xd6};
#else
    const unsigned char code[] = {0xb8,0x13,0,0,0,0xc3};
#endif
    for (uint64_t i = 0; i < sizeof(code); ++i) bytes[i] = code[i];
    CHECK(androdos_memory_protect(page, 4096, ADR_READ | ADR_EXEC) == 0);
    CHECK(((uint64_t (*)(uint64_t))page)(0) == 19);
    const int64_t jit = androdos_thread_create(page, 0);
    CHECK(jit > 0 && androdos_thread_join((uint64_t)jit, 1000, &value) == 0 && value == 19);
    CHECK(androdos_memory_protect(page, 4096, 0) == 0);
    CHECK(androdos_memory_protect(page, 4096, 3) == 0);
    CHECK(androdos_memory_unmap(page, 4096) == 0);
#ifdef ANDRODOS_RESOURCE_FREED_WRITE
    *(volatile uint64_t*)page = 1;
#endif
    ERROR(androdos_memory_unmap(page, 4096) == ADR_ENOENT);
    const int64_t shared_memory = androdos_memory_map(4096, 3); CHECK(shared_memory > 0);
    Shared* shared = (Shared*)(uint64_t)shared_memory; shared->api = api;
    uint64_t ids[7];
    for (uint64_t i = 0; i < 3; ++i) {
        shared->jobs[i].shared = shared; shared->jobs[i].index = i;
        const int64_t id = androdos_thread_create((uint64_t)&work, (uint64_t)&shared->jobs[i]); CHECK(id > 0); ids[i] = (uint64_t)id;
    }
    while (load(&shared->ready) != 3) {
        const uint32_t old = load(&shared->ready); if (old == 3) break;
        const int64_t status = androdos_wait((uint64_t)&shared->ready, old, 1000); CHECK(status == 0 || status == ADR_EAGAIN);
    }
    ERROR(androdos_thread_join(ids[0], 0, &value) == ADR_ETIMEDOUT);
    store(&shared->gate, 1); CHECK(androdos_wake((uint64_t)&shared->gate, 1) == 0);
    for (uint64_t i = 0; i < 3; ++i) {
        CHECK(androdos_thread_join(ids[i], 1000, &value) == 0 && value == 17037 + i);
        CHECK(shared->self_join[i] == 1);
        result->resource_value += value; result->resource_denied += shared->denied[i]; result->resource_tls += shared->tls[i];
        ++result->resource_workers;
    }
    ERROR(androdos_thread_join(ids[0], 0, &value) == ADR_ESRCH);
    CHECK(local_counter == 20 && androdos_tls_counter == 42 && androdos_tls_zero == 0);
    store(&shared->ready, 0); store(&shared->gate, 0);
    for (uint64_t i = 0; i < 7; ++i) {
        shared->jobs[i].shared = shared; shared->jobs[i].index = i;
        const int64_t id = androdos_thread_create((uint64_t)&work, (uint64_t)&shared->jobs[i]); CHECK(id > 0); ids[i] = (uint64_t)id;
    }
    ERROR(androdos_thread_create((uint64_t)&small_worker, 0) == ADR_EAGAIN);
    result->resource_limits |= 4;
    store(&shared->gate, 1); CHECK(androdos_wake((uint64_t)&shared->gate, 1) == 0);
    for (uint64_t i = 0; i < 7; ++i) CHECK(androdos_thread_join(ids[i], 1000, &value) == 0 && value == 17037 + i);
    uint64_t large[3];
    for (uint64_t i = 0; i < 3; ++i) { const int64_t block = androdos_memory_map(4 * 1024 * 1024, 3); CHECK(block > 0); large[i] = (uint64_t)block; }
    ERROR(androdos_memory_map(4 * 1024 * 1024, 3) == ADR_ENOMEM); result->resource_limits |= 1;
    for (uint64_t i = 0; i < 3; ++i) CHECK(androdos_memory_unmap(large[i], 4 * 1024 * 1024) == 0);
    uint64_t small[14];
    for (uint64_t i = 0; i < 14; ++i) { const int64_t block = androdos_memory_map(4096, 3); CHECK(block > 0); small[i] = (uint64_t)block; }
    ERROR(androdos_memory_map(4096, 3) == ADR_ENOMEM); result->resource_limits |= 2;
    for (uint64_t i = 0; i < 13; ++i) CHECK(androdos_memory_unmap(small[i], 4096) == 0);
    CHECK(androdos_memory_unmap((uint64_t)shared, 4096) == 0);
    CHECK(androdos_thread_create((uint64_t)&small_worker, 0) > 0); // Deliberately not joined.
    // Constructor page and one small block are deliberately left for cleanup.
    return ANDRODOS_PROBE_MAGIC;
}
