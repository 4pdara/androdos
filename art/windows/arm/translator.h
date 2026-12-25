// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDosArm.dll: arm64-v8a and armeabi-v7a guest code on the x86-64 host (docs/ARM-TRANSLATION.md). A
// thin C interface over dynarmic's A64 and A32 translators. Guest addresses are host addresses. The module knows
// nothing about Android: it runs a register state until the guest needs something (a system call,
// a host function, a signal) and says what. The caller (art/windows/java/guest_arm64.cpp) owns
// the state, so a thread holds a translated-code cache only while its guest code runs.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AndroDosArmState {
    uint64_t x[31];
    uint64_t sp, pc;
    uint64_t tpidr;  // TPIDR_EL0, bionic's thread pointer
    uint64_t v[64];  // V0..V31, low half first
    uint32_t fpcr, fpsr, pstate;
    uint32_t cpu;    // the translated-code cache this state ran on last (a hint; 0 at first)
    uint32_t interrupt, reserved;  // set by interrupt(), cleared when a run ends with ADR_ARM_STOP_INTERRUPT
} AndroDosArmState;

// 32-bit code (ARM and Thumb). Its addresses are host addresses below 4 GB.
typedef struct AndroDosArm32State {
    uint32_t r[16];                // r[15]: without the Thumb bit, which is bit 5 of cpsr
    uint32_t cpsr, fpscr;
    uint32_t tpidruro, tpidrurw;   // bionic's thread pointer is tpidruro
    uint32_t cpu;                  // as above
    uint32_t interrupt;
    uint64_t d[32];                // D0..D31
} AndroDosArm32State;

enum {
    ADR_ARM_STOP_SVC = 1,         // number: the immediate; pc: the next instruction
    ADR_ARM_STOP_HOST_CALL = 2,   // address: a host function the guest branched to; pc: the same
    ADR_ARM_STOP_FAULT = 3,       // address, write, execute: a data or instruction access that failed; pc: exact
    ADR_ARM_STOP_ILLEGAL = 4,     // pc: an undefined instruction, or one this module does not implement
    ADR_ARM_STOP_BREAKPOINT = 5,  // pc: a BRK
    ADR_ARM_STOP_INTERRUPT = 6    // another thread asked for it (interrupt); pc: the next instruction
};
typedef struct AndroDosArmStop {
    uint32_t kind, number;
    uint64_t address;
    uint32_t write, execute;
} AndroDosArmStop;

enum { ADR_ARM_CODE_NONE = 0, ADR_ARM_CODE_GUEST = 1, ADR_ARM_CODE_HOST = 2 };

typedef struct AndroDosArmConfig {
    uint32_t version, size;
    size_t code_cache_size;              // reserved address space of one cache; committed as it fills
    // What code lies at an address: guest code to translate, a host function to call, or none.
    int (*classify)(uint64_t address);
    void (*log)(const char* line);
} AndroDosArmConfig;

typedef struct AndroDosArmApi {
    uint32_t version, size;
    void (*run)(AndroDosArmState* state, AndroDosArmStop* stop);
    // The guest code in a range changed or went away. Any thread, any time.
    void (*invalidate)(uint64_t start, uint64_t length);
    // True while the calling thread executes translated code (for other exception handlers).
    int (*in_translated_code)(uint64_t host_pc);
    void (*statistics)(uint32_t* caches, uint64_t* runs);
    // Any thread: the state's run, this one or the next, ends soon with ADR_ARM_STOP_INTERRUPT. The state must exist.
    void (*interrupt)(AndroDosArmState* state);
    // The same for 32-bit code. A host function there is a word that classify() calls HOST: the guest reaches
    // it by a branch in ARM state (an even address), and what lies there is never read.
    void (*run32)(AndroDosArm32State* state, AndroDosArmStop* stop);
    void (*interrupt32)(AndroDosArm32State* state);
} AndroDosArmApi;

enum { ADR_ARM_API_VERSION = 3 };
// Once per process. NULL (with a logged reason) when the configuration does not match.
typedef const AndroDosArmApi* (*AndroDosArmStartFunction)(const AndroDosArmConfig* config);

#ifdef __cplusplus
}
#endif
