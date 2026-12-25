// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Apps whose native libraries are armeabi-v7a (or armeabi) only (docs/ARM-TRANSLATION.md): how the
// x86-64 engine and translated 32-bit code call each other. ART and Java stay 64-bit; only the app's
// own libraries, the bionic they use, their stacks and heaps are 32-bit, all of it below 4 GB, where
// a guest address is the host address.
//
// The two sides disagree on the size of pointers, long and size_t, so no call crosses untyped (as it
// does for arm64): every function has a signature, one letter for the result and one for each argument.
//   v nothing                  i 32-bit integer           l 64-bit integer (an even register pair)
//   z a s: bool/uint8, int8, int16 (h: uint16) results    f float, d double (in integer registers: softfp)
//   n long, ssize_t, intptr_t  u unsigned long, size_t    p pointer to memory the guest can address
//   o pointer to an object of the host that the guest only hands back (a handle below 4 GB stands for it)
//   O pointer to where the host puts an object's address, N to one n or u that may go both ways
//   A pointer to a list of EGLAttrib that ends with EGL_NONE     (…) a function of the guest, by its own signature
//   t a C string that the host gives (the guest gets a lasting copy)   I an interface of OpenSL ES (sles_arm32.inc)
//   L a JNI reference, E a JNIEnv, V a JavaVM (jni_arm32.inc). A guest function whose first argument is
//   E is a native method: the references it makes end when it returns
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include "../arm/translator.h"

namespace adr_arm32 {
using State=AndroDosArm32State;
constexpr uint64_t kTop=0x100000000ull;  // guest memory ends here

// Whether this process's app code is 32-bit. Set once, before its first library is mapped.
bool active();
// ANDRODOS_APP_ABI=armeabi-v7a: this app runs its 32-bit code (it has no other, or a test asks for it).
bool requested();
// Loads AndroDosArm.dll and starts it. False with the reason.
bool start(std::string& error);

// VirtualAlloc of new memory below 4 GB, the highest that is free. Null when there is no room.
void* low_reserve(size_t size,DWORD type,DWORD protection);
// A free place below 4 GB for a view of a file (the caller maps there, and asks again when another
// thread was quicker).
void* low_place(size_t size);

State& state();
// The bounds of the calling thread's guest stack, made on first use.
void thread_stack(uintptr_t& low,uintptr_t& high);

// Calls a guest function (bit 0 of the address: Thumb) with argument words as AAPCS lays them out: r0
// to r3, then the stack. The result is in r0 and r1 of the state, and r0 is returned.
uint32_t call_words(uint32_t function,const uint32_t* words,int count);
template <class... A> uint32_t call(uint32_t function,A... a) {
    const uint32_t words[]={0,(uint32_t)(uint64_t)(a)...};
    return call_words(function,words+1,static_cast<int>(sizeof...(a)));
}
// A guest address whose call runs handler(registers, data) on the host. The handler reads the arguments
// with Arguments and leaves its result with set_result.
using Handler=void (*)(State& s,uint64_t data);
uint32_t guest_function(Handler handler,uint64_t data);
// The same for a System V function of the host, by signature. One address for each function.
uint32_t host_function(const void* function,const char* signature);
// A System V function pointer for a guest function, the same one every time.
void* host_pointer(uint32_t function,const char* signature);

// The arguments of a call that arrived in a handler, in order.
class Arguments {
public:
    explicit Arguments(const State& state):s(state){}
    uint32_t word(){const uint32_t n=next++;return n<4?s.r[n]:reinterpret_cast<const uint32_t*>(static_cast<uintptr_t>(s.r[13]))[n-4];}
    uint64_t pair(){next+=next&1;const uint64_t low=word();return low|(static_cast<uint64_t>(word())<<32);}
    template <class T> T* pointer(){return reinterpret_cast<T*>(static_cast<uintptr_t>(word()));}
private:
    const State& s;uint32_t next=0;
};
inline void set_result(State& s,uint32_t value){s.r[0]=value;}
inline void set_result64(State& s,uint64_t value){s.r[0]=static_cast<uint32_t>(value);s.r[1]=static_cast<uint32_t>(value>>32);}

// Handles for host objects ('o'): a host pointer that already fits stays as it is.
uint32_t handle_of(const void* object);
void* object_of(uint32_t handle);
// A lasting copy of a host string in guest memory; the same text, the same copy.
uint32_t guest_string(const char* text);

// What L, E and V stand for.
struct References {
    uint32_t (*to_guest)(void* reference);void* (*to_host)(uint32_t token);
    uint32_t (*env_to_guest)(void* env);void* (*env_to_host)(uint32_t env);uint32_t (*vm_to_guest)(void* vm);
    uint64_t (*enter)();void (*leave)(uint64_t);
    uint32_t (*interface_to_guest)(void* host);void* (*interface_to_host)(uint32_t guest);
};
void set_references(const References& references);

void interrupt(State* s);
// Runs the calling thread's registers until it ends (a thread made by clone).
[[noreturn]] void run_thread(const State& start);
// Memory with guest code: the ranges that adr_arm64::add_code keeps are for both.

struct Kernel {
    void (*system_call)(State& s);                          // svc #0
    void (*stopped)(State& s,const AndroDosArmStop& stop);  // a fault, an undefined instruction, BKPT: a signal, or the end
    void (*fatal)(const char* message);
    void (*interrupted)(State& s);
    void (*thread_ends)();
};
void set_kernel(const Kernel& kernel);
}  // namespace adr_arm32
