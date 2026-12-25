/* SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 AndroDos contributors
 * The first use of a declared lock by several threads at once (art/windows/java/thread_locks.c): how many
 * uses fail with the correction, which must be none, and how many with winpthreads alone, to be told. */
#include <pthread.h>
#include <windows.h>
#define THREADS 4
#define ROUNDS 4000
int __real_pthread_rwlock_rdlock(pthread_rwlock_t*);
static pthread_rwlock_t locks[ROUNDS];
static volatile LONG gate[ROUNDS], failed;
static int alone;
static DWORD WINAPI use(void* unused) {
    (void)unused;
    for (int i = 0; i < ROUNDS; ++i) {
        InterlockedIncrement(&gate[i]);
        while (gate[i] < THREADS) SwitchToThread();
        if ((alone ? __real_pthread_rwlock_rdlock(&locks[i]) : pthread_rwlock_rdlock(&locks[i])) || pthread_rwlock_unlock(&locks[i]))
            InterlockedIncrement(&failed);
    }
    return 0;
}
int first_locks(int with_winpthreads_alone) {
    HANDLE threads[THREADS];
    alone = with_winpthreads_alone; failed = 0;
    for (int i = 0; i < ROUNDS; ++i) { locks[i] = PTHREAD_RWLOCK_INITIALIZER; gate[i] = 0; }
    for (int i = 0; i < THREADS; ++i) if (!(threads[i] = CreateThread(NULL, 0, use, NULL, 0, NULL))) return -1;
    WaitForMultipleObjects(THREADS, threads, TRUE, INFINITE);
    for (int i = 0; i < THREADS; ++i) CloseHandle(threads[i]);
    return failed;
}
