// SPDX-License-Identifier: Apache-2.0
// Copyright 2005 The Android Open Source Project
// Copyright 2026 AndroDos contributors
// Derived timeout conversion from AOSP libutils/Timers.cpp. Licensed under the
// Apache License, Version 2.0: https://www.apache.org/licenses/LICENSE-2.0
// Unless required by law or agreed in writing, distributed on an "AS IS" basis,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND. See the License for permissions
// and limitations.
//
// Windows clock domains for original libutils consumers. CPU time is measured
// from the current process/thread; monotonic time is the process-wide
// CLOCK_MONOTONIC (see below).
#include <windows.h>
#include <time.h>
#include <utils/Timers.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <climits>

namespace {
using Clock=VOID (WINAPI*)(PULONGLONG);
Clock clock_api(const char* name) {
    auto base=GetModuleHandleW(L"kernelbase.dll");
    auto fn=base ? reinterpret_cast<Clock>(GetProcAddress(base,name)) : nullptr;
    if(!fn){std::fputs("Required Windows Framework clock API unavailable\n",stderr);std::abort();}
    return fn;
}
uint64_t ticks(FILETIME value) {ULARGE_INTEGER result{};result.LowPart=value.dwLowDateTime;result.HighPart=value.dwHighDateTime;return result.QuadPart;}
}
nsecs_t systemTime(int clock) {
    if(clock==SYSTEM_TIME_REALTIME) {
        FILETIME now{};GetSystemTimePreciseAsFileTime(&now);
        return static_cast<nsecs_t>(ticks(now)-UINT64_C(116444736000000000))*100;
    }
    if(clock==SYSTEM_TIME_MONOTONIC || clock==SYSTEM_TIME_BOOTTIME) {
        // One monotonic clock for the whole process, as on Android: the C
        // runtime's CLOCK_MONOTONIC, which libcore's System.nanoTime and the
        // VM's SystemClock.uptime read too (frame times cross all three:
        // Choreographer, BLAST transactions, HWUI). BOOTTIME adds the time
        // the PC slept, as Windows' interrupt clocks measure it.
        timespec now{};clock_gettime(CLOCK_MONOTONIC,&now);
        const nsecs_t monotonic=static_cast<nsecs_t>(now.tv_sec)*INT64_C(1000000000)+now.tv_nsec;
        if(clock==SYSTEM_TIME_MONOTONIC)return monotonic;
        static const auto unbiased=clock_api("QueryUnbiasedInterruptTimePrecise");
        static const auto interrupt=clock_api("QueryInterruptTimePrecise");
        ULONGLONG with_sleep=0,without_sleep=0;interrupt(&with_sleep);unbiased(&without_sleep);
        return monotonic+(with_sleep>without_sleep ? static_cast<nsecs_t>((with_sleep-without_sleep)*100) : 0);
    }
    if(clock==SYSTEM_TIME_PROCESS || clock==SYSTEM_TIME_THREAD) {
        FILETIME created{},exited{},kernel{},user{};
        const bool okay=clock==SYSTEM_TIME_PROCESS ? GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user)!=FALSE :
            GetThreadTimes(GetCurrentThread(),&created,&exited,&kernel,&user)!=FALSE;
        if(!okay){std::fputs("Cannot read current Framework CPU clock\n",stderr);std::abort();}
        return static_cast<nsecs_t>((ticks(kernel)+ticks(user))*100);
    }
    std::fputs("Invalid Framework clock domain\n",stderr);std::abort();
}
// Same saturating timeout conversion as the original libutils Timers.cpp.
int toMillisecondTimeoutDelay(nsecs_t reference,nsecs_t timeout) {
    if(timeout<=reference)return 0;
    const uint64_t delay=uint64_t(timeout-reference);
    if(delay>uint64_t((INT_MAX-1)*1000000LL))return -1;
    return static_cast<int>((delay+999999LL)/1000000LL);
}
