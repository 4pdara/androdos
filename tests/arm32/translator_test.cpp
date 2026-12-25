// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDosArm.dll through its C interface (art/windows/arm/translator.h), both kinds of guest code on
// Windows: system calls, host functions, exact faults, undefined code, ARM and Thumb, the thread pointer,
// changed code, an interrupt from another thread, and many threads at once. Usage: translator_test DLL.
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "../../art/windows/arm/translator.h"

static uint8_t *g_code, *g_data;
static uint32_t g_host;
static int g_checks, g_failed;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) { ++g_failed; std::printf("FAILED %s\n", what); }
}
static int classify(uint64_t a) {
    if (a >= reinterpret_cast<uint64_t>(g_code) && a < reinterpret_cast<uint64_t>(g_code) + 0x10000) return ADR_ARM_CODE_GUEST;
    return a >= g_host && a < g_host + 0x1000 ? ADR_ARM_CODE_HOST : ADR_ARM_CODE_NONE;
}
static void log_line(const char* s) { std::printf("LOG %s\n", s); }
static uint32_t put(uint32_t at, const std::vector<uint32_t>& words) {
    std::memcpy(g_code + at, words.data(), words.size() * 4);
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_code)) + at;
}
static uint32_t put16(uint32_t at, const std::vector<uint16_t>& words) {
    std::memcpy(g_code + at, words.data(), words.size() * 2);
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_code)) + at;
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const HMODULE dll = LoadLibraryA(argv[1]);
    const auto start = dll ? reinterpret_cast<AndroDosArmStartFunction>(reinterpret_cast<void*>(GetProcAddress(dll, "AndroDosArmStart"))) : nullptr;
    if (!start) { std::printf("no translator: %lu\n", GetLastError()); return 2; }
    for (uintptr_t at = 0x10000000; at < 0x70000000 && !g_code; at += 0x1000000)
        g_code = static_cast<uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(at), 0x30000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!g_code) return 2;
    g_data = g_code + 0x10000;
    g_host = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_code)) + 0x20000;
    const uint32_t data = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_data));
    AndroDosArmConfig config{ADR_ARM_API_VERSION, sizeof config, size_t{16} << 20, classify, log_line};
    AndroDosArmConfig other = config;
    other.version = 1;
    check(!start(&other), "another version is refused");
    const AndroDosArmApi* api = start(&config);
    if (!api || api->version != ADR_ARM_API_VERSION || api->size != sizeof *api) { std::printf("refused\n"); return 2; }

    AndroDosArmStop stop;
    {   // ARM: sum 1..100, then svc #7 with r7
        const uint32_t at = put(0, {0xe3a00000, 0xe3a01064, 0xe0800001, 0xe2511001, 0x1afffffc, 0xe3a07055, 0xef000007, 0xe3a00009, 0xef000008});
        AndroDosArm32State s{};
        s.r[15] = at; s.cpsr = 0x10;
        api->run32(&s, &stop);
        check(stop.kind == ADR_ARM_STOP_SVC && stop.number == 7 && s.r[0] == 5050 && s.r[7] == 0x55 && s.r[15] == at + 28, "arm loop and svc");
        api->run32(&s, &stop);
        check(stop.kind == ADR_ARM_STOP_SVC && stop.number == 8 && s.r[0] == 9, "goes on after an svc");
    }
    {   // Thumb: movs r0,#5; blx r4 (ARM: add r0,#1; bx lr); svc #3
        const uint32_t arm = put(0x100, {0xe2800001, 0xe12fff1e});
        const uint32_t at = put16(0x140, {0x2005, 0x47a0, 0xdf03});
        AndroDosArm32State s{};
        s.r[15] = at; s.r[4] = arm; s.cpsr = 0x30;
        api->run32(&s, &stop);
        check(stop.kind == ADR_ARM_STOP_SVC && stop.number == 3 && s.r[0] == 6 && s.r[15] == at + 6 && (s.cpsr & 0x20), "thumb calls arm and returns");
        // Thumb calls a host function: it returns to lr by hand, as the engine does.
        s.r[15] = at; s.r[4] = g_host + 0x24; s.cpsr = 0x30;
        api->run32(&s, &stop);
        check(stop.kind == ADR_ARM_STOP_HOST_CALL && stop.address == g_host + 0x24 && s.r[15] == g_host + 0x24 && s.r[14] == (at + 4) + 1 && s.r[0] == 5, "host function");
        s.r[0] = 77; s.r[15] = s.r[14] & ~1u; s.cpsr |= 0x20;
        api->run32(&s, &stop);
        check(stop.kind == ADR_ARM_STOP_SVC && s.r[0] == 77, "back from a host function");
    }
    {   // faults: ldr r2,[r1] ; the registers before it are exact
        const uint32_t at = put(0x200, {0xe3a00011, 0xe5912000, 0xe3a00022, 0xef000000});
        AndroDosArm32State s{};
        s.r[15] = at; s.r[1] = 0x1234; s.r[2] = 0xabc; s.cpsr = 0x10;
        api->run32(&s, &stop);
        check(stop.kind == ADR_ARM_STOP_FAULT && stop.address == 0x1234 && !stop.write && !stop.execute && s.r[15] == at + 4 && s.r[0] == 0x11, "read fault");
        s.r[1] = data; *reinterpret_cast<uint32_t*>(g_data) = 0x55667788;
        api->run32(&s, &stop);
        check(stop.kind == ADR_ARM_STOP_SVC && s.r[2] == 0x55667788 && s.r[0] == 0x22, "goes on after a fault");
        const uint32_t w = put(0x240, {0xe5812000, 0xef000000});
        s.r[15] = w; s.r[1] = 0x5678;
        api->run32(&s, &stop);
        check(stop.kind == ADR_ARM_STOP_FAULT && stop.address == 0x5678 && stop.write && s.r[15] == w, "write fault");
        s.r[15] = 0x4000; s.cpsr = 0x10;
        api->run32(&s, &stop);
        check(stop.kind == ADR_ARM_STOP_FAULT && stop.execute && stop.address == 0x4000 && s.r[15] == 0x4000, "jump to nowhere");
        s.r[15] = put(0x280, {0xe7f000f0}); s.cpsr = 0x10;
        const uint32_t undefined = s.r[15];
        api->run32(&s, &stop);
        check(stop.kind == ADR_ARM_STOP_ILLEGAL && s.r[15] == undefined, "undefined instruction");
        s.r[15] = put(0x2c0, {0xe1200070});
        const uint32_t breakpoint = s.r[15];
        api->run32(&s, &stop);
        check(stop.kind == ADR_ARM_STOP_BREAKPOINT && s.r[15] == breakpoint, "breakpoint");
    }
    {   // the thread pointer, NEON of our own (vqrshl.s16 d0,d1,d2), exclusive access
        AndroDosArm32State s{};
        s.tpidruro = data + 64; s.cpsr = 0x10; s.r[1] = data + 8;
        const int16_t value[4] = {100, -100, 30000, 7}, by[4] = {-3, -3, 4, 1};
        std::memcpy(&s.d[1], value, 8); std::memcpy(&s.d[2], by, 8);
        *reinterpret_cast<uint32_t*>(g_data + 8) = 41;
        s.r[15] = put(0x300, {0xee1d0f70, 0xf2120511, 0xe1912f9f, 0xe2822001, 0xe1813f92, 0xf57ff05b, 0xef000000});
        api->run32(&s, &stop);
        int16_t out[4];
        std::memcpy(out, &s.d[0], 8);
        check(stop.kind == ADR_ARM_STOP_SVC && s.r[0] == data + 64, "thread pointer");
        check(out[0] == 13 && out[1] == -12 && out[2] == 32767 && out[3] == 14 && (s.fpscr >> 27 & 1), "vqrshl");
        check(s.r[3] == 0 && *reinterpret_cast<uint32_t*>(g_data + 8) == 42, "ldrex and strex");
    }
    {   // changed code
        const uint32_t at = put(0x400, {0xe3a00001, 0xef000000});
        AndroDosArm32State s{};
        s.r[15] = at; s.cpsr = 0x10;
        api->run32(&s, &stop);
        put(0x400, {0xe3a00002});
        api->invalidate(at, 4);
        s.r[15] = at;
        api->run32(&s, &stop);
        check(s.r[0] == 2, "changed code");
    }
    {   // an endless loop stopped from another thread, 32 and 64 bits
        AndroDosArm32State s{};
        s.r[15] = put(0x480, {0xeafffffe}); s.cpsr = 0x10;
        std::thread other32([&] { Sleep(50); api->interrupt32(&s); });
        api->run32(&s, &stop);
        other32.join();
        check(stop.kind == ADR_ARM_STOP_INTERRUPT, "interrupt of 32-bit code");
        AndroDosArmState t{};
        t.pc = put(0x4c0, {0x14000000});
        std::thread other64([&] { Sleep(50); api->interrupt(&t); });
        api->run(&t, &stop);
        other64.join();
        check(stop.kind == ADR_ARM_STOP_INTERRUPT, "interrupt of 64-bit code");
    }
    {   // arm64 as before: mov x0,#5; add x0,x0,#1; svc #9; ldr x2,[x1]
        AndroDosArmState t{};
        const uint32_t at = put(0x500, {0xd28000a0, 0x91000400, 0xd4000121, 0xf9400022, 0xd4000021});
        t.pc = at; t.x[1] = 0x1238;
        api->run(&t, &stop);
        check(stop.kind == ADR_ARM_STOP_SVC && stop.number == 9 && t.x[0] == 6, "arm64 svc");
        api->run(&t, &stop);
        check(stop.kind == ADR_ARM_STOP_FAULT && stop.address == 0x1238 && t.pc == at + 12, "arm64 fault");
        t.x[1] = data | uint64_t{0xb4} << 56;
        api->run(&t, &stop);
        check(stop.kind == ADR_ARM_STOP_SVC && static_cast<uint32_t>(t.x[2]) == 0x55667788, "arm64 tagged address");
        t.x[30] = 0x77; t.pc = put(0x540, {0xd63f0080}); t.x[4] = g_host + 8;  // blr x4
        api->run(&t, &stop);
        check(stop.kind == ADR_ARM_STOP_HOST_CALL && stop.address == g_host + 8, "arm64 host function");
    }
    {   // eight threads add to one counter with exclusive access, half in Thumb-free ARM and half arm64
        *reinterpret_cast<uint32_t*>(g_data + 16) = 0;
        const uint32_t a = put(0x600, {0xe1912f9f, 0xe2822001, 0xe1813f92, 0xe3530000, 0x1afffffa, 0xe2500001, 0x1afffff8, 0xef000000});
        const uint32_t b = put(0x640, {0x885ffc22, 0x11000442, 0x8803fc22, 0x35ffffa3, 0x71000400, 0x54ffff61, 0xd4000001});
        std::atomic<int> good{0};
        std::vector<std::thread> all;
        for (int i = 0; i < 8; ++i)
            all.emplace_back([&, i] {
                AndroDosArmStop end;
                if (i & 1) {
                    AndroDosArmState t{};
                    t.pc = b; t.x[0] = 20000; t.x[1] = data + 16;
                    api->run(&t, &end);
                } else {
                    AndroDosArm32State s{};
                    s.r[15] = a; s.cpsr = 0x10; s.r[0] = 20000; s.r[1] = data + 16;
                    api->run32(&s, &end);
                }
                good += end.kind == ADR_ARM_STOP_SVC;
            });
        for (auto& t : all) t.join();
        check(good == 8 && *reinterpret_cast<uint32_t*>(g_data + 16) == 160000, "eight threads, one counter");
    }
    std::printf("translator_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
