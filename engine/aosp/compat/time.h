#pragma once
#include <sys/types.h>
#include <sys/time.h>
#include <bits/timespec.h>
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
extern "C" int clock_gettime(clockid_t, timespec*);
