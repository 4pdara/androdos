// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Runs a static AArch64 bionic program on x86-64 Linux: the dynarmic of AndroDosArm.dll
// (scripts/arm64-translator-build.py --linux) for the code, the host kernel for its system calls.
// Only scripts/arm64-instruction-tests.py uses it. Usage: runner PROGRAM [ARGUMENT].
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>
#include <fcntl.h>
#include <linux/futex.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <sys/random.h>
#include <unistd.h>
#include "dynarmic/interface/A64/a64.h"
#include "dynarmic/interface/A64/config.h"
#include "dynarmic/interface/exclusive_monitor.h"
namespace A64 = Dynarmic::A64;
using A64::VAddr;
using A64::Vector;
static Dynarmic::ExclusiveMonitor g_monitor{64};
static std::atomic<int> g_ids{0};
static std::atomic<uint64_t> g_calls{0};
struct Exit {};
struct Cpu final : A64::UserCallbacks {
    uint64_t tpidr = 0;
    int* clear_tid = nullptr;
    bool svc = false, done = false;
    std::unique_ptr<A64::Jit> jit;
    Cpu() {
        A64::UserConfig c;
        c.callbacks = this;
        c.processor_id = g_ids++;
        c.global_monitor = &g_monitor;
        c.tpidr_el0 = &tpidr;
        c.fastmem_pointer = 0;
        c.fastmem_address_space_bits = 56;
        c.silently_mirror_fastmem = true;
        c.fastmem_exclusive_access = true;
        c.enable_cycle_counting = false;
        c.code_cache_size = 64 << 20;
        c.check_halt_on_memory_access = true;
        c.unsafe_optimizations = true;
        c.optimizations |= Dynarmic::OptimizationFlag::Unsafe_IgnoreGlobalMonitor;
        jit = std::make_unique<A64::Jit>(c);
    }
    [[noreturn]] void bad(const char* w, VAddr a) {
        std::fprintf(stderr, "RUNNER %s at %llx pc %llx\n", w, (unsigned long long)a, (unsigned long long)jit->GetPC());
        _exit(99);
    }
    std::optional<uint32_t> MemoryReadCode(VAddr a) override {
        if (a < 65536) return std::nullopt;
        uint32_t v;
        std::memcpy(&v, (void*)a, 4);
        return v;
    }
    // Top-byte-ignore: AArch64 ignores bits 56-63 of a data address. A tagged address is not canonical on
    // x86, so the fast path faults once, dynarmic recompiles that access to come here, and the tag is removed here.
    static VAddr strip(VAddr a) { return (uint64_t)((int64_t)(a << 8) >> 8); }
    std::atomic<uint64_t> tagged{0};
    template <class T>
    T rd(VAddr a) {
        if (strip(a) < 65536) bad("read", a);
        tagged.store(tagged.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        T v;
        std::memcpy(&v, (void*)strip(a), sizeof v);
        return v;
    }
    template <class T>
    void wr(VAddr a, T v) {
        if (strip(a) < 65536) bad("write", a);
        tagged.store(tagged.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        std::memcpy((void*)strip(a), &v, sizeof v);
    }
    template <class T>
    bool cas(VAddr a, T v, T e) {
        return __atomic_compare_exchange_n((T*)strip(a), &e, v, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    }
    uint8_t MemoryRead8(VAddr a) override { return rd<uint8_t>(a); }
    uint16_t MemoryRead16(VAddr a) override { return rd<uint16_t>(a); }
    uint32_t MemoryRead32(VAddr a) override { return rd<uint32_t>(a); }
    uint64_t MemoryRead64(VAddr a) override { return rd<uint64_t>(a); }
    Vector MemoryRead128(VAddr a) override { return rd<Vector>(a); }
    void MemoryWrite8(VAddr a, uint8_t v) override { wr(a, v); }
    void MemoryWrite16(VAddr a, uint16_t v) override { wr(a, v); }
    void MemoryWrite32(VAddr a, uint32_t v) override { wr(a, v); }
    void MemoryWrite64(VAddr a, uint64_t v) override { wr(a, v); }
    void MemoryWrite128(VAddr a, Vector v) override { wr(a, v); }
    bool MemoryWriteExclusive8(VAddr a, uint8_t v, uint8_t e) override { return cas(a, v, e); }
    bool MemoryWriteExclusive16(VAddr a, uint16_t v, uint16_t e) override { return cas(a, v, e); }
    bool MemoryWriteExclusive32(VAddr a, uint32_t v, uint32_t e) override { return cas(a, v, e); }
    bool MemoryWriteExclusive64(VAddr a, uint64_t v, uint64_t e) override { return cas(a, v, e); }
    // Instructions dynarmic has no decoder for arrive here with exact registers: the ARMv8.1 atomics and LDAPR.
    uint64_t xz(int r) { return r == 31 ? 0 : x(r); }
    void setx(int r, uint64_t v) {
        if (r != 31) jit->SetRegister(r, v);
    }
    template <class T>
    bool lse(uint32_t w) {
        using S = std::make_signed_t<T>;
        const int rt = w & 31, rn = w >> 5 & 31, rs = w >> 16 & 31;
        T* p = (T*)strip(rn == 31 ? jit->GetSP() : x(rn));
        if ((w & 0x3f207c00) == 0x08207c00 && (w & 0x00800000)) {
            T e = (T)xz(rs);
            __atomic_compare_exchange_n(p, &e, (T)xz(rt), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
            setx(rs, e);
            return true;
        }  // CAS
        if ((w & 0x3f20fc00) == 0x3820c000 && (w & 0x001f0000) == 0x001f0000 && (w >> 23 & 1)) {
            setx(rt, __atomic_load_n(p, __ATOMIC_ACQUIRE));
            return true;
        }  // LDAPR (opc C)
        if ((w & 0x3f200c00) == 0x38200000) {
            const T b = (T)xz(rs);
            const int op = w >> 12 & 15;
            T o = __atomic_load_n(p, __ATOMIC_RELAXED), n;
            if (op > 8) return false;
            do {
                switch (op) {
                    case 0:
                        n = o + b;
                        break;
                    case 1:
                        n = o & ~b;
                        break;
                    case 2:
                        n = o ^ b;
                        break;
                    case 3:
                        n = o | b;
                        break;
                    case 4:
                        n = (S)o > (S)b ? o : b;
                        break;
                    case 5:
                        n = (S)o < (S)b ? o : b;
                        break;
                    case 6:
                        n = o > b ? o : b;
                        break;
                    case 7:
                        n = o < b ? o : b;
                        break;
                    default:
                        n = b;
                }
            } while (!__atomic_compare_exchange_n(p, &o, n, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST));
            setx(rt, o);
            return true;
        }
        return false;
    }
    bool casp(uint32_t w) {
        if ((w & 0xbfa07c00) != 0x08207c00) return false;
        const int rt = w & 31, rn = w >> 5 & 31, rs = w >> 16 & 31;
        const uint64_t a = strip(rn == 31 ? jit->GetSP() : x(rn));
        if (w >> 30 & 1) {
            __int128 e = (unsigned __int128)xz(rs + 1) << 64 | xz(rs), n = (unsigned __int128)xz(rt + 1) << 64 | xz(rt);
            uint64_t lo = (uint64_t)e, hi = (uint64_t)((unsigned __int128)e >> 64);
            asm volatile("lock cmpxchg16b %2"
                         : "+a"(lo), "+d"(hi), "+m"(*(__int128*)a)
                         : "b"((uint64_t)n), "c"((uint64_t)((unsigned __int128)n >> 64))
                         : "cc", "memory");
            setx(rs, lo);
            setx(rs + 1, hi);
        } else {
            uint64_t e = (uint32_t)xz(rs) | xz(rs + 1) << 32, n = (uint32_t)xz(rt) | xz(rt + 1) << 32;
            __atomic_compare_exchange_n((uint64_t*)a, &e, n, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
            setx(rs, (uint32_t)e);
            setx(rs + 1, e >> 32);
        }
        return true;
    }
    void InterpreterFallback(VAddr pc, size_t n) override {
        for (size_t i = 0; i < n; ++i, pc += 4) {
            const uint32_t w = *(uint32_t*)pc;
            const int z = w >> 30;
            const bool ok = casp(w) || (z == 0   ? lse<uint8_t>(w)
                                        : z == 1 ? lse<uint16_t>(w)
                                        : z == 2 ? lse<uint32_t>(w)
                                                 : lse<uint64_t>(w));
            if (!ok) {
                std::fprintf(stderr, "insn %08x\n", w);
                bad("no translation", pc);
            }
        }
        jit->SetPC(pc);
    }
    void ExceptionRaised(VAddr pc, A64::Exception e) override {
        if (e >= A64::Exception::WaitForInterrupt && e <= A64::Exception::Yield) return;
        std::fprintf(stderr, "insn %08x\n", *(uint32_t*)pc);
        bad("exception", pc);
    }
    void CallSVC(uint32_t) override {
        if (!clone_or_exit())
            syscall_();
        else {
            svc = true;
            jit->HaltExecution(Dynarmic::HaltReason::UserDefined1);
        }
    }
    bool clone_or_exit() {
        auto n = x(8);
        return n == 220 || n == 93 || n == 94;
    }
    void AddTicks(uint64_t) override {}
    uint64_t GetTicksRemaining() override { return 1; }
    uint64_t GetCNTPCT() override { return 0; }
    uint64_t x(int i) { return jit->GetRegister(i); }
    static int oflags(int f) {
        int r = f & ~(040000 | 0100000 | 0200000 | 0400000);
        if (f & 040000) r |= O_DIRECTORY;
        if (f & 0100000) r |= O_NOFOLLOW;
        if (f & 0200000) r |= O_DIRECT;
        return r;
    }  // arm64's differ
    void syscall_() {
        ++g_calls;
        const uint64_t n = x(8), a = x(0), b = x(1), c = x(2), d = x(3), e = x(4), f = x(5);
        long r = -ENOSYS;
        static const std::map<uint64_t, long> same = {{17, SYS_getcwd},
                                                      {23, SYS_dup},
                                                      {25, SYS_fcntl},
                                                      {29, SYS_ioctl},
                                                      {57, SYS_close},
                                                      {62, SYS_lseek},
                                                      {63, SYS_read},
                                                      {64, SYS_write},
                                                      {66, SYS_writev},
                                                      {78, SYS_readlinkat},
                                                      {48, SYS_faccessat},
                                                      {98, SYS_futex},
                                                      {101, SYS_nanosleep},
                                                      {113, SYS_clock_gettime},
                                                      {115, SYS_clock_nanosleep},
                                                      {124, SYS_sched_yield},
                                                      {131, SYS_tgkill},
                                                      {160, SYS_uname},
                                                      {167, SYS_prctl},
                                                      {172, SYS_getpid},
                                                      {173, SYS_getppid},
                                                      {174, SYS_getuid},
                                                      {175, SYS_geteuid},
                                                      {176, SYS_getgid},
                                                      {177, SYS_getegid},
                                                      {178, SYS_gettid},
                                                      {179, SYS_sysinfo},
                                                      {215, SYS_munmap},
                                                      {216, SYS_mremap},
                                                      {233, SYS_madvise},
                                                      {261, SYS_prlimit64},
                                                      {278, SYS_getrandom},
                                                      {123, SYS_sched_getaffinity}};
        auto it = same.find(n);
        if (n == 167 && (b == 0x53564d41 || a == 0x53564d41))
            r = 0;  // PR_SET_VMA
        else if (it != same.end()) {
            r = syscall(it->second, a, b, c, d, e, f);
            if (r == -1) r = -errno;
            if (n == 160 && !r) std::strcpy(((utsname*)a)->machine, "aarch64");
        } else
            switch (n) {
                case 222: {
                    void* p = mmap((void*)a, b, (int)c & ~PROT_EXEC, (int)d, (int)e, (off_t)f);
                    r = p == MAP_FAILED ? -errno : (long)p;
                    break;
                }
                case 226:
                    r = mprotect((void*)a, b, (int)c & 3) ? -errno : 0;
                    break;
                case 56:
                    r = openat((int)a, (char*)b, oflags((int)c), (mode_t)d);
                    if (r < 0) r = -errno;
                    break;
                case 96:
                    clear_tid = (int*)a;
                    r = gettid();
                    break;
                case 99:
                case 132:
                case 134:
                case 135:
                case 119:
                case 120:
                    r = 0;
                    break;
                case 79:
                case 80: {
                    struct stat s;
                    int q = n == 79 ? fstatat((int)a, (char*)b, &s, (int)d) : fstat((int)a, &s);
                    if (q) {
                        r = -errno;
                        break;
                    }
                    struct G {
                        uint64_t dev, ino;
                        uint32_t mode, nlink, uid, gid;
                        uint64_t rdev, pad;
                        int64_t size;
                        int32_t blksize, pad2;
                        int64_t blocks, at, atn, mt, mtn, ct, ctn;
                        uint32_t u[2];
                    };
                    static_assert(sizeof(G) == 128);
                    G* g = (G*)(n == 79 ? c : b);
                    *g = G{s.st_dev,
                           s.st_ino,
                           s.st_mode,
                           (uint32_t)s.st_nlink,
                           s.st_uid,
                           s.st_gid,
                           s.st_rdev,
                           0,
                           s.st_size,
                           (int32_t)s.st_blksize,
                           0,
                           s.st_blocks,
                           s.st_atim.tv_sec,
                           s.st_atim.tv_nsec,
                           s.st_mtim.tv_sec,
                           s.st_mtim.tv_nsec,
                           s.st_ctim.tv_sec,
                           s.st_ctim.tv_nsec,
                           {0, 0}};
                    r = 0;
                    break;
                }
                default: {
                    static std::mutex m;
                    static std::set<uint64_t> seen;
                    std::lock_guard<std::mutex> l(m);
                    if (seen.insert(n).second)
                        std::fprintf(stderr, "RUNNER system call %llu: ENOSYS\n", (unsigned long long)n);
                }
            }
        jit->SetRegister(0, (uint64_t)r);
    }
    void loop() {
        while (!done) {
            jit->Run();
            jit->ClearHalt(Dynarmic::HaltReason::UserDefined1);
            if (!svc) continue;
            svc = false;
            ++g_calls;
            const uint64_t n = x(8);
            if (n == 94) {
                std::fflush(stdout);
                std::fprintf(stderr, "RUNNER exit %d after %llu system calls, %d threads, %llu tagged accesses\n",
                             (int)x(0), (unsigned long long)g_calls.load(), g_ids.load(),
                             (unsigned long long)tagged.load());
                _exit((int)x(0));
            }
            if (n == 93) {
                done = true;
                if (clear_tid) {
                    __atomic_store_n(clear_tid, 0, __ATOMIC_SEQ_CST);
                    syscall(SYS_futex, clear_tid, FUTEX_WAKE, 1, 0, 0, 0);
                }
                break;
            }
            if (n == 220) {  // arm64 order: flags, stack, parent tid, tls, child tid
                std::atomic<int> tid{0};
                const uint64_t flags = x(0), stack = x(1), ptid = x(2), tls = x(3), ctid = x(4);
                auto regs = jit->GetRegisters();
                const uint64_t pc = jit->GetPC();
                std::thread([&, regs, flags, stack, tls, ctid, ptid, pc]() mutable {
                    auto cpu = std::make_unique<Cpu>();
                    const int t = gettid();
                    cpu->jit->SetRegisters(regs);
                    cpu->jit->SetRegister(0, 0);
                    cpu->jit->SetSP(stack);
                    cpu->jit->SetPC(pc);
                    if (flags & 0x80000) cpu->tpidr = tls;
                    if (flags & 0x200000) cpu->clear_tid = (int*)ctid;
                    if (flags & 0x100000) *(int*)ptid = t;
                    if (flags & 0x1000000) *(int*)ctid = t;
                    tid = t;
                    tid.notify_one();
                    cpu->loop();
                }).detach();
                tid.wait(0);
                jit->SetRegister(0, (uint64_t)tid.load());
            }
        }
    }
};
struct Eh {
    uint8_t id[16];
    uint16_t type, machine;
    uint32_t v;
    uint64_t entry, phoff, shoff;
    uint32_t flags;
    uint16_t eh, phe, phn, she, shn, shs;
};
struct Ph {
    uint32_t type, flags;
    uint64_t off, va, pa, fsz, msz, al;
};
int main(int argc, char** argv) {
    if (argc < 2 || argc > 3) return 2;
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<char> b((std::istreambuf_iterator<char>(f)), {});
    if (b.size() < 64) return 2;
    auto* e = (Eh*)b.data();
    auto* ph = (Ph*)(b.data() + e->phoff);
    uint64_t lo = ~(uint64_t)0, hi = 0, phdr = 0;
    for (int k = 0; k < e->phn; ++k) {
        if (ph[k].type == 1) {
            lo = std::min(lo, ph[k].va & ~(uint64_t)4095);
            hi = std::max(hi, (ph[k].va + ph[k].msz + 4095) & ~(uint64_t)4095);
        }
        if (ph[k].type == 6) phdr = ph[k].va;
    }
    if (mmap((void*)lo, hi - lo, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) !=
        (void*)lo) {
        perror("mmap image");
        return 1;
    }
    for (int k = 0; k < e->phn; ++k)
        if (ph[k].type == 1) std::memcpy((void*)ph[k].va, b.data() + ph[k].off, ph[k].fsz);
    const size_t sz = 8 << 20;
    auto* st = (uint8_t*)mmap(nullptr, sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    auto* top = st + sz - 4096;
    std::strcpy((char*)top, argv[1]);
    std::strcpy((char*)top + 512, "PATH=/");
    if (getrandom(top + 1024, 16, 0) != 16) return 2;
    std::vector<uint64_t> v = {(uint64_t)argc - 1, (uint64_t)top};
    if (argc > 2) v.push_back((uint64_t)argv[2]);
    // clang-format off
    v.insert(v.end(), {0, (uint64_t)top + 512, 0,  // the environment, then the auxiliary vector
                       3, phdr, 4, 56, 5, e->phn, 6, 4096, 9, e->entry,
                       11, getuid(), 12, getuid(), 13, getgid(), 14, getgid(),
                       16, 0xfb, 17, 100, 23, 0, 25, (uint64_t)top + 1024, 31, (uint64_t)top, 0, 0});
    // clang-format on
    auto* sp = (uint64_t*)(top - 1024 - v.size() * 8);
    sp = (uint64_t*)((uint64_t)sp & ~15ull);
    std::memcpy(sp, v.data(), v.size() * 8);
    auto cpu = std::make_unique<Cpu>();
    cpu->jit->SetSP((uint64_t)sp);
    cpu->jit->SetPC(e->entry);
    cpu->loop();
    std::this_thread::sleep_for(std::chrono::hours(1));
}
