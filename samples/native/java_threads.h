// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Threads of Java that native code knows, as Unity's IL2CPP knows its main thread (which Java
// started): its garbage collector stops each with pthread_kill, and forgets it in a key's destructor
// when the thread ends. libc must know such a thread (else pthread_kill ends the process), and must
// run that destructor. Java calls jt_thread() on JT_THREADS new threads, jt_stop() on its own, joins
// them and calls jt_ended(). The texts are right with "".
#pragma once
#include "stop_threads.h"

enum { JT_THREADS = 6, JT_ROUNDS = 60 };
static struct {
    pthread_mutex_t lock;
    pthread_key_t key;
    pthread_t threads[JT_THREADS];   // as the collector's table; 0: forgotten
    volatile int epoch, stopped, finish, seen[JT_THREADS], ended, wrong_end, objects;
    volatile uint64_t turns[JT_THREADS];
    sem_t ready, answered, never, gone;
} jt;
static __thread int jt_index = -1;

static void jt_forget(void* value) {
    const int i = (int)(intptr_t)value - 1;
    pthread_mutex_lock(&jt.lock);
    if (i < 0 || i >= JT_THREADS || !pthread_equal(jt.threads[i], pthread_self()) || jt_index != i) jt.wrong_end = jt.wrong_end + 1;
    else jt.threads[i] = 0;
    jt.ended = jt.ended + 1;
    pthread_mutex_unlock(&jt.lock);
    sem_post(&jt.gone);
}
#ifdef __cplusplus
namespace {
struct JtObject { bool used = false; ~JtObject() { if (used) __atomic_add_fetch(&jt.objects, 1, __ATOMIC_SEQ_CST); } };
thread_local JtObject jt_object;
}
#endif
static void jt_on_go(int signal_number, siginfo_t* info, void* context) { (void)signal_number; (void)info; (void)context; }
static void jt_on_stop(int signal_number, siginfo_t* info, void* context) {
    const int saved = errno, mine = jt.epoch;
    (void)signal_number; (void)info; (void)context;
    if (jt_index >= 0 && pthread_equal(jt.threads[jt_index], pthread_self())) jt.seen[jt_index] = mine;
    sem_post(&jt.answered);
    sigset_t all_but_go;
    sigfillset(&all_but_go);
    sigdelset(&all_but_go, ST_GO);
    do sigsuspend(&all_but_go); while (jt.stopped && jt.epoch == mine);
    sem_post(&jt.answered);
    errno = saved;
}
static int jt_wait(sem_t* what, int count) {
    for (int i = 0; i < count; ++i) {
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_sec += 20;
        while (sem_timedwait(what, &until) != 0) if (errno != EINTR) return i;
    }
    return count;
}
static const char* jt_prepare(void) {
    memset(&jt, 0, sizeof jt);
    pthread_mutex_init(&jt.lock, NULL);
    sem_init(&jt.ready, 0, 0);
    sem_init(&jt.answered, 0, 0);
    sem_init(&jt.never, 0, 0);
    sem_init(&jt.gone, 0, 0);
    return pthread_key_create(&jt.key, jt_forget) ? "pthread_key_create" : "";
}
static void jt_thread(int i) {
    jt_index = i;
#ifdef __cplusplus
    jt_object.used = true;
#endif
    pthread_setspecific(jt.key, (void*)(intptr_t)(i + 1));
    pthread_mutex_lock(&jt.lock);
    jt.threads[i] = pthread_self();
    pthread_mutex_unlock(&jt.lock);
    sem_post(&jt.ready);
    if (i % 2) while (!jt.finish) jt.turns[i] = jt.turns[i] + 1;
    else while (sem_wait(&jt.never) != 0) if (errno != EINTR) break;
}
static const char* jt_stop(void) {
    static char text[200];
    struct sigaction stop, go, old_stop, old_go;
    text[0] = 0;
    int count = jt_wait(&jt.ready, JT_THREADS);
    if (count != JT_THREADS) { snprintf(text, sizeof text, "%d of %d Java threads came", count, JT_THREADS); return text; }
    memset(&stop, 0, sizeof stop);
    stop.sa_flags = SA_SIGINFO | SA_RESTART;
    sigfillset(&stop.sa_mask);
    go = stop;
    sigdelset(&stop.sa_mask, ST_GO);
    stop.sa_sigaction = jt_on_stop;
    go.sa_sigaction = jt_on_go;
    sigaction(ST_STOP, &stop, &old_stop);
    sigaction(ST_GO, &go, &old_go);
    for (int round = 1; round <= JT_ROUNDS && !text[0]; ++round) {
        jt.epoch = round;
        __sync_synchronize();
        jt.stopped = 1;
        for (int i = 0; i < JT_THREADS; ++i) {
            const int r = pthread_kill(jt.threads[i], ST_STOP);
            if (r) snprintf(text, sizeof text, "round %d: pthread_kill of Java thread %d: %d", round, i, r);
        }
        count = text[0] ? 0 : jt_wait(&jt.answered, JT_THREADS);
        if (!text[0] && count != JT_THREADS) snprintf(text, sizeof text, "round %d: %d of %d Java threads stopped", round, count, JT_THREADS);
        for (int i = 0; i < JT_THREADS && !text[0]; ++i)
            if (jt.seen[i] != round) snprintf(text, sizeof text, "round %d: Java thread %d did not run the handler", round, i);
        const uint64_t before = jt.turns[1];
        usleep(300);
        if (!text[0] && jt.turns[1] != before) snprintf(text, sizeof text, "round %d: a Java thread ran while it was stopped", round);
        __sync_synchronize();
        jt.stopped = 0;
        for (int i = 0; i < JT_THREADS; ++i) pthread_kill(jt.threads[i], ST_GO);
        count = jt_wait(&jt.answered, JT_THREADS);
        if (!text[0] && count != JT_THREADS) snprintf(text, sizeof text, "round %d: %d of %d Java threads went on", round, count, JT_THREADS);
    }
    jt.finish = 1;
    for (int i = 0; i < JT_THREADS; ++i) sem_post(&jt.never);
    sigaction(ST_STOP, &old_stop, NULL);
    sigaction(ST_GO, &old_go, NULL);
    return text;
}
static const char* jt_ended(void) {
    static char text[160];
    text[0] = 0;
    const int count = jt_wait(&jt.gone, JT_THREADS);
    int left = 0;
    pthread_mutex_lock(&jt.lock);
    for (int i = 0; i < JT_THREADS; ++i) left += jt.threads[i] != 0;
    pthread_mutex_unlock(&jt.lock);
    if (count != JT_THREADS || jt.wrong_end || left)
        snprintf(text, sizeof text, "the key's destructor ran for %d of %d Java threads, wrongly for %d; %d not forgotten", count, JT_THREADS, jt.wrong_end, left);
#ifdef __cplusplus
    if (!text[0] && jt.objects != JT_THREADS) snprintf(text, sizeof text, "thread_local destructors: %d of %d", jt.objects, JT_THREADS);
#endif
    pthread_key_delete(jt.key);
    return text;
}
