// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// See translator.h. dynarmic (0BSD) translates; this file gives it memory, exact faults, the
// instructions it leaves to an interpreter, and a pool of translators ("CPUs").
#include "translator.h"

#include <windows.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <type_traits>

#include "dynarmic/backend/exception_handler_windows.h"
#include "a32_extra.hpp"
#include "dynarmic/interface/A32/a32.h"
#include "dynarmic/interface/A32/config.h"
#include "dynarmic/interface/A32/coprocessor.h"
#include "dynarmic/interface/A64/a64.h"
#include "dynarmic/interface/A64/config.h"
#include "dynarmic/interface/exclusive_monitor.h"

namespace {
namespace A64 = Dynarmic::A64;
namespace A32 = Dynarmic::A32;
using A64::VAddr;
using A64::Vector;
using Dynarmic::HaltReason;

constexpr size_t kMaxCpus = 256;
constexpr uint32_t kHostCallSvc = 0xfffe;
constexpr uint32_t encode_svc(uint32_t number) { return 0xd4000001u | (number << 5); }

AndroDosArmConfig g_config;
std::atomic<uint64_t> g_runs{0};
template <class State> Dynarmic::ExclusiveMonitor& monitor() {  // one for each kind of CPU, whose ids both start at 0
    static Dynarmic::ExclusiveMonitor instance{kMaxCpus};
    return instance;
}

void log(const char* format, uint64_t a = 0, uint64_t b = 0) {
    char line[256];
    std::snprintf(line, sizeof line, format, static_cast<unsigned long long>(a), static_cast<unsigned long long>(b));
    if (g_config.log) g_config.log(line);
}

// AArch64 ignores the top byte of a data address (Android's tagged heap pointers).
uint64_t untag(uint64_t address) { return static_cast<uint64_t>(static_cast<int64_t>(address << 8) >> 8); }

// Whether [address, address+size) can be accessed now. The fast path already failed there, so this
// runs for true faults and for accesses that another thread or a guard page made possible since.
bool accessible(uint64_t address, size_t size, bool write) {
    uint64_t at = address;
    const uint64_t end = address + size;
    if (end < address) return false;
    while (at < end) {
        MEMORY_BASIC_INFORMATION m{};
        if (!VirtualQuery(reinterpret_cast<const void*>(at), &m, sizeof m)) return false;
        const DWORD p = m.Protect & 0xff;
        const bool writable = p == PAGE_READWRITE || p == PAGE_WRITECOPY || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
        const bool readable = writable || p == PAGE_READONLY || p == PAGE_EXECUTE_READ;
        if (m.State != MEM_COMMIT || (m.Protect & PAGE_GUARD) || !(write ? writable : readable)) return false;
        at = reinterpret_cast<uint64_t>(m.BaseAddress) + m.RegionSize;
    }
    return true;
}

// What the two kinds of CPU share: why a run stops, and memory. Only after the fast path faulted does an
// access come here.
template <class JitType, class StateType> class Machine {
public:
    using State = StateType;
    std::unique_ptr<JitType> jit;
    std::atomic<bool> busy{false};
    std::atomic<State*> owner{nullptr};  // whose code it runs now

protected:
    AndroDosArmStop stop{};
    uint64_t next_code = 1;
    int code_kind = ADR_ARM_CODE_NONE;

    void execute(State& s) {
        stop = {};
        owner.store(&s, std::memory_order_seq_cst);  // before the flag is read: see api_interrupt
        for (;;) {
            if (__atomic_exchange_n(&s.interrupt, 0, __ATOMIC_SEQ_CST)) {
                stop.kind = ADR_ARM_STOP_INTERRUPT;
                break;
            }
            jit->Run();
            jit->ClearHalt(HaltReason::UserDefined1);
            jit->ClearHalt(HaltReason::UserDefined2);
            jit->ClearHalt(HaltReason::MemoryAbort);
            if (stop.kind) break;
        }
    }
    int kind_of_code(uint64_t address) {  // of the word there; asked again at each page and jump
        if (address != next_code || (address & 0xfff) == 0) code_kind = g_config.classify(address);
        next_code = address + 4;
        return code_kind;
    }
    void halt(uint32_t kind, uint64_t address) {
        if (!stop.kind) {
            stop.kind = kind;
            stop.address = address;
        }
        jit->HaltExecution(HaltReason::UserDefined1);
    }
    bool usable(uint64_t address, size_t size, bool write) {
        const uint64_t at = untag(address);
        if (accessible(at, size, write)) return true;
        if (!stop.kind) {
            stop.kind = ADR_ARM_STOP_FAULT;
            stop.address = at;
            stop.write = write ? 1 : 0;
        }
        jit->HaltExecution(HaltReason::MemoryAbort);
        return false;
    }
    template <class T> T read(uint64_t address) {
        T value{};
        if (usable(address, sizeof value, false)) std::memcpy(&value, reinterpret_cast<const void*>(untag(address)), sizeof value);
        return value;
    }
    template <class T> void write(uint64_t address, T value) {
        if (usable(address, sizeof value, true)) std::memcpy(reinterpret_cast<void*>(untag(address)), &value, sizeof value);
    }
    template <class T> bool swap(uint64_t address, T value, T expected) {
        if (!usable(address, sizeof value, true)) return false;
        return __atomic_compare_exchange_n(reinterpret_cast<T*>(untag(address)), &expected, value, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    }
};

class Cpu final : public A64::UserCallbacks, public Machine<A64::Jit, AndroDosArmState> {
public:
    explicit Cpu(size_t id) {
        A64::UserConfig c;
        c.callbacks = this;
        c.processor_id = id;
        c.global_monitor = &monitor<AndroDosArmState>();
        c.tpidr_el0 = &tpidr;
        c.tpidrro_el0 = &tpidrro;
        c.cntfrq_el0 = static_cast<uint32_t>(frequency());
        // Guest addresses are host addresses; the mask of 56 bits drops the tag byte.
        c.fastmem_pointer = 0;
        c.fastmem_address_space_bits = 56;
        c.silently_mirror_fastmem = true;
        c.recompile_on_fastmem_failure = false;
        c.fastmem_exclusive_access = true;
        c.recompile_on_exclusive_fastmem_failure = false;
        // Exclusive stores are a compare-and-swap with the value the exclusive load saw, without
        // one lock over all memory (as QEMU's user mode).
        c.unsafe_optimizations = true;
        c.optimizations |= Dynarmic::OptimizationFlag::Unsafe_IgnoreGlobalMonitor;
        // Every register is exact at a fault: signal handlers and crash reports need it.
        c.check_halt_on_memory_access = true;
        c.enable_cycle_counting = false;
        c.wall_clock_cntpct = true;
        c.code_cache_size = g_config.code_cache_size;
        jit = std::make_unique<A64::Jit>(c);
    }

    void run(AndroDosArmState& s, AndroDosArmStop& out) {
        load(s);
        execute(s);
        if (stop.kind == ADR_ARM_STOP_SVC && host_branch) {
            stop.kind = ADR_ARM_STOP_HOST_CALL;
            stop.address = jit->GetPC() - 4;
            jit->SetPC(stop.address);
        }
        if (stop.kind == ADR_ARM_STOP_ILLEGAL || stop.kind == ADR_ARM_STOP_BREAKPOINT || stop.execute) jit->SetPC(stop.address);
        owner.store(nullptr, std::memory_order_seq_cst);
        save(s);
        out = stop;
    }

    // ---- memory: only after the fast path faulted
    std::optional<uint32_t> MemoryReadCode(VAddr address) override {
        const int kind = kind_of_code(address);
        if (kind == ADR_ARM_CODE_HOST) return encode_svc(kHostCallSvc);
        if (kind != ADR_ARM_CODE_GUEST) return std::nullopt;
        uint32_t word;
        std::memcpy(&word, reinterpret_cast<const void*>(address), sizeof word);
        return word;
    }
    uint8_t MemoryRead8(VAddr a) override { return read<uint8_t>(a); }
    uint16_t MemoryRead16(VAddr a) override { return read<uint16_t>(a); }
    uint32_t MemoryRead32(VAddr a) override { return read<uint32_t>(a); }
    uint64_t MemoryRead64(VAddr a) override { return read<uint64_t>(a); }
    Vector MemoryRead128(VAddr a) override { return read<Vector>(a); }
    void MemoryWrite8(VAddr a, uint8_t v) override { write(a, v); }
    void MemoryWrite16(VAddr a, uint16_t v) override { write(a, v); }
    void MemoryWrite32(VAddr a, uint32_t v) override { write(a, v); }
    void MemoryWrite64(VAddr a, uint64_t v) override { write(a, v); }
    void MemoryWrite128(VAddr a, Vector v) override { write(a, v); }
    bool MemoryWriteExclusive8(VAddr a, uint8_t v, uint8_t e) override { return swap(a, v, e); }
    bool MemoryWriteExclusive16(VAddr a, uint16_t v, uint16_t e) override { return swap(a, v, e); }
    bool MemoryWriteExclusive32(VAddr a, uint32_t v, uint32_t e) override { return swap(a, v, e); }
    bool MemoryWriteExclusive64(VAddr a, uint64_t v, uint64_t e) override { return swap(a, v, e); }
    bool MemoryWriteExclusive128(VAddr a, Vector v, Vector e) override {
        if (!usable(a, 16, true)) return false;
        return swap16(untag(a), v, e);
    }

    // ---- what stops a run
    void CallSVC(uint32_t number) override {
        host_branch = at_host_function(number);
        halt(ADR_ARM_STOP_SVC, 0);
        stop.number = number;
    }
    void ExceptionRaised(VAddr pc, A64::Exception exception) override {
        switch (exception) {
        case A64::Exception::WaitForInterrupt: case A64::Exception::WaitForEvent: case A64::Exception::SendEvent:
        case A64::Exception::SendEventLocal: case A64::Exception::Yield:
            return;  // hints
        case A64::Exception::Breakpoint:
            halt(ADR_ARM_STOP_BREAKPOINT, pc);
            return;
        case A64::Exception::NoExecuteFault:
            halt(ADR_ARM_STOP_FAULT, pc);
            stop.execute = 1;
            return;
        default:
            halt(ADR_ARM_STOP_ILLEGAL, pc);
        }
    }
    void InstructionCacheOperationRaised(A64::InstructionCacheOperation op, VAddr address) override;
    void AddTicks(uint64_t) override {}
    uint64_t GetTicksRemaining() override { return 1; }
    uint64_t GetCNTPCT() override {
        LARGE_INTEGER c;
        QueryPerformanceCounter(&c);
        return static_cast<uint64_t>(c.QuadPart);
    }
    static uint64_t frequency() {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return static_cast<uint64_t>(f.QuadPart);
    }

    // Instructions dynarmic decodes but does not translate, or has no decoder for: ARMv8.1's
    // atomics (LSE), LDAPR. Not announced in AT_HWCAP, but some code uses them without asking.
    void InterpreterFallback(VAddr pc, size_t count) override {
        for (size_t i = 0; i < count; ++i, pc += 4) {
            uint32_t word;
            std::memcpy(&word, reinterpret_cast<const void*>(pc), sizeof word);
            const uint32_t size = word >> 30;
            const bool done = pair_swap(word) || (size == 0 ? atomic<uint8_t>(word) : size == 1 ? atomic<uint16_t>(word) :
                                                  size == 2 ? atomic<uint32_t>(word) : atomic<uint64_t>(word));
            if (stop.kind) { jit->SetPC(pc); return; }  // the access faulted
            if (!done) {
                log("ANDRODOS_ARM instruction %08llx at 0x%llx is not implemented", word, pc);
                halt(ADR_ARM_STOP_ILLEGAL, pc);
                return;
            }
        }
        jit->SetPC(pc);
    }

private:
    uint64_t tpidr = 0, tpidrro = 0;
    bool host_branch = false;

    void load(const AndroDosArmState& s) {
        std::array<uint64_t, 31> x;
        std::memcpy(x.data(), s.x, sizeof x);
        std::array<Vector, 32> v;
        std::memcpy(v.data(), s.v, sizeof v);
        jit->SetRegisters(x);
        jit->SetVectors(v);
        jit->SetSP(s.sp);
        jit->SetPC(s.pc);
        jit->SetFpcr(s.fpcr);
        jit->SetFpsr(s.fpsr);
        jit->SetPstate(s.pstate);
        jit->ClearExclusiveState();
        tpidr = s.tpidr;
    }
    void save(AndroDosArmState& s) const {
        const std::array<uint64_t, 31> x = jit->GetRegisters();
        std::memcpy(s.x, x.data(), sizeof x);
        const std::array<Vector, 32> v = jit->GetVectors();
        std::memcpy(s.v, v.data(), sizeof v);
        s.sp = jit->GetSP();
        s.pc = jit->GetPC();
        s.fpcr = jit->GetFpcr();
        s.fpsr = jit->GetFpsr();
        s.pstate = jit->GetPstate();
        s.tpidr = tpidr;
    }
    // An SVC of the guest's own with the reserved number is still an SVC: only a branch to a host
    // function reaches this one, through MemoryReadCode's substitute for the bytes that lie there.
    bool at_host_function(uint32_t number) const {
        if (number != kHostCallSvc) return false;
        uint32_t word;
        std::memcpy(&word, reinterpret_cast<const void*>(jit->GetPC() - 4), sizeof word);
        return word != encode_svc(kHostCallSvc);
    }
    static bool swap16(uint64_t address, Vector value, Vector& expected) {
        bool equal;
        __asm__ volatile("lock cmpxchg16b %1\n\tsete %0" : "=q"(equal), "+m"(*reinterpret_cast<__int128*>(address)), "+a"(expected[0]), "+d"(expected[1])
                         : "b"(value[0]), "c"(value[1]) : "cc", "memory");
        return equal;
    }
    uint64_t get(uint32_t r) const { return r == 31 ? 0 : jit->GetRegister(r); }
    void set(uint32_t r, uint64_t v) { if (r != 31) jit->SetRegister(r, v); }
    uint64_t base(uint32_t word) const { const uint32_t n = word >> 5 & 31; return n == 31 ? jit->GetSP() : jit->GetRegister(n); }
    template <class T> bool atomic(uint32_t word) {
        using S = std::make_signed_t<T>;
        const uint32_t t = word & 31, s = word >> 16 & 31;
        const uint64_t address = base(word);
        T* const p = reinterpret_cast<T*>(untag(address));
        if ((word & 0x3fa07c00) == 0x08a07c00) {  // CAS, CASA, CASL, CASAL
            if (!usable(address, sizeof(T), true)) return true;
            T expected = static_cast<T>(get(s));
            __atomic_compare_exchange_n(p, &expected, static_cast<T>(get(t)), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
            set(s, expected);
            return true;
        }
        if ((word & 0x3ffffc00) == 0x38bfc000) {  // LDAPR
            if (!usable(address, sizeof(T), false)) return true;
            set(t, __atomic_load_n(p, __ATOMIC_ACQUIRE));
            return true;
        }
        if ((word & 0x3f200c00) == 0x38200000) {  // LDADD, LDCLR, LDEOR, LDSET, LDSMAX, LDSMIN, LDUMAX, LDUMIN, SWP
            const uint32_t op = word >> 12 & 15;
            if (op > 8) return false;
            if (!usable(address, sizeof(T), true)) return true;
            const T b = static_cast<T>(get(s));
            T old = __atomic_load_n(p, __ATOMIC_RELAXED), next;
            do {
                switch (op) {
                case 0: next = static_cast<T>(old + b); break;
                case 1: next = static_cast<T>(old & ~b); break;
                case 2: next = static_cast<T>(old ^ b); break;
                case 3: next = static_cast<T>(old | b); break;
                case 4: next = static_cast<S>(old) > static_cast<S>(b) ? old : b; break;
                case 5: next = static_cast<S>(old) < static_cast<S>(b) ? old : b; break;
                case 6: next = old > b ? old : b; break;
                case 7: next = old < b ? old : b; break;
                default: next = b; break;
                }
            } while (!__atomic_compare_exchange_n(p, &old, next, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST));
            set(t, old);
            return true;
        }
        return false;
    }
    bool pair_swap(uint32_t word) {  // CASP, CASPA, CASPL, CASPAL
        if ((word & 0xbfa07c00) != 0x08207c00) return false;
        const uint32_t t = word & 31, s = word >> 16 & 31;
        const uint64_t address = base(word);
        if (word >> 30 & 1) {
            if (!usable(address, 16, true)) return true;
            Vector expected{get(s), get(s + 1)};
            swap16(untag(address), Vector{get(t), get(t + 1)}, expected);
            set(s, expected[0]);
            set(s + 1, expected[1]);
        } else {
            if (!usable(address, 8, true)) return true;
            uint64_t expected = static_cast<uint32_t>(get(s)) | get(s + 1) << 32;
            const uint64_t next = static_cast<uint32_t>(get(t)) | get(t + 1) << 32;
            __atomic_compare_exchange_n(reinterpret_cast<uint64_t*>(untag(address)), &expected, next, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
            set(s, static_cast<uint32_t>(expected));
            set(s + 1, expected >> 32);
        }
        return true;
    }
};

// ------------------------------------------------------------------ 32-bit guest code (armeabi-v7a)
// CP15 as a program sees it: the thread pointer, the old barriers, the counter.
class SystemRegisters final : public A32::Coprocessor {
public:
    uint32_t tpidrurw = 0, tpidruro = 0, frequency = 0, nothing = 0;
    std::optional<Callback> CompileInternalOperation(bool, unsigned, A32::CoprocReg, A32::CoprocReg, A32::CoprocReg, unsigned) override { return std::nullopt; }
    CallbackOrAccessOneWord CompileSendOneWord(bool two, unsigned opc1, A32::CoprocReg n, A32::CoprocReg m, unsigned opc2) override {
        if (two || opc1) return std::monostate{};
        if (n == A32::CoprocReg::C13 && m == A32::CoprocReg::C0 && opc2 == 2) return &tpidrurw;
        if (n == A32::CoprocReg::C7 && ((m == A32::CoprocReg::C10 && (opc2 == 4 || opc2 == 5)) || (m == A32::CoprocReg::C5 && opc2 == 4)))
            return Callback{[](void*, uint32_t, uint32_t) -> uint64_t { __atomic_thread_fence(__ATOMIC_SEQ_CST); return 0; }, nullptr};
        return std::monostate{};
    }
    CallbackOrAccessTwoWords CompileSendTwoWords(bool, unsigned, A32::CoprocReg) override { return std::monostate{}; }
    CallbackOrAccessOneWord CompileGetOneWord(bool two, unsigned opc1, A32::CoprocReg n, A32::CoprocReg m, unsigned opc2) override {
        if (two || opc1) return std::monostate{};
        if (n == A32::CoprocReg::C13 && m == A32::CoprocReg::C0 && opc2 == 2) return &tpidrurw;
        if (n == A32::CoprocReg::C13 && m == A32::CoprocReg::C0 && opc2 == 3) return &tpidruro;
        if (n == A32::CoprocReg::C14 && m == A32::CoprocReg::C0 && opc2 == 0) return &frequency;
        return std::monostate{};
    }
    CallbackOrAccessTwoWords CompileGetTwoWords(bool two, unsigned opc, A32::CoprocReg m) override {
        if (two || opc != 1 || m != A32::CoprocReg::C14) return std::monostate{};
        return Callback{[](void*, uint32_t, uint32_t) -> uint64_t {  // CNTVCT
                            LARGE_INTEGER c;
                            QueryPerformanceCounter(&c);
                            return static_cast<uint64_t>(c.QuadPart);
                        }, nullptr};
    }
    std::optional<Callback> CompileLoadWords(bool, bool, A32::CoprocReg, std::optional<uint8_t>) override { return std::nullopt; }
    std::optional<Callback> CompileStoreWords(bool, bool, A32::CoprocReg, std::optional<uint8_t>) override { return std::nullopt; }
};

class Cpu32 final : public A32::UserCallbacks, public Machine<A32::Jit, AndroDosArm32State> {
public:
    explicit Cpu32(size_t id) : system(std::make_shared<SystemRegisters>()) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        system->frequency = static_cast<uint32_t>(f.QuadPart);
        A32::UserConfig c;
        c.callbacks = this;
        c.processor_id = id;
        c.global_monitor = &monitor<AndroDosArm32State>();
        c.arch_version = A32::ArchVersion::v8;
        c.coprocessors[15] = system;
        c.fastmem_pointer = 0;  // guest addresses are host addresses, all below 4 GB
        c.recompile_on_fastmem_failure = false;
        c.fastmem_exclusive_access = true;
        c.recompile_on_exclusive_fastmem_failure = false;
        c.unsafe_optimizations = true;
        c.optimizations |= Dynarmic::OptimizationFlag::Unsafe_IgnoreGlobalMonitor;
        c.define_unpredictable_behaviour = true;
        c.check_halt_on_memory_access = true;
        c.enable_cycle_counting = false;
        c.wall_clock_cntpct = true;
        c.always_little_endian = true;
        c.code_cache_size = g_config.code_cache_size;
        jit = std::make_unique<A32::Jit>(c);
    }

    void run(AndroDosArm32State& s, AndroDosArmStop& out) {
        std::memcpy(jit->Regs().data(), s.r, sizeof s.r);
        std::memcpy(jit->ExtRegs().data(), s.d, sizeof s.d);
        jit->SetCpsr(s.cpsr);
        jit->SetFpscr(s.fpscr);
        jit->ClearExclusiveState();
        system->tpidruro = s.tpidruro;
        system->tpidrurw = s.tpidrurw;
        execute(s);
        if (stop.kind == ADR_ARM_STOP_HOST_CALL || stop.kind == ADR_ARM_STOP_ILLEGAL || stop.kind == ADR_ARM_STOP_BREAKPOINT || stop.execute)
            jit->Regs()[15] = static_cast<uint32_t>(stop.address);
        owner.store(nullptr, std::memory_order_seq_cst);
        std::memcpy(s.r, jit->Regs().data(), sizeof s.r);
        std::memcpy(s.d, jit->ExtRegs().data(), sizeof s.d);
        s.cpsr = jit->Cpsr();
        s.fpscr = jit->Fpscr();
        s.tpidrurw = system->tpidrurw;
        out = stop;
    }

    std::optional<uint32_t> MemoryReadCode(A32::VAddr address) override {
        const int kind = kind_of_code(address);
        if (kind == ADR_ARM_CODE_HOST) return 0xef000000u;  // a word of the table of host functions; always ARM code
        if (kind != ADR_ARM_CODE_GUEST) return std::nullopt;
        uint32_t word;
        std::memcpy(&word, reinterpret_cast<const void*>(uintptr_t{address}), sizeof word);
        return word;
    }
    uint8_t MemoryRead8(A32::VAddr a) override { return read<uint8_t>(a); }
    uint16_t MemoryRead16(A32::VAddr a) override { return read<uint16_t>(a); }
    uint32_t MemoryRead32(A32::VAddr a) override { return read<uint32_t>(a); }
    uint64_t MemoryRead64(A32::VAddr a) override { return read<uint64_t>(a); }
    void MemoryWrite8(A32::VAddr a, uint8_t v) override { write(a, v); }
    void MemoryWrite16(A32::VAddr a, uint16_t v) override { write(a, v); }
    void MemoryWrite32(A32::VAddr a, uint32_t v) override { write(a, v); }
    void MemoryWrite64(A32::VAddr a, uint64_t v) override { write(a, v); }
    bool MemoryWriteExclusive8(A32::VAddr a, uint8_t v, uint8_t e) override { return swap(a, v, e); }
    bool MemoryWriteExclusive16(A32::VAddr a, uint16_t v, uint16_t e) override { return swap(a, v, e); }
    bool MemoryWriteExclusive32(A32::VAddr a, uint32_t v, uint32_t e) override { return swap(a, v, e); }
    bool MemoryWriteExclusive64(A32::VAddr a, uint64_t v, uint64_t e) override { return swap(a, v, e); }

    void CallSVC(uint32_t number) override {
        // A word of the table of host functions is no guest code, so nothing there can be an SVC of the guest's own.
        const uint32_t at = jit->Regs()[15] - 4;
        if (!(jit->Cpsr() & 0x20) && g_config.classify(at) == ADR_ARM_CODE_HOST) {
            halt(ADR_ARM_STOP_HOST_CALL, at);
            return;
        }
        halt(ADR_ARM_STOP_SVC, 0);
        stop.number = number;
    }
    void ExceptionRaised(A32::VAddr pc, A32::Exception exception) override {
        switch (exception) {
        case A32::Exception::SendEvent: case A32::Exception::SendEventLocal: case A32::Exception::WaitForInterrupt: case A32::Exception::WaitForEvent:
        case A32::Exception::Yield: case A32::Exception::PreloadData: case A32::Exception::PreloadDataWithIntentToWrite: case A32::Exception::PreloadInstruction:
            return;  // hints
        case A32::Exception::Breakpoint:
            halt(ADR_ARM_STOP_BREAKPOINT, pc);
            return;
        case A32::Exception::NoExecuteFault:
            halt(ADR_ARM_STOP_FAULT, pc);
            stop.execute = 1;
            return;
        default:
            if (!extra(pc)) halt(ADR_ARM_STOP_ILLEGAL, pc);
        }
    }
    // Only privileged instructions, SETEND and their like.
    void InterpreterFallback(A32::VAddr pc, size_t) override {
        log("ANDRODOS_ARM 32-bit instruction at 0x%llx is not implemented", pc);
        halt(ADR_ARM_STOP_ILLEGAL, pc);
    }
    void AddTicks(uint64_t) override {}
    uint64_t GetTicksRemaining() override { return 1; }

private:
    std::shared_ptr<SystemRegisters> system;

    bool extra(uint32_t pc) {
        uint32_t word;
        std::memcpy(&word, reinterpret_cast<const void*>(uintptr_t{pc}), sizeof word);
        const bool thumb = jit->Cpsr() & 0x20;
        if (thumb) word = word << 16 | word >> 16;
        uint64_t d[32];
        std::memcpy(d, jit->ExtRegs().data(), sizeof d);
        uint32_t fpscr = jit->Fpscr();
        if (!androdos_a32::extra(word, thumb, d, fpscr)) return false;
        std::memcpy(jit->ExtRegs().data(), d, sizeof d);
        jit->SetFpscr(fpscr);
        return true;
    }
};

// ------------------------------------------------------------------ the pools, one for each kind
// A CPU belongs to a thread only during run(). A thread asks first for the one it used last, whose
// cache holds its code; a new one is made only when all are in use at the same time.
template <class C> class Pool {
public:
    void run(typename C::State& state, AndroDosArmStop& stop) {
        C* cpu = acquire(state.cpu);
        g_runs.fetch_add(1, std::memory_order_relaxed);
        cpu->run(state, stop);
        cpu->busy.store(false, std::memory_order_release);
    }
    // The flag is what counts; the halt only ends a run that is under way. One that lands after the run
    // ended, or on another state's, costs that run one turn of its loop.
    void interrupt(typename C::State* state) {
        __atomic_store_n(&state->interrupt, 1, __ATOMIC_SEQ_CST);
        each([&](C& cpu) { if (cpu.owner.load(std::memory_order_seq_cst) == state) cpu.jit->HaltExecution(HaltReason::UserDefined2); });
    }
    template <class F> void each(F&& f) {
        const uint32_t count = made.load(std::memory_order_acquire);
        for (uint32_t i = 0; i < count; ++i) f(*cpus[i].load(std::memory_order_acquire));
    }
    uint32_t count() const { return made.load(); }

private:
    std::atomic<C*> cpus[kMaxCpus];
    std::atomic<uint32_t> made{0};
    std::mutex lock;

    static bool take(C* cpu) {
        bool free = false;
        return cpu && !cpu->busy.load(std::memory_order_relaxed) && cpu->busy.compare_exchange_strong(free, true, std::memory_order_acquire);
    }
    C* acquire(uint32_t& hint) {
        for (;;) {
            const uint32_t count = made.load(std::memory_order_acquire);
            if (hint < count && take(cpus[hint].load(std::memory_order_acquire))) return cpus[hint].load(std::memory_order_relaxed);
            for (uint32_t i = 0; i < count; ++i)
                if (take(cpus[i].load(std::memory_order_acquire))) { hint = i; return cpus[i].load(std::memory_order_relaxed); }
            std::lock_guard<std::mutex> guard(lock);
            const uint32_t now = made.load(std::memory_order_relaxed);
            if (now != count) continue;  // another thread added one
            if (now == kMaxCpus) { Sleep(1); continue; }
            auto* cpu = new C(now);
            cpu->busy.store(true, std::memory_order_relaxed);
            cpus[now].store(cpu, std::memory_order_release);
            made.store(now + 1, std::memory_order_release);
            hint = now;
            return cpu;
        }
    }
};
Pool<Cpu> g_pool;
Pool<Cpu32> g_pool32;

void api_run(AndroDosArmState* state, AndroDosArmStop* stop) { g_pool.run(*state, *stop); }
void api_run32(AndroDosArm32State* state, AndroDosArmStop* stop) { g_pool32.run(*state, *stop); }
void api_invalidate(uint64_t start, uint64_t length) {
    if (!length) return;
    g_pool.each([&](Cpu& cpu) { cpu.jit->InvalidateCacheRange(start, length); });
    if (start >> 32) return;
    const uint64_t room = (uint64_t{1} << 32) - start;
    g_pool32.each([&](Cpu32& cpu) { cpu.jit->InvalidateCacheRange(static_cast<uint32_t>(start), static_cast<size_t>(length < room ? length : room)); });
}
int api_in_translated_code(uint64_t host_pc) { return Dynarmic::Backend::IsTranslatedCode(host_pc) ? 1 : 0; }
void api_statistics(uint32_t* caches, uint64_t* runs) {
    if (caches) *caches = g_pool.count() + g_pool32.count();
    if (runs) *runs = g_runs.load();
}
void api_interrupt(AndroDosArmState* state) { g_pool.interrupt(state); }
void api_interrupt32(AndroDosArm32State* state) { g_pool32.interrupt(state); }
constexpr AndroDosArmApi kApi = {ADR_ARM_API_VERSION, sizeof(AndroDosArmApi), api_run, api_invalidate, api_in_translated_code, api_statistics, api_interrupt, api_run32, api_interrupt32};

void Cpu::InstructionCacheOperationRaised(A64::InstructionCacheOperation op, VAddr address) {
    if (op == A64::InstructionCacheOperation::InvalidateByVAToPoU) api_invalidate(untag(address) & ~uint64_t{63}, 64);
}

// First in the process: a fault of translated code is this module's alone, before ART's handler
// (implicit null checks) and the engine's crash report look at it.
LONG CALLBACK translated_fault(EXCEPTION_POINTERS* info) {
    const DWORD code = info->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_IN_PAGE_ERROR && code != STATUS_GUARD_PAGE_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    return Dynarmic::Backend::ResumeFastmemFault(info->ContextRecord) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}
}  // namespace

extern "C" __declspec(dllexport) const AndroDosArmApi* AndroDosArmStart(const AndroDosArmConfig* config) {
    static std::mutex lock;
    static bool started = false;
    std::lock_guard<std::mutex> guard(lock);
    if (started) return &kApi;
    if (!config || config->version != ADR_ARM_API_VERSION || config->size != sizeof(AndroDosArmConfig) || !config->classify) return nullptr;
    g_config = *config;
    if (!AddVectoredExceptionHandler(1, translated_fault)) {
        log("ANDRODOS_ARM the exception handler was refused (error %llu)", GetLastError());
        return nullptr;
    }
    started = true;
    return &kApi;
}
