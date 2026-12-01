#include "probe.h"
#include <pthread.h>
#include <errno.h>
#include <time.h>
static thread_local uint64_t marker = 53;
static pthread_key_t primary, recycled;
static pthread_t main_id;
static uint32_t ready, gate;
static ProbeResult* output;
struct Job { uint64_t index, kind, rounds, failed, tls; pthread_t id; };
static Job jobs[7], main_job;
static void increment(uint64_t* word) { __atomic_fetch_add(word, 1, __ATOMIC_RELAXED); }
static bool wait_for(uint32_t* word, uint32_t value) {
    for (;;) {
        const auto old = __atomic_load_n(word, __ATOMIC_ACQUIRE);
        if (old >= value) return true;
        const int64_t status = androdos_sync_wait((uint64_t)word, old, 1000);
        if (status != 0 && status != ADR_EAGAIN) return false;
    }
}
static void destructor(void* pointer) {
#ifdef ANDRODOS_THREAD_FAULT
    (void)pointer; __builtin_trap();
#endif
#ifdef ANDRODOS_THREAD_HANG
    (void)pointer; for (;;) { __asm__ volatile("" ::: "memory"); }
#endif
    auto* job = (Job*)pointer;
    increment(&output->key_destructors); ++job->rounds;
    timespec now{};
    if (pthread_getspecific(primary) != nullptr || !pthread_equal(pthread_self(), job->id) ||
        marker != (job->kind == 2 ? 53 : 60 + job->index) || errno != (job->kind == 2 ? 19 : 71) ||
        clock_gettime(CLOCK_MONOTONIC, &now) != 0 || now.tv_sec < 0) { job->failed = 1; return; }
    const auto memory = androdos_memory_map(4096, ADR_READ | ADR_WRITE);
    if (memory <= 0 || androdos_memory_unmap((uint64_t)memory, 4096) != 0) { job->failed = 1; return; }
    if (job->kind != 2 && pthread_setspecific(primary, job) != 0) { job->failed = 1; return; }
    increment(&output->thread_cleanup_verified);
}
static void* worker(void* pointer) {
    auto* job = (Job*)pointer;
    job->tls = marker == 53 && errno == 0;
    marker = 60 + job->index; errno = 71;
    if (job->kind == 0 && (pthread_setspecific(primary, job) != 0 ||
        pthread_getspecific(primary) != job || pthread_setspecific(recycled, job) != 0)) return nullptr;
    __atomic_fetch_add(&ready, 1, __ATOMIC_RELEASE);
    (void)androdos_sync_wake((uint64_t)&ready, 1);
    if (!wait_for(&gate, 1)) return nullptr;
    if (!pthread_equal(pthread_self(), job->id) || pthread_equal(pthread_self(), main_id) ||
        pthread_join(pthread_self(), nullptr) != EDEADLK || pthread_getspecific(recycled) != nullptr) return nullptr;
    job->tls &= marker == 60 + job->index && errno == 71;
    return (void*)(uintptr_t)((job->kind == 0 ? 0x100 : 0x200) + job->index);
}
#define CHECK(e) do { if (!(e)) { result->thread_failure_line = __LINE__; return 0; } } while (0)
#define REJECT(e) do { CHECK(e); ++result->thread_rejections; } while (0)
#define KEY_REJECT(e) do { CHECK(e); ++result->key_rejections; } while (0)
extern "C" uint64_t androdos_thread_probe(const ProbeApi* api, ProbeResult* result) {
    (void)api; output = result; main_id = pthread_self(); errno = 19;
    CHECK(main_id == 1 && pthread_equal(main_id, pthread_self()));
    KEY_REJECT(pthread_getspecific(-1) == nullptr);
    KEY_REJECT(pthread_setspecific(-1, (void*)1) == EINVAL);
    KEY_REJECT(pthread_key_delete(-1) == EINVAL);
    KEY_REJECT(pthread_setspecific(0, (void*)1) == EINVAL);
    KEY_REJECT(pthread_key_delete(0) == EINVAL);
    pthread_key_t keys[130];
    for (unsigned i = 0; i < 130; ++i) { CHECK(pthread_key_create(&keys[i], nullptr) == 0); ++result->key_capacity; }
    pthread_key_t overflow = 17;
    CHECK(pthread_key_create(&overflow, nullptr) == EAGAIN && overflow == 17);
    for (unsigned i = 0; i < 130; ++i) CHECK(pthread_key_delete(keys[i]) == 0);
    KEY_REJECT(pthread_key_delete(keys[0]) == EINVAL);
    CHECK(pthread_key_create(&primary, destructor) == 0 && pthread_key_create(&recycled, nullptr) == 0);
    CHECK(pthread_setspecific(recycled, &main_job) == 0);
    pthread_attr_t unsupported{}; pthread_t ignored = 123;
    REJECT(pthread_create(nullptr, nullptr, worker, nullptr) == EINVAL);
    REJECT(pthread_create(&ignored, &unsupported, worker, nullptr) == ENOTSUP && ignored == 123);
    REJECT(pthread_create(&ignored, nullptr, nullptr, nullptr) == EINVAL);
    REJECT(pthread_create(&ignored, nullptr, (void* (*)(void*))(uintptr_t)1, nullptr) == EACCES);
    REJECT(pthread_join(main_id, nullptr) == EDEADLK);
    REJECT(pthread_join(999999, nullptr) == ESRCH);
    REJECT(pthread_detach(main_id) == ENOTSUP);
    for (unsigned phase = 0; phase < 2; ++phase) {
        __atomic_store_n(&ready, 0, __ATOMIC_RELEASE); __atomic_store_n(&gate, 0, __ATOMIC_RELEASE);
        const unsigned count = phase == 0 ? 3 : 7;
        for (unsigned i = 0; i < count; ++i) {
            jobs[i] = {}; jobs[i].index = i; jobs[i].kind = phase;
            CHECK(pthread_create(&jobs[i].id, nullptr, worker, &jobs[i]) == 0);
        }
        CHECK(wait_for(&ready, count));
        if (phase == 0) {
            const auto old = recycled; CHECK(pthread_key_delete(recycled) == 0);
            KEY_REJECT(pthread_setspecific(recycled, &main_job) == EINVAL);
            CHECK(pthread_key_create(&recycled, nullptr) == 0 && recycled == old && pthread_getspecific(recycled) == nullptr);
        } else REJECT(pthread_create(&ignored, nullptr, worker, nullptr) == EAGAIN);
        __atomic_store_n(&gate, 1, __ATOMIC_RELEASE); (void)androdos_sync_wake((uint64_t)&gate, 1);
        for (unsigned i = 0; i < count; ++i) {
            void* value = nullptr; CHECK(pthread_join(jobs[i].id, &value) == 0);
            CHECK((uintptr_t)value == (phase == 0 ? 0x100 : 0x200) + i && jobs[i].tls && !jobs[i].failed);
            if (phase == 0) { CHECK(jobs[i].rounds == PTHREAD_DESTRUCTOR_ITERATIONS); result->key_rounds = jobs[i].rounds; }
            else CHECK(jobs[i].rounds == 0);
            ++result->thread_workers; result->thread_tls += jobs[i].tls; result->thread_value += (uintptr_t)value;
        }
    }
    REJECT(pthread_join(jobs[0].id, nullptr) == ESRCH);
    CHECK(result->key_destructors == 12 && result->thread_cleanup_verified == 12);
    CHECK(pthread_key_delete(recycled) == 0 && marker == 53 && errno == 19);
    main_job = {}; main_job.kind = 2; main_job.id = main_id;
    CHECK(pthread_setspecific(primary, &main_job) == 0);
    // The controller must run main's destructor after joining workers and
    // before releasing runtime/TLS. It updates the shared test report to 13.
    return ANDRODOS_PROBE_MAGIC;
}
