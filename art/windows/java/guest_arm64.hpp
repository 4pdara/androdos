// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Apps whose native libraries are arm64-v8a only (docs/ARM-TRANSLATION.md): how the x86-64 engine
// and the translated guest code call each other. One process runs one architecture: once an
// arm64 library is loaded, every app library and the bionic they use are arm64.
//
// Both directions are one untyped rule between two register conventions, System V (which every
// host function given to app code already follows) and AAPCS64:
//   integer arguments  rdi rsi rdx rcx r8 r9, then the stack   <->  x0..x5, x6 x7, then the stack
//   floating point     xmm0..xmm7                              <->  v0..v7
//   results            rax, rdx, xmm0, xmm1                    <->  x0, x1, v0, v1
// It is exact for every function without variadic arguments, with at most eight floating-point
// ones, and without structures that the conventions pass differently (over 16 bytes by value).
// The variadic JNI functions read their arguments themselves (app_native.cpp); variadic liblog is
// guest code (art/windows/bionic/arm64_log.c).
//
// The guest branches to host functions at their own addresses: the translator meets host code
// there and stops. Host code that calls a guest function pointer without a thunk faults (guest
// memory is never executable for the host) and is sent to the same entry (redirect_execution).
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include "../arm/translator.h"

namespace adr_arm64 {
// Whether this process's app code is arm64. Set once, before the first arm64 library is mapped.
bool active();
// ANDRODOS_APP_ABI=arm64-v8a (tests, forwarded by the engine): the app runs its arm64 code although it has x86_64 code.
bool requested();
// Loads AndroDosArm.dll and starts it. False with the reason.
bool start(std::string& error);

using State=AndroDosArmState;
// The calling thread's guest registers (with a stack, once ensure_thread has run).
State& state();
// The bounds of the calling thread's guest stack, made on first use.
void thread_stack(uintptr_t& low,uintptr_t& high);

// Address ranges that hold guest code (PROT_EXEC pages): only they are translated.
void add_code(uint64_t start,uint64_t end);
void remove_code(uint64_t start,uint64_t end);
bool is_code(uint64_t address);
// Guest code in the range was written or unmapped.
void invalidate(uint64_t start,uint64_t length);

// Calls a guest function (up to eight integer or pointer arguments); x0 is the result.
uint64_t call_guest(uint64_t function,const uint64_t* arguments,int count,uint64_t x8=0);
template <class... A> uint64_t call(uint64_t function,A... a) {
    const uint64_t arguments[]={0,(uint64_t)(a)...};
    return call_guest(function,arguments+1,static_cast<int>(sizeof...(a)));
}
// A System V function pointer for a guest function, the same one every time.
void* host_pointer(uint64_t function);
// For both kinds of guest code: the module, and code that loads r11 with `value` and goes to `entry`.
const AndroDosArmApi* load_translator(int (*classifier)(uint64_t),std::string& error);
void* make_thunk(uint64_t value,uint64_t entry);
// A guest address whose call runs handler(registers, data) on the host with all registers.
using Handler=void (*)(State& s,uint64_t data);
uint64_t guest_function(Handler handler,uint64_t data);
// For the vectored handler: the host tried to execute guest code. Continues in the entry above.
bool redirect_execution(EXCEPTION_POINTERS* info);

// Any thread: the guest code of that state stops soon, or before it runs next, for Kernel::interrupted.
void interrupt(State* s);

// Runs the calling thread's registers until it ends (a thread made by clone).
[[noreturn]] void run_thread(const State& start);

// What bionic_runtime.cpp does for the run loop.
struct Kernel {
    void (*system_call)(State& s);                       // svc #0
    void (*stopped)(State& s,const AndroDosArmStop& stop); // a fault, an undefined instruction, BRK: a signal, or the end
    void (*fatal)(const char* message);
    void (*interrupted)(State& s);                       // interrupt() was called for this thread's state
    void (*thread_ends)();                               // before the calling thread's state goes
};
void set_kernel(const Kernel& kernel);
}  // namespace adr_arm64
