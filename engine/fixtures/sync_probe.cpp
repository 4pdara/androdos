#include "probe.h"
#include <pthread.h>
#include <errno.h>
#include <time.h>
extern "C" { extern uint32_t androdos_aosp_wait_calls; }
static thread_local uint64_t marker = 41;
static pthread_mutex_t normal = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t recursive_mutex, checked_mutex, rejected_mutex;
static pthread_mutex_t condition_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t condition, realtime_condition;
static pthread_cond_t rejected_condition;
static uint64_t counter;
static uint32_t ready, predicate;
struct Job { uint64_t kind, tls, owner, elapsed; int clock; int status; };
static Job jobs[3];
static uint32_t load(uint32_t* address) { return __atomic_load_n(address, __ATOMIC_ACQUIRE); }
static void store(uint32_t* address, uint32_t value) { __atomic_store_n(address, value, __ATOMIC_RELEASE); }
static bool wait_for(uint32_t* word, uint32_t value) {
    while (load(word) < value) {
        const auto old = load(word); if (old >= value) break;
        const auto status = androdos_sync_wait((uint64_t)word, old, 1000);
        if (status != 0 && status != ADR_EAGAIN) return false;
    }
    return true;
}
static timespec deadline(int clock, uint64_t milliseconds) {
    timespec end{};
    if (clock_gettime(clock, &end) != 0) return {-1, 0};
    end.tv_nsec += (long)(milliseconds * 1000000);
    end.tv_sec += end.tv_nsec / 1000000000; end.tv_nsec %= 1000000000;
    return end;
}
static uint64_t worker(uint64_t argument) {
    Job* job = (Job*)argument;
    job->tls = marker == 41 && errno == 0; marker = 42; errno = 71;
    if (job->kind == 0) {
        for (unsigned i = 0; i < 1000; ++i) {
            if (pthread_mutex_lock(&normal) != 0) return 0;
            ++counter;
            if (pthread_mutex_unlock(&normal) != 0) return 0;
        }
    } else if (job->kind == 1 || job->kind == 2) {
        auto* mutex = job->kind == 1 ? &checked_mutex : &normal;
        if (job->kind == 1) {
            job->owner = pthread_mutex_unlock(mutex) == EPERM && pthread_mutex_trylock(mutex) == EBUSY;
        }
        const auto before = androdos_clock_ns(1);
        const auto end = deadline(job->clock, 25);
        job->status = pthread_mutex_clocklock(mutex, job->clock, &end);
        job->elapsed = (uint64_t)(androdos_clock_ns(1) - before);
    } else {
        if (pthread_mutex_lock(&condition_mutex) != 0) return 0;
        __atomic_fetch_add(&ready, 1, __ATOMIC_RELEASE);
        (void)androdos_sync_wake((uint64_t)&ready, 1);
        while (predicate == 0) if (pthread_cond_wait(&condition, &condition_mutex) != 0) return 0;
        if (predicate != 77 || pthread_mutex_trylock(&condition_mutex) != EBUSY) return 0;
        if (pthread_mutex_unlock(&condition_mutex) != 0) return 0;
    }
    job->tls &= marker == 42 && errno == 71;
    return 1;
}
#define CHECK(e) do { if (!(e)) { result->sync_failure_line = __LINE__; return 0; } } while (0)
#define REJECT(e) do { CHECK(e); ++result->sync_rejections; } while (0)
static void timing(ProbeResult* result, uint64_t ns) {
    if (result->sync_timeout_min_ns == 0 || ns < result->sync_timeout_min_ns) result->sync_timeout_min_ns = ns;
    if (ns > result->sync_timeout_max_ns) result->sync_timeout_max_ns = ns;
}
extern "C" uint64_t androdos_sync_probe(const ProbeApi* api, ProbeResult* result) {
    (void)api;
    static_assert(sizeof(pthread_mutex_t) == 40 && sizeof(pthread_cond_t) == 48 && sizeof(timespec) == 16, "LP64 ABI");
    CHECK(pthread_mutex_init(&normal, nullptr) == 0);
#ifdef ANDRODOS_SYNC_DESTROYED
    CHECK(pthread_mutex_destroy(&normal) == 0);
    (void)pthread_mutex_lock(&normal); // The pinned target-SDK policy must terminate this child.
    return 0;
#endif
    CHECK(androdos_clock_ns(0) > INT64_C(1000000000000000000));
    const auto mono = androdos_clock_ns(1); CHECK(mono > 0 && androdos_clock_ns(1) >= mono);
    errno = 19; timespec unused{};
    REJECT(clock_gettime(42, &unused) == -1 && errno == EINVAL); errno = 19;
    CHECK(pthread_mutex_lock(&normal) == 0);
    REJECT(pthread_mutex_destroy(&normal) == EBUSY);
    store(&androdos_aosp_wait_calls, 0);
    uint64_t ids[3];
    for (unsigned i = 0; i < 3; ++i) {
        jobs[i] = {}; const auto id = androdos_thread_create((uint64_t)&worker, (uint64_t)&jobs[i]); CHECK(id > 0); ids[i] = (uint64_t)id;
    }
    CHECK(wait_for(&androdos_aosp_wait_calls, 3));
#ifdef ANDRODOS_SYNC_HANG
    // Keep the owner locked. Teardown cannot finish until the controller kills the child.
    return 0;
#endif
    CHECK(pthread_mutex_unlock(&normal) == 0);
    for (unsigned i = 0; i < 3; ++i) {
        uint64_t value = 0; CHECK(androdos_thread_join(ids[i], 1000, &value) == 0 && value == 1 && jobs[i].tls);
        ++result->sync_workers; result->sync_tls += jobs[i].tls;
    }
    CHECK(counter == 3000 && errno == 19 && marker == 41); result->sync_mutex_value = counter;
    pthread_mutexattr_t attr{}; CHECK(pthread_mutexattr_init(&attr) == 0);
    CHECK(pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE) == 0 && pthread_mutex_init(&recursive_mutex, &attr) == 0);
    CHECK(pthread_mutex_lock(&recursive_mutex) == 0 && pthread_mutex_lock(&recursive_mutex) == 0);
    CHECK(pthread_mutex_unlock(&recursive_mutex) == 0 && pthread_mutex_unlock(&recursive_mutex) == 0);
    CHECK(pthread_mutex_unlock(&recursive_mutex) == EPERM); ++result->sync_owner_checks;
    CHECK(pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_ERRORCHECK) == 0 && pthread_mutex_init(&checked_mutex, &attr) == 0);
    CHECK(pthread_mutex_lock(&checked_mutex) == 0);
    CHECK(pthread_mutex_lock(&checked_mutex) == EDEADLK); ++result->sync_owner_checks;
    CHECK(pthread_mutex_trylock(&checked_mutex) == EBUSY); ++result->sync_owner_checks;
    for (unsigned i = 0; i < 3; ++i) {
        if (i == 1) CHECK(pthread_mutex_lock(&normal) == 0);
        jobs[0] = {}; jobs[0].kind = i == 0 ? 1 : 2; jobs[0].clock = i == 2 ? CLOCK_REALTIME : CLOCK_MONOTONIC;
        const auto id = androdos_thread_create((uint64_t)&worker, (uint64_t)&jobs[0]); CHECK(id > 0);
        uint64_t value = 0; CHECK(androdos_thread_join((uint64_t)id, 1000, &value) == 0 && value == 1 && jobs[0].tls);
        CHECK(jobs[0].status == ETIMEDOUT && jobs[0].elapsed >= 15000000 && jobs[0].elapsed < 2500000000);
        if (i == 0) { CHECK(jobs[0].owner); result->sync_owner_checks += 2; CHECK(pthread_mutex_unlock(&checked_mutex) == 0); }
        timing(result, jobs[0].elapsed); ++result->sync_timed_out; ++result->sync_workers; result->sync_tls += jobs[0].tls;
    }
    CHECK(pthread_mutex_unlock(&normal) == 0);
    pthread_condattr_t ca{}; CHECK(pthread_condattr_init(&ca) == 0 && pthread_condattr_setclock(&ca, CLOCK_MONOTONIC) == 0);
    CHECK(pthread_cond_init(&condition, &ca) == 0 && pthread_cond_init(&realtime_condition, nullptr) == 0);
    for (unsigned phase = 0; phase < 2; ++phase) {
        store(&ready, 0); predicate = 0;
        const unsigned count = phase == 0 ? 3 : 1;
        for (unsigned i = 0; i < count; ++i) {
            jobs[i] = {}; jobs[i].kind = 3;
            const auto id = androdos_thread_create((uint64_t)&worker, (uint64_t)&jobs[i]); CHECK(id > 0); ids[i] = (uint64_t)id;
        }
        CHECK(wait_for(&ready, count)); CHECK(pthread_mutex_lock(&condition_mutex) == 0);
        predicate = 77;
        CHECK((phase == 0 ? pthread_cond_broadcast(&condition) : pthread_cond_signal(&condition)) == 0);
        CHECK(pthread_mutex_unlock(&condition_mutex) == 0);
        for (unsigned i = 0; i < count; ++i) {
            uint64_t value = 0; CHECK(androdos_thread_join(ids[i], 1000, &value) == 0 && value == 1 && jobs[i].tls);
            result->sync_cond_value += 77; ++result->sync_workers; result->sync_tls += jobs[i].tls;
        }
    }
    for (int clock = 0; clock <= 1; ++clock) {
        auto* cond = clock == 0 ? &realtime_condition : &condition;
        CHECK(pthread_mutex_lock(&condition_mutex) == 0);
        const auto before = androdos_clock_ns(1); const auto end = deadline(clock, 25); int status;
        do { status = pthread_cond_timedwait(cond, &condition_mutex, &end); } while (status == 0);
        const uint64_t elapsed = (uint64_t)(androdos_clock_ns(1) - before);
        CHECK(status == ETIMEDOUT && elapsed >= 15000000 && elapsed < 2500000000);
        CHECK(pthread_mutex_trylock(&condition_mutex) == EBUSY);
        const timespec invalid{0, 1000000000};
        REJECT(pthread_cond_timedwait(cond, &condition_mutex, &invalid) == EINVAL);
        REJECT(pthread_cond_clockwait(cond, &condition_mutex, 42, &end) == EINVAL);
        CHECK(pthread_mutex_unlock(&condition_mutex) == 0);
        timing(result, elapsed); ++result->sync_timed_out;
    }
    REJECT(pthread_mutex_clocklock(&normal, 42, &unused) == EINVAL);
    REJECT(pthread_mutexattr_setpshared(&attr, PTHREAD_PROCESS_SHARED) == ENOTSUP);
    REJECT(pthread_mutexattr_setprotocol(&attr, PTHREAD_PRIO_INHERIT) == ENOTSUP);
    attr = 0x10; REJECT(pthread_mutex_init(&rejected_mutex, &attr) == ENOTSUP);
    attr = 0x20; REJECT(pthread_mutex_init(&rejected_mutex, &attr) == ENOTSUP);
    REJECT(pthread_condattr_setpshared(&ca, PTHREAD_PROCESS_SHARED) == ENOTSUP);
    ca = 1; REJECT(pthread_cond_init(&rejected_condition, &ca) == ENOTSUP);
    pthread_mutex_t stack_mutex{}; REJECT(pthread_mutex_init(&stack_mutex, nullptr) == ENOTSUP);
    __atomic_store_n((uint16_t*)&rejected_mutex, (uint16_t)0xc000, __ATOMIC_RELAXED);
    REJECT(pthread_mutex_lock(&rejected_mutex) == ENOTSUP && pthread_mutex_destroy(&rejected_mutex) == ENOTSUP);
    __atomic_store_n((uint16_t*)&rejected_mutex, (uint16_t)0x2000, __ATOMIC_RELAXED);
    REJECT(pthread_mutex_trylock(&rejected_mutex) == ENOTSUP);
    const auto memory = androdos_memory_map(4096, 3); CHECK(memory > 0);
    auto* mm = (pthread_mutex_t*)(uint64_t)memory; auto* cc = (pthread_cond_t*)((uint64_t)memory + 64);
    CHECK(pthread_mutex_init(mm, nullptr) == 0 && pthread_cond_init(cc, nullptr) == 0 && pthread_mutex_lock(mm) == 0);
    const auto before = androdos_clock_ns(1); const auto end = deadline(CLOCK_REALTIME, 25); int status;
    do { status = pthread_cond_timedwait(cc, mm, &end); } while (status == 0);
    const uint64_t elapsed = (uint64_t)(androdos_clock_ns(1) - before);
    CHECK(status == ETIMEDOUT && elapsed >= 15000000 && elapsed < 2500000000);
    CHECK(pthread_mutex_trylock(mm) == EBUSY && pthread_mutex_unlock(mm) == 0);
    CHECK(pthread_cond_destroy(cc) == 0 && pthread_mutex_destroy(mm) == 0 && androdos_memory_unmap((uint64_t)memory, 4096) == 0);
    timing(result, elapsed); ++result->sync_timed_out;
    CHECK(pthread_cond_destroy(&condition) == 0 && pthread_cond_destroy(&realtime_condition) == 0);
    CHECK(pthread_mutex_destroy(&normal) == 0 && pthread_mutex_destroy(&recursive_mutex) == 0 && pthread_mutex_destroy(&checked_mutex) == 0 && pthread_mutex_destroy(&condition_mutex) == 0);
    return ANDRODOS_PROBE_MAGIC;
}
