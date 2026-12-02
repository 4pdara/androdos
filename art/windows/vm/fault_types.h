#pragma once
#include <cstdint>
#include <signal.h>

// AOSP's fault interface retains this record name. Windows delivery fills it
// from EXCEPTION_RECORD. si_code carries the native read/write/execute access
// kind (0/1/8), and windows_exception_code retains the actual Windows exception code.
struct siginfo_t {
    int si_signo;
    int si_code;
    void* si_addr;
    uint32_t windows_exception_code;
};

// Used by the original ART interface. Windows delivery registers access
// violations only, and leaves other exception classes in the Windows chain.
#ifndef SIGBUS
#define SIGBUS 7
#endif
