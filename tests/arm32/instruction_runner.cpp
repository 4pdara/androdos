// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Runs the static 32-bit ARM program of scripts/arm32-instruction-tests.py on x86-64 Linux with the
// dynarmic of AndroDosArm.dll (scripts/arm64-translator-build.py --linux), set up as translator.cpp
// does. The program only writes its results and exits. Usage: runner PROGRAM.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <vector>

#include <elf.h>
#include <sys/mman.h>
#include <unistd.h>

#include "../../art/windows/arm/a32_extra.hpp"
#include "dynarmic/interface/A32/a32.h"
#include "dynarmic/interface/A32/config.h"
#include "dynarmic/interface/exclusive_monitor.h"
namespace A32 = Dynarmic::A32;

static Dynarmic::ExclusiveMonitor g_monitor{1};
struct Cpu final : A32::UserCallbacks {
    std::unique_ptr<A32::Jit> jit;
    int status = -1;
    Cpu() {
        A32::UserConfig c;
        c.callbacks = this;
        c.global_monitor = &g_monitor;
        c.arch_version = A32::ArchVersion::v8;
        c.fastmem_pointer = 0;
        c.fastmem_exclusive_access = true;
        c.unsafe_optimizations = true;
        c.optimizations |= Dynarmic::OptimizationFlag::Unsafe_IgnoreGlobalMonitor;
        c.define_unpredictable_behaviour = true;
        c.check_halt_on_memory_access = true;
        c.enable_cycle_counting = false;
        c.always_little_endian = true;
        c.code_cache_size = 128 << 20;
        jit = std::make_unique<A32::Jit>(c);
    }
    [[noreturn]] void bad(const char* what, uint32_t at) {
        std::fprintf(stderr, "RUNNER %s at %08x pc %08x lr %08x\n", what, at, jit->Regs()[15], jit->Regs()[14]);
        std::fflush(nullptr);
        _exit(99);
    }
    std::optional<uint32_t> MemoryReadCode(uint32_t a) override { uint32_t v; std::memcpy(&v, (void*)(uintptr_t)a, 4); return v; }
    uint8_t MemoryRead8(uint32_t a) override { bad("read", a); }
    uint16_t MemoryRead16(uint32_t a) override { bad("read", a); }
    uint32_t MemoryRead32(uint32_t a) override { bad("read", a); }
    uint64_t MemoryRead64(uint32_t a) override { bad("read", a); }
    void MemoryWrite8(uint32_t a, uint8_t) override { bad("write", a); }
    void MemoryWrite16(uint32_t a, uint16_t) override { bad("write", a); }
    void MemoryWrite32(uint32_t a, uint32_t) override { bad("write", a); }
    void MemoryWrite64(uint32_t a, uint64_t) override { bad("write", a); }
    void InterpreterFallback(uint32_t pc, size_t) override { bad("instruction without a translation", pc); }
    void CallSVC(uint32_t) override {
        auto& r = jit->Regs();
        if (r[7] == 4) r[0] = (uint32_t)write(r[0], (void*)(uintptr_t)r[1], r[2]);
        else if (r[7] == 1) { status = (int)r[0]; jit->HaltExecution(); }
        else bad("system call", r[7]);
    }
    void ExceptionRaised(uint32_t pc, A32::Exception e) override {
        if (e >= A32::Exception::SendEvent && e <= A32::Exception::Yield) return;
        if (e >= A32::Exception::PreloadData && e <= A32::Exception::PreloadInstruction) return;
        uint32_t w;
        std::memcpy(&w, (void*)(uintptr_t)pc, 4);
        const bool thumb = jit->Cpsr() & 0x20;
        if (thumb) w = w << 16 | w >> 16;
        uint64_t d[32];
        std::memcpy(d, jit->ExtRegs().data(), sizeof d);
        uint32_t fpscr = jit->Fpscr();
        if (!androdos_a32::extra(w, thumb, d, fpscr)) {
            // Named, and the program goes on: its result differs from the reference.
            std::fprintf(stderr, "UNDEFINED %s %08x\n", thumb ? "thumb" : "arm", w);
            return;
        }
        std::memcpy(jit->ExtRegs().data(), d, sizeof d);
        jit->SetFpscr(fpscr);
    }
    void AddTicks(uint64_t) override {}
    uint64_t GetTicksRemaining() override { return 1; }
};

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::ifstream f(argv[1], std::ios::binary);
    const std::vector<char> b((std::istreambuf_iterator<char>(f)), {});
    const auto* h = (const Elf32_Ehdr*)b.data();
    const auto* p = (const Elf32_Phdr*)(b.data() + h->e_phoff);
    for (int i = 0; i < h->e_phnum; ++i) {
        if (p[i].p_type != PT_LOAD) continue;
        const uintptr_t start = p[i].p_vaddr & ~4095u, end = (p[i].p_vaddr + p[i].p_memsz + 4095u) & ~4095u;
        if (mmap((void*)start, end - start, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != (void*)start) { std::perror("mmap"); return 98; }
        std::memcpy((void*)(uintptr_t)p[i].p_vaddr, b.data() + p[i].p_offset, p[i].p_filesz);
    }
    Cpu cpu;
    cpu.jit->Regs()[15] = h->e_entry & ~1u;
    cpu.jit->SetCpsr(0x10 | (h->e_entry & 1 ? 0x20 : 0));
    while (cpu.status < 0) cpu.jit->Run();
    return cpu.status;
}
