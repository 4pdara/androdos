// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// sysconf(3) as Android 16's bionic answers it (libc/bionic/sysconf.cpp and
// bits/sysconf.h for the names, posix_limits.h and limits.h for x86_64 at API
// 36 for the constants), for android.system.Os.sysconf (os_bootstrap.cpp) and
// for libraries that run without the original libc.so (app_native.cpp).
// False: EINVAL. A result of -1 is an answer ("not supported" or "no limit").
#pragma once
#include <windows.h>
#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <memory>

namespace adr_sysconf {
// Size, associativity (0: unknown) and line size of the first cache of a level and kind.
inline long long cache(int level,PROCESSOR_CACHE_TYPE kind,int what) {
    DWORD bytes=0;GetLogicalProcessorInformation(nullptr,&bytes);if(!bytes)return 0;
    const size_t count=bytes/sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION);
    std::unique_ptr<SYSTEM_LOGICAL_PROCESSOR_INFORMATION[]> all(new SYSTEM_LOGICAL_PROCESSOR_INFORMATION[count]);
    if(!GetLogicalProcessorInformation(all.get(),&bytes))return 0;
    for(size_t i=0;i<bytes/sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION);++i) {
        const auto& c=all[i].Cache;
        if(all[i].Relationship!=RelationCache || c.Level!=level || (c.Type!=kind && c.Type!=CacheUnified))continue;
        return what==0?static_cast<long long>(c.Size):what==1?(c.Associativity==CACHE_FULLY_ASSOCIATIVE?0:c.Associativity):c.LineSize;
    }
    return 0;
}
inline bool query(int name,long long* out) {
    if(name>=143 && name<=157) {  // LEVEL1_ICACHE_SIZE .. LEVEL4_CACHE_LINESIZE, three for each
        const int row=(name-143)/3;static constexpr int kLevel[]={1,1,2,3,4};
        *out=cache(kLevel[row],row==0?CacheInstruction:row==1?CacheData:CacheUnified,(name-143)%3);return true;
    }
    switch(name) {
    // What bionic asks the kernel; the limits are bionic_runtime.cpp's (do_prlimit).
    case 0:*out=2097152;return true;     // ARG_MAX: a quarter of the 8 MB stack limit
    case 5:*out=16384;return true;       // CHILD_MAX: RLIMIT_NPROC
    case 6:*out=100;return true;         // CLK_TCK: /proc/self/stat counts in these (guest_proc.cpp)
    case 11:*out=32768;return true;      // OPEN_MAX: RLIMIT_NOFILE
    case 39:case 40:*out=4096;return true;  // PAGESIZE, PAGE_SIZE
    case 96:*out=(std::max)(1ul,static_cast<unsigned long>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)));return true;  // NPROCESSORS_CONF
    case 97: {  // NPROCESSORS_ONLN: those this process may run on
        DWORD_PTR process=0,system=0;
        if(!GetProcessAffinityMask(GetCurrentProcess(),&process,&system) || !process) {
            *out=(std::max)(1ul,static_cast<unsigned long>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)));return true;
        }
        *out=__builtin_popcountll(process);return true;
    }
    case 98:case 99: {  // PHYS_PAGES, AVPHYS_PAGES
        MEMORYSTATUSEX m{};m.dwLength=sizeof m;GlobalMemoryStatusEx(&m);
        *out=static_cast<long long>((name==98?m.ullTotalPhys:m.ullAvailPhys)/4096);return true;
    }
    // Constants.
    // bc_base_max bc_scale_max
    case 1: case 3: *out=99; return true;
    // bc_dim_max line_max
    case 2: case 9: *out=2048; return true;
    // bc_string_max
    case 4: *out=1000; return true;
    // coll_weights_max aio_listio_max
    case 7: case 46: *out=2; return true;
    // expr_nest_max delaytimer_max mq_prio_max rtsig_max sigqueue_max timer_max tty_name_max
    case 8: case 49: case 51: case 52: case 55: case 56: case 78: *out=32; return true;
    // ngroups_max
    case 10: *out=65536; return true;
    // pass_max thread_keys_max
    case 12: case 75: *out=128; return true;
    // posix2_c_bind posix2_char_term posix2_version job_control version fsync mapped_files memlock memlock_range
    // memory_protection priority_scheduling realtime_signals semaphores synchronized_io timers threads
    // thread_attr_stackaddr thread_attr_stacksize thread_priority_scheduling thread_safe_functions monotonic_clock
    // advisory_info barriers clock_selection cputime ipv6 raw_sockets reader_writer_locks spawn spin_locks
    // thread_cputime thread_process_shared timeouts
    case 13: case 16: case 22: case 23: case 25: case 58: case 59: case 60: case 61: case 62: case 65: case 66: case
    67: case 69: case 70: case 79: case 80: case 81: case 82: case 85: case 100: case 107: case 108: case 109: case
    110: case 112: case 113: case 114: case 117: case 118: case 122: case 123: case 127: *out=200809; return true;
    // posix2_c_dev posix2_fort_dev posix2_fort_run posix2_localedef posix2_sw_dev posix2_upe xopen_crypt
    // xopen_legacy asynchronous_io message_passing prioritized_io shared_memory_objects thread_threads_max
    // thread_prio_inherit thread_prio_protect posix2_pbs posix2_pbs_accounting posix2_pbs_checkpoint
    // posix2_pbs_locate posix2_pbs_message posix2_pbs_track sporadic_server ss_repl_max thread_robust_prio_inherit
    // thread_robust_prio_protect thread_sporadic_server trace trace_event_filter trace_event_name_max trace_inherit
    // trace_log trace_name_max trace_sys_max trace_user_event_max typed_memory_objects v7_ilp32_off32
    // v7_ilp32_offbig xopen_streams xopen_uucp
    case 14: case 17: case 18: case 19: case 20: case 21: case 29: case 36: case 57: case 63: case 64: case 68: case
    77: case 83: case 84: case 101: case 102: case 103: case 104: case 105: case 106: case 119: case 120: case 124:
    case 125: case 126: case 128: case 129: case 130: case 131: case 132: case 133: case 134: case 135: case 136:
    case 137: case 138: case 141: case 142: *out=-1; return true;
    // saved_ids xopen_enh_i18n xopen_shm xopen_realtime xopen_realtime_threads xopen_unix aio_max regexp shell
    // v7_lp64_off64 v7_lpbig_offbig
    case 24: case 30: case 31: case 34: case 35: case 41: case 47: case 115: case 116: case 139: case 140: *out=1;
    return true;
    // re_dup_max host_name_max
    case 26: case 111: *out=255; return true;
    // stream_max
    case 27: *out=20; return true;
    // tzname_max
    case 28: *out=6; return true;
    // xopen_version
    case 32: *out=700; return true;
    // atexit_max
    case 37: *out=LLONG_MAX; return true;
    // iov_max getgr_r_size_max getpw_r_size_max
    case 38: case 71: case 72: *out=1024; return true;
    // aio_prio_delta_max
    case 48: *out=0; return true;
    // mq_open_max symloop_max
    case 50: case 121: *out=8; return true;
    // sem_nsems_max login_name_max
    case 53: case 73: *out=256; return true;
    // sem_value_max
    case 54: *out=1073741823; return true;
    // thread_destructor_iterations
    case 74: *out=4; return true;
    // thread_stack_min
    case 76: *out=16384; return true;
    // nsig
    case 158: *out=65; return true;
    default:return false;
    }
}
}  // namespace adr_sysconf
