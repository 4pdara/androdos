// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Stops every thread with a signal and lets it go on with a second one, as the garbage collector of
// Unity's IL2CPP and of Mono does (bdwgc, pthread_stop_world.c). C and C++, x86_64 and arm64; the
// test apps of both run it (jni/ndk.c, jni/armapp.cpp). stop_threads() is right with "" and else
// says what was wrong.
#pragma once
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#if defined(__x86_64__)
#include <immintrin.h>
#endif

enum { ST_STOP = SIGPWR, ST_GO = SIGXCPU, ST_THREADS = 8, ST_ROUNDS = 150 };
static struct {
    volatile int stopped, epoch, finish;
    volatile int seen[ST_THREADS];
    volatile uint64_t turns[ST_THREADS];
    volatile uintptr_t stack[ST_THREADS];
    volatile int interrupted[ST_THREADS];
    char wrong[ST_THREADS][80];
    sem_t answered, never;
    pthread_mutex_t lock;
    pthread_cond_t changed;
    int pipe[2];
} st;
static __thread int st_index = -1;

static void st_on_go(int signal_number, siginfo_t* info, void* context) { (void)signal_number; (void)info; (void)context; }
static void st_on_stop(int signal_number, siginfo_t* info, void* context) {
    const int saved = errno, mine = st.epoch;
    const int right = signal_number == ST_STOP && info->si_signo == ST_STOP && info->si_code == SI_TKILL && info->si_pid == getpid() && context;
    st.stack[st_index] = (uintptr_t)&saved;
    st.seen[st_index] = right ? mine : -1;
    sem_post(&st.answered);
    sigset_t all_but_go;
    sigfillset(&all_but_go);
    sigdelset(&all_but_go, ST_GO);
    do sigsuspend(&all_but_go); while (st.stopped && st.epoch == mine);
    sem_post(&st.answered);
    errno = saved;
}

// Work whose every register counts: it must give the same result however often it is stopped.
static __attribute__((noinline)) double st_numbers(void) {
    double a = 1, b = 0.5, c = 0.25, d = 3;
    uint64_t x = 88172645463325252ull, sum = 0;
    for (int i = 0; i < 20000; ++i) {
        a = a * 0.999 + b; b = b * 1.0001 - c; c = c * 0.99 + d * 1e-3; d = d * 0.9999 + a * 1e-4;
        x ^= x << 13; x ^= x >> 7; x ^= x << 17; sum += x;
    }
    return a + b + c + d + (double)(sum >> 12);
}
#if defined(__x86_64__)
static __attribute__((noinline, target("avx"))) double st_wide(void) {
    __m256d a = _mm256_set_pd(1, 2, 3, 4), b = _mm256_set_pd(0.5, 0.25, 0.125, 0.75), c = _mm256_set1_pd(0.9999);
    for (int i = 0; i < 40000; ++i) { a = _mm256_add_pd(_mm256_mul_pd(a, c), b); b = _mm256_mul_pd(b, c); }
    double out[4];
    _mm256_storeu_pd(out, _mm256_add_pd(a, b));
    return out[0] + 3 * out[1] + 5 * out[2] + 7 * out[3];
}
#endif
#define ST_WRONG(...) do { if (!st.wrong[i][0]) snprintf(st.wrong[i], sizeof st.wrong[i], __VA_ARGS__); } while (0)
static void* st_run(void* argument) {
    const int i = st_index = (int)(intptr_t)argument;
    if (i < 2) {
        double (*work)(void) = st_numbers;
#if defined(__x86_64__)
        if (i == 1 && __builtin_cpu_supports("avx")) work = st_wide;
#endif
        const double first = work();
        st.seen[i] = 0;
        while (!st.finish) {
            const double again = work();
            if (again != first) ST_WRONG("the numbers changed: %a, %a", first, again);
            st.turns[i] = st.turns[i] + 1;
        }
    } else if (i == 2) {  // no system call and no call at all: only a signal gets in
        st.seen[i] = 0;
        while (!st.finish) st.turns[i] = st.turns[i] + 1;
    } else if (i == 3) {
        pthread_mutex_lock(&st.lock);
        st.seen[i] = 0;
        while (!st.finish) pthread_cond_wait(&st.changed, &st.lock);
        pthread_mutex_unlock(&st.lock);
    } else if (i == 4) {
        st.seen[i] = 0;
        while (!st.finish) {
            struct timespec wait = {1, 0}, left = {-1, -1};
            if (nanosleep(&wait, &left) == 0) continue;
            if (errno != EINTR || left.tv_sec < 0 || left.tv_sec > 1 || left.tv_nsec < 0) ST_WRONG("nanosleep: errno %d, %ld left", errno, (long)left.tv_sec);
            st.interrupted[i] = st.interrupted[i] + 1;
        }
    } else if (i == 5) {  // SA_RESTART: the read goes on
        char c = 0;
        st.seen[i] = 0;
        const ssize_t got = read(st.pipe[0], &c, 1);
        if (got != 1 || c != 'x') ST_WRONG("read: %d, errno %d", (int)got, errno);
    } else if (i == 6) {  // poll never restarts
        st.seen[i] = 0;
        while (!st.finish) {
            if (poll(NULL, 0, 1000) == 0) continue;
            if (errno != EINTR) ST_WRONG("poll: errno %d", errno);
            st.interrupted[i] = st.interrupted[i] + 1;
        }
    } else {
        st.seen[i] = 0;
        while (sem_wait(&st.never) != 0) if (errno != EINTR) { ST_WRONG("sem_wait: errno %d", errno); break; }
    }
    return NULL;
}
static int st_answers(int count) {
    for (int i = 0; i < count; ++i) {
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += 20;
        while (sem_timedwait(&st.answered, &until) != 0) if (errno != EINTR) return i;
    }
    return count;
}
static const char* stop_threads(void) {
    static char text[200];
    pthread_t threads[ST_THREADS];
    struct sigaction stop, go, old_stop, old_go;
    memset(&st, 0, sizeof st);
    text[0] = 0;
    sem_init(&st.answered, 0, 0);
    sem_init(&st.never, 0, 0);
    pthread_mutex_init(&st.lock, NULL);
    pthread_cond_init(&st.changed, NULL);
    if (pipe(st.pipe) != 0) return "pipe";
    memset(&stop, 0, sizeof stop);
    stop.sa_flags = SA_SIGINFO | SA_RESTART;
    sigfillset(&stop.sa_mask);
    go = stop;
    sigdelset(&stop.sa_mask, ST_GO);
    stop.sa_sigaction = st_on_stop;
    go.sa_sigaction = st_on_go;
    sigaction(ST_STOP, &stop, &old_stop);
    sigaction(ST_GO, &go, &old_go);
    for (int i = 0; i < ST_THREADS; ++i) {
        st.seen[i] = -2;
        if (pthread_create(&threads[i], NULL, st_run, (void*)(intptr_t)i) != 0) return "pthread_create";
    }
    for (int i = 0; i < ST_THREADS; ++i) while (st.seen[i] == -2) usleep(1000);
    const struct timespec pause = {0, 300000};
    for (int round = 1; round <= ST_ROUNDS && !text[0]; ++round) {
        st.epoch = round;
        __sync_synchronize();
        st.stopped = 1;
        for (int i = 0; i < ST_THREADS; ++i) {
            const int r = pthread_kill(threads[i], ST_STOP);
            if (r) snprintf(text, sizeof text, "round %d: pthread_kill of thread %d: %d", round, i, r);
        }
        int count = text[0] ? 0 : st_answers(ST_THREADS);
        if (!text[0] && count != ST_THREADS) {
            int used = snprintf(text, sizeof text, "round %d: %d of %d stopped; not:", round, count, ST_THREADS);
            for (int i = 0; i < ST_THREADS; ++i) if (st.seen[i] != round) used += snprintf(text + used, sizeof text - (size_t)used, " %d", i);
        }
        uint64_t before[3];
        for (int i = 0; i < 3; ++i) before[i] = st.turns[i];
        nanosleep(&pause, NULL);
        for (int i = 0; i < 3 && !text[0]; ++i)
            if (st.turns[i] != before[i]) snprintf(text, sizeof text, "round %d: thread %d ran while it was stopped", round, i);
        for (int i = 0; i < ST_THREADS && !text[0]; ++i)
            if (st.seen[i] != round || !st.stack[i]) snprintf(text, sizeof text, "round %d: the handler of thread %d got something else", round, i);
        __sync_synchronize();
        st.stopped = 0;
        for (int i = 0; i < ST_THREADS; ++i) pthread_kill(threads[i], ST_GO);
        count = st_answers(ST_THREADS);
        if (!text[0] && count != ST_THREADS) snprintf(text, sizeof text, "round %d: %d of %d went on", round, count, ST_THREADS);
        nanosleep(&pause, NULL);
    }
    if (text[0]) return text;  // threads that did not answer may never end
    st.finish = 1;
    pthread_mutex_lock(&st.lock);
    pthread_cond_broadcast(&st.changed);
    pthread_mutex_unlock(&st.lock);
    sem_post(&st.never);
    if (write(st.pipe[1], "x", 1) != 1) return "write";
    for (int i = 0; i < ST_THREADS; ++i) {
        pthread_join(threads[i], NULL);
        if (st.wrong[i][0] && !text[0]) snprintf(text, sizeof text, "thread %d: %s", i, st.wrong[i]);
    }
    if (!text[0] && (st.interrupted[4] < ST_ROUNDS / 2 || st.interrupted[6] < ST_ROUNDS / 2))
        snprintf(text, sizeof text, "waits that ended with EINTR: nanosleep %d, poll %d of %d", st.interrupted[4], st.interrupted[6], ST_ROUNDS);
    if (!text[0] && (!st.turns[0] || !st.turns[1] || !st.turns[2])) snprintf(text, sizeof text, "a thread did not work");
    close(st.pipe[0]);
    close(st.pipe[1]);
    sigaction(ST_STOP, &old_stop, NULL);
    sigaction(ST_GO, &old_go, NULL);
    return text;
}
