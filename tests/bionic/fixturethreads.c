// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// samples/native/java_threads.h for the probe (elf-libc-probe java-threads), whose threads are Windows' own, as Java's are.
#define _GNU_SOURCE
#include "../../samples/native/java_threads.h"
#include "../../samples/native/file_times.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>
const char* threads_prepare(void){return jt_prepare();}
void threads_run(int i){jt_thread(i);}
const char* threads_stop(void){return jt_stop();}
const char* threads_ended(void){return jt_ended();}
const char* threads_files(void){return file_times("/data/files/times.bin");}
const char* threads_native(void){return stop_threads();}

// A thread that waits for an idle connection rests, and what ends its wait ends it at once. Before,
// it went round and round: a connection can always be written to, and nobody had asked for that.
static int64_t ns_of(clockid_t clock) { struct timespec t; clock_gettime(clock, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static int pair_of(int out[2]) {
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t size = sizeof a;
    const int door = socket(AF_INET, SOCK_STREAM, 0);
    if (door < 0 || bind(door, (struct sockaddr*)&a, size) || listen(door, 1) || getsockname(door, (struct sockaddr*)&a, &size)) return -1;
    out[0] = socket(AF_INET, SOCK_STREAM, 0);
    if (connect(out[0], (struct sockaddr*)&a, size) || (out[1] = accept(door, NULL, NULL)) < 0) return -1;
    for (int i = 0; i < 2; ++i) fcntl(out[i], F_SETFL, O_NONBLOCK);
    return close(door);
}
static struct { int event, back, rounds; } calls;
static void* caller(void* unused) {
    uint64_t one = 1, got;
    for (int i = 0; i < calls.rounds; ++i) {
        struct pollfd answer = { calls.back, POLLIN, 0 };
        if (write(calls.event, &one, 8) != 8 || poll(&answer, 1, 5000) != 1 || read(calls.back, &got, 8) != 8) break;
    }
    return unused;
}
const char* threads_rest(void) {
    static char text[240];
    int s[2], e = epoll_create1(0);
    uint64_t got;
    char byte = 7;
    text[0] = 0;
    calls.event = eventfd(0, EFD_NONBLOCK); calls.back = eventfd(0, EFD_NONBLOCK); calls.rounds = 200;
    if (e < 0 || pair_of(s)) return "no connection";
    struct epoll_event want = { EPOLLIN, { .fd = calls.event } }, told[4];
    epoll_ctl(e, EPOLL_CTL_ADD, calls.event, &want);
    want.data.fd = s[0];
    epoll_ctl(e, EPOLL_CTL_ADD, s[0], &want);
#define SAY(...) do { size_t at = strlen(text); snprintf(text + at, sizeof text - at, __VA_ARGS__); } while (0)
#define REST(what, expect, ms) do { \
        const int64_t wall = ns_of(CLOCK_MONOTONIC), cpu = ns_of(CLOCK_THREAD_CPUTIME_ID); \
        const int n = epoll_wait(e, told, 4, ms); \
        const int64_t took = (ns_of(CLOCK_MONOTONIC) - wall) / 1000000, used = (ns_of(CLOCK_THREAD_CPUTIME_ID) - cpu) / 1000000; \
        if (n != (expect) || took < (ms) - 2 || used > (ms) / 4) SAY(" %s: %d events, %lld ms, %lld ms of work;", what, n, (long long)took, (long long)used); \
    } while (0)
    REST("idle", 0, 1000);
    // Two threads that call each other through a sleeping epoll that has a connection.
    pthread_t thread;
    const int64_t begin = ns_of(CLOCK_MONOTONIC);
    pthread_create(&thread, NULL, caller, NULL);
    int calls_seen = 0;
    while (calls_seen < calls.rounds && epoll_wait(e, told, 4, 5000) == 1 && told[0].data.fd == calls.event && read(calls.event, &got, 8) == 8) {
        ++calls_seen;
        got = 1;
        if (write(calls.back, &got, 8) != 8) break;
    }
    pthread_join(thread, NULL);
    const int64_t all = (ns_of(CLOCK_MONOTONIC) - begin) / 1000000;
    if (calls_seen != calls.rounds || all > calls.rounds * 3) SAY(" %d of %d calls in %lld ms;", calls_seen, calls.rounds, (long long)all);
    if (write(s[1], &byte, 1) != 1 || epoll_wait(e, told, 4, 5000) != 1 || told[0].data.fd != s[0] || !(told[0].events & EPOLLIN) || read(s[0], &byte, 1) != 1) SAY(" a byte did not come;");
    // Edge-triggered, for everything: told once that it can be written to, then rest; then told of a byte.
    want.events = EPOLLIN | EPOLLOUT | EPOLLRDHUP | EPOLLET;
    epoll_ctl(e, EPOLL_CTL_MOD, s[0], &want);
    if (epoll_wait(e, told, 4, 1000) != 1 || told[0].events != EPOLLOUT) SAY(" edge: not told that it can be written to;");
    REST("edge, idle", 0, 500);
    if (write(s[1], &byte, 1) != 1 || epoll_wait(e, told, 4, 5000) != 1 || !(told[0].events & EPOLLIN)) SAY(" edge: a byte did not come;");
    REST("edge, unread", 0, 300);
    if (read(s[0], &byte, 1) != 1 || read(s[0], &byte, 1) != -1) SAY(" edge: reading;");
    epoll_wait(e, told, 4, 0);
    if (write(s[1], &byte, 1) != 1 || epoll_wait(e, told, 4, 5000) != 1 || !(told[0].events & EPOLLIN)) SAY(" edge: the next byte did not come;");
    read(s[0], &byte, 1);
    // The peer ended its side, and the app asks for nothing: Windows tells of that all the time.
    want.events = 0;
    epoll_ctl(e, EPOLL_CTL_MOD, s[0], &want);
    shutdown(s[1], SHUT_WR);
    REST("a peer that ended", 0, 500);
    for (int i = 0; i < 2; ++i) close(s[i]);
    close(e); close(calls.event); close(calls.back);
    return text;
}
