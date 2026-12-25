// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The native half of the ARM fixture (one app for arm64-v8a only, one for armeabi-v7a only;
// scripts/arm64-fixture.py builds them with the NDK, scripts/arm64-windows-tests.py drives them): what the native code of real apps does, checked
// where it runs. Every check adds name=ok, or what it saw, to the report.
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <android/asset_manager_jni.h>
#include <android/bitmap.h>
#include <android/log.h>
#include <arm_neon.h>
#include <arpa/inet.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <jni.h>
#include <poll.h>
#include <setjmp.h>
#include <signal.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <ucontext.h>
#include <unistd.h>

#include <atomic>
#include <ctime>
#include <cerrno>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "../../native/own_pages.h"
#include "../../native/seals.h"
#include "../../native/reserved_address.h"
#include "../../native/stop_threads.h"
#include "../../native/java_threads.h"
#include "../../native/thread_ends.h"

#if defined(__aarch64__)
#define ABI "arm64-v8a"
#define MACHINE "aarch64"
#elif defined(__arm__) && defined(__ARM_ARCH_7A__)
#define ABI "armeabi-v7a"
#define MACHINE "armv8l"  // what Linux tells a 32-bit process of a 64-bit processor
#else
#error This fixture is for ARM only
#endif

namespace {
JavaVM* g_vm;
std::string g_report;
std::mutex g_report_lock;

__attribute__((format(printf, 2, 3))) void say(const char* name, const char* format, ...) {
    char value[600];
    va_list args;
    va_start(args, format);
    vsnprintf(value, sizeof value, format, args);
    va_end(args);
    std::lock_guard<std::mutex> guard(g_report_lock);
    if (FILE* file = fopen(g_report.c_str(), "a")) {
        fprintf(file, "%s=%s\n", name, value);
        fclose(file);
    }
}
#define NEED(condition) do { if (!(condition)) return std::string("line ") + std::to_string(__LINE__) + ": " #condition; } while (0)
const std::string kOk = "ok";
std::string right(const char* wrong) { return *wrong ? wrong : kOk; }  // of samples/native

// ------------------------------------------------------------------ Java from native code
std::string jni_calls(JNIEnv* env, jobject activity) {
    jclass type = env->GetObjectClass(activity);
    jmethodID instance = env->GetMethodID(type, "instance", "(IJFDZCLjava/lang/String;IIIDD)I");
    jmethodID total = env->GetStaticMethodID(type, "total", "([D)D");
    jmethodID doubles = env->GetStaticMethodID(type, "doubles", "(DDDDDDDDI)D");
    NEED(instance && total && doubles);
    const jchar zayin = 0x5d6;
    jstring text = env->NewString(&zayin, 1);
    // Variable arguments: whole numbers and floating point in their own registers, then the stack.
    NEED(env->CallIntMethod(activity, instance, 1, jlong{2} << 33, 3.5, 4.25, JNI_TRUE, 0x5d5, text, 8, 9, 10, 11.5, 12.5) == 77);
    NEED(env->CallNonvirtualIntMethod(activity, type, instance, 1, jlong{2} << 33, 3.5, 4.25, JNI_TRUE, 0x5d5, text, 8, 9, 10, 11.5, 12.5) == 77);
    jvalue values[12];
    values[0].i = 1; values[1].j = jlong{2} << 33; values[2].f = 3.5f; values[3].d = 4.25; values[4].z = JNI_TRUE; values[5].c = 0x5d5;
    values[6].l = text; values[7].i = 8; values[8].i = 9; values[9].i = 10; values[10].d = 11.5; values[11].d = 12.5;
    NEED(env->CallIntMethodA(activity, instance, values) == 77);
    NEED(env->CallStaticDoubleMethod(type, doubles, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9) == 213.0);
    const jdouble list[3] = {1.5, 2.5, 3.0};
    jdoubleArray array = env->NewDoubleArray(3);
    env->SetDoubleArrayRegion(array, 0, 3, list);
    NEED(env->CallStaticDoubleMethod(type, total, array) == 7.0);
    jclass integer = env->FindClass("java/lang/Integer");
    jobject boxed = env->NewObject(integer, env->GetMethodID(integer, "<init>", "(I)V"), 1234);
    NEED(env->CallIntMethod(boxed, env->GetMethodID(integer, "intValue", "()I")) == 1234);
    jfieldID number = env->GetFieldID(type, "number", "I");
    jfieldID fraction = env->GetStaticFieldID(type, "fraction", "D");
    NEED(env->GetIntField(activity, number) == 7);
    env->SetIntField(activity, number, 8);
    NEED(env->GetIntField(activity, number) == 8);
    env->SetStaticDoubleField(type, fraction, 0.125);
    NEED(env->GetStaticDoubleField(type, fraction) == 0.125);
    jintArray numbers = env->NewIntArray(1000);
    jint* elements = env->GetIntArrayElements(numbers, nullptr);
    for (int i = 0; i < 1000; ++i) elements[i] = i * i;
    env->ReleaseIntArrayElements(numbers, elements, 0);
    jint back[2];
    env->GetIntArrayRegion(numbers, 998, 2, back);
    NEED(back[0] == 998 * 998 && back[1] == 999 * 999);
    NEED(env->MonitorEnter(activity) == JNI_OK && env->MonitorExit(activity) == JNI_OK);
    env->CallStaticVoidMethod(type, env->GetStaticMethodID(type, "refuse", "(Ljava/lang/String;)V"), text);
    jthrowable thrown = env->ExceptionOccurred();
    NEED(thrown);
    env->ExceptionClear();
    NEED(env->IsInstanceOf(thrown, env->FindClass("java/lang/IllegalArgumentException")));
    NEED(!env->FindClass("com/androdos/armapp/Missing") && env->ExceptionCheck());
    env->ExceptionClear();
    return kOk;
}

std::string jni_threads(JNIEnv* env, jobject activity) {
    jobject global = env->NewGlobalRef(activity);
    jmethodID called = env->GetMethodID(env->GetObjectClass(activity), "called", "()V");
    std::atomic<int> attached{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i)
        threads.emplace_back([&] {
            JNIEnv* own = nullptr;
            if (g_vm->AttachCurrentThread(&own, nullptr) != JNI_OK) return;
            ++attached;
            for (int k = 0; k < 500; ++k) own->CallVoidMethod(global, called);
            g_vm->DetachCurrentThread();
        });
    for (auto& thread : threads) thread.join();
    if (const char* wrong = thread_ends(g_vm); *wrong) return wrong;
    jobject counter = env->GetObjectField(activity, env->GetFieldID(env->GetObjectClass(activity), "calls", "Ljava/util/concurrent/atomic/AtomicInteger;"));
    const jint count = env->CallIntMethod(counter, env->GetMethodID(env->GetObjectClass(counter), "get", "()I"));
    env->DeleteGlobalRef(global);
    NEED(attached == 4 && count == 2000);
    return kOk;
}

// ------------------------------------------------------------------ C++
struct Base { virtual ~Base() = default; virtual int kind() const { return 1; } };
struct Derived : Base { int kind() const override { return 2; } };
struct Counted {
    explicit Counted(int& count) : count(count) { ++count; }
    ~Counted() { --count; }
    int& count;
};
__attribute__((noinline)) void deep(int depth, int& live) {
    Counted counted(live);
    if (!depth) throw std::runtime_error("deep");
    deep(depth - 1, live);
}
struct Farewell { std::atomic<int>* count = nullptr; ~Farewell() { if (count) ++*count; } };
thread_local Farewell t_farewell;

std::string cpp() {
    int live = 0;
    try {
        deep(50, live);
        NEED(false);
    } catch (const std::exception& e) {
        NEED(std::string(e.what()) == "deep" && live == 0);
    }
    try {
        try { throw 42; } catch (int value) { NEED(value == 42); throw; }
    } catch (...) {
        NEED(std::current_exception() != nullptr);
    }
    std::unique_ptr<Base> object = std::make_unique<Derived>();
    const Base& same = *object;
    NEED(object->kind() == 2 && dynamic_cast<Derived*>(object.get()) && typeid(same) == typeid(Derived));
    bool bad_cast = false;
    Base base;
    try { (void)dynamic_cast<Derived&>(base); } catch (const std::bad_cast&) { bad_cast = true; }
    NEED(bad_cast);
    std::ostringstream out;
    out << 3.25 << ' ' << 0x7fffffffffffffffLL << " שלום";
    NEED(out.str() == "3.25 9223372036854775807 שלום");
    std::map<std::string, std::function<double(double)>> functions{{"sqrt", [](double x) { return std::sqrt(x); }}, {"sin", [](double x) { return std::sin(x); }}};
    NEED(functions["sqrt"](2.0) == 1.4142135623730951 && std::fabs(functions["sin"](1.0) - 0.8414709848078965) < 1e-15);
    char text[100];
    snprintf(text, sizeof text, "%d %s %.3f %lld %c %5.1e %zu", -5, "x", 2.0 / 3, -1LL << 60, 'z', 12345.678, sizeof(long long));
    NEED(std::string(text) == "-5 x 0.667 -1152921504606846976 z 1.2e+04 8");
    return kOk;
}
std::string threads() {
    std::mutex lock;
    std::condition_variable changed;
    int turn = 0;
    std::atomic<int> gone{0};
    std::thread other([&] {
        t_farewell.count = &gone;
        for (int i = 0; i < 200; ++i) {
            std::unique_lock<std::mutex> guard(lock);
            changed.wait(guard, [&] { return turn % 2 == 1; });
            ++turn;
            changed.notify_one();
        }
    });
    for (int i = 0; i < 200; ++i) {
        std::unique_lock<std::mutex> guard(lock);
        changed.wait(guard, [&] { return turn % 2 == 0; });
        ++turn;
        changed.notify_one();
    }
    other.join();
    NEED(turn == 400 && gone == 1);
    auto failing = std::async(std::launch::async, []() -> int { throw std::out_of_range("async"); });
    bool caught = false;
    try { failing.get(); } catch (const std::out_of_range&) { caught = true; }
    NEED(caught);
    return kOk;
}

// ------------------------------------------------------------------ atomics and vectors
#ifdef __aarch64__
__attribute__((noinline)) uint64_t exclusive_add(uint64_t* p, uint64_t add) {  // the loop compilers without LSE write
    uint64_t value;
    uint32_t failed;
    __asm__ volatile("1: ldaxr %0, [%3]\n add %0, %0, %4\n stlxr %w1, %0, [%3]\n cbnz %w1, 1b" : "=&r"(value), "=&r"(failed), "+m"(*p) : "r"(p), "r"(add) : "memory");
    return value;
}
__attribute__((noinline, target("lse"))) uint64_t large_system_add(uint64_t* p, uint64_t add) {
    uint64_t old;
    __asm__ volatile(".arch_extension lse\n ldaddal %2, %0, [%1]" : "=r"(old) : "r"(p), "r"(add) : "memory");
    return old;
}
__attribute__((noinline)) void pair_add(unsigned __int128* pair) {  // one to each half
    uint64_t low, high;
    uint32_t failed;
    __asm__ volatile("1: ldaxp %0, %1, [%3]\n adds %0, %0, #1\n adc %1, %1, xzr\n add %1, %1, #1\n stlxp %w2, %0, %1, [%3]\n cbnz %w2, 1b"
                     : "=&r"(low), "=&r"(high), "=&r"(failed) : "r"(pair) : "memory", "cc");
}
using Pair = unsigned __int128;
#else
__attribute__((noinline)) uint64_t exclusive_add(uint64_t* p, uint64_t add) {  // 64 bits in a pair of registers
    uint64_t value;
    uint32_t failed;
    __asm__ volatile("1: ldrexd %Q0, %R0, [%3]\n adds %Q0, %Q0, %Q4\n adc %R0, %R0, %R4\n strexd %1, %Q0, %R0, [%3]\n cmp %1, #0\n bne 1b\n dmb ish"
                     : "=&r"(value), "=&r"(failed), "+m"(*p) : "r"(p), "r"(add) : "memory", "cc");
    return value;
}
__attribute__((noinline)) uint64_t large_system_add(uint64_t* p, uint64_t add) { return __atomic_fetch_add(p, add, __ATOMIC_ACQ_REL); }
using Pair = uint64_t;
__attribute__((noinline)) void pair_add(Pair* pair) {  // one to each half
    Pair old = __atomic_load_n(pair, __ATOMIC_RELAXED);
    while (!__atomic_compare_exchange_n(pair, &old, old + (1ull << 32) + 1, true, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {}
}
#endif
std::string atomics() {
    alignas(8) uint64_t counter = 0, second = 0;
    std::atomic<uint32_t> third{0};
    std::atomic<uint8_t> small{0};
    alignas(16) Pair pair = 0;
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
        threads.emplace_back([&] {
            for (int i = 0; i < 20000; ++i) {
                exclusive_add(&counter, 3);
                large_system_add(&second, 2);
                third.fetch_add(1, std::memory_order_acq_rel);
                small.fetch_xor(1);
            }
            for (int i = 0; i < 2000; ++i) pair_add(&pair);
        });
    for (auto& thread : threads) thread.join();
    NEED(counter == 240000 && second == 160000 && third == 80000 && small == 0);
    constexpr int half = sizeof(Pair) * 4;
    NEED((pair & ((Pair{1} << half) - 1)) == 8000 && pair >> half == 8000);
    return kOk;
}
std::string neon() {
    const int16_t a[8] = {32767, -32768, 100, -100, 1, 2, 3, 4}, b[8] = {1, -1, 200, 200, 5, 6, 7, 8};
    const int16x8_t va = vld1q_s16(a), vb = vld1q_s16(b);
    int16_t sum[8];
    vst1q_s16(sum, vqaddq_s16(va, vb));
    NEED(sum[0] == 32767 && sum[1] == -32768 && sum[2] == 300 && sum[7] == 12);
    int32_t wide[4];
    vst1q_s32(wide, vqdmlal_s16(vdupq_n_s32(10), vget_low_s16(va), vget_low_s16(vb)));
    NEED(wide[0] == 2 * 32767 + 10 && wide[1] == 65536 + 10 && wide[2] == 40010 && wide[3] == -39990);
    int32_t shifted[4];
    const int32_t values[4] = {1 << 30, -7, 7, 100}, counts[4] = {4, -1, -1, 2};
    vst1q_s32(shifted, vqrshlq_s32(vld1q_s32(values), vld1q_s32(counts)));
    NEED(shifted[0] == 2147483647 && shifted[1] == -3 && shifted[2] == 4 && shifted[3] == 400);
    const uint8x16_t bytes = vcntq_u8(vdupq_n_u8(0xf1));
    const float32x4_t f = {1.f, 4.f, 9.f, 16.f};
#ifdef __aarch64__
    NEED(vaddvq_u8(bytes) == 80);
    NEED(vaddvq_f32(vsqrtq_f32(f)) == 10.f && vgetq_lane_f32(vfmaq_f32(f, f, f), 3) == 272.f);
    uint8_t rgb[48], plane[16];
    for (int i = 0; i < 48; ++i) rgb[i] = static_cast<uint8_t>(i);
    vst1q_u8(plane, vld3q_u8(rgb).val[1]);
    NEED(plane[0] == 1 && plane[15] == 46);
    const uint8x16_t table = vqtbl1q_u8(vld1q_u8(rgb), vdupq_n_u8(5));
    NEED(vgetq_lane_u8(table, 9) == 5);
    const float64x2_t odd = {std::nan(""), 1e300};  // AArch64 saturates, and makes 0 of a NaN
    const int64x2_t whole = vcvtq_s64_f64(odd);
    NEED(vgetq_lane_s64(whole, 0) == 0 && vgetq_lane_s64(whole, 1) == INT64_MAX);
#else
    const uint64x2_t eights = vpaddlq_u32(vpaddlq_u16(vpaddlq_u8(bytes)));
    NEED(vgetq_lane_u64(eights, 0) == 40 && vgetq_lane_u64(eights, 1) == 40);
    NEED(vgetq_lane_f32(vmlaq_f32(f, f, f), 3) == 272.f);
    const float32x2_t pairs = vpadd_f32(vget_low_f32(f), vget_high_f32(f));
    NEED(vget_lane_f32(pairs, 0) == 5.f && vget_lane_f32(pairs, 1) == 25.f);
    float estimate[4];
    vst1q_f32(estimate, vrecpeq_f32(f));
    NEED(std::fabs(estimate[1] - 0.25f) < 0.002f && std::fabs(estimate[3] - 0.0625f) < 0.0005f);
    uint8_t rgb[48], plane[16];
    for (int i = 0; i < 48; ++i) rgb[i] = static_cast<uint8_t>(i);
    vst1q_u8(plane, vld3q_u8(rgb).val[1]);
    NEED(plane[0] == 1 && plane[15] == 46);
    const uint8x8_t table = vtbl2_u8(vld2_u8(rgb), vdup_n_u8(9));  // the second register's second byte: 3
    NEED(vget_lane_u8(table, 4) == 3);
    float32x4_t odd = {std::nanf(""), 1e30f, -1e30f, -2.75f};  // saturates, and makes 0 of a NaN
    __asm__("" : "+w"(odd));  // by the processor: C++ does not define it, so the compiler may give anything
    int32_t whole[4];
    vst1q_s32(whole, vcvtq_s32_f32(odd));
    NEED(whole[0] == 0 && whole[1] == INT32_MAX && whole[2] == INT32_MIN && whole[3] == -2);
    // The scalar unit: single and double registers that overlap, and a compare's flags.
    volatile double third = 1.0 / 3, big = 1e10, none = std::nan("");
    NEED(static_cast<float>(third) == 0.33333334f && !(none < third) && !(none > third) && third < big);
#endif
    return kOk;
}

// ------------------------------------------------------------------ the system
std::string files(const std::string& directory) {
    const std::string path = directory + "/file שלום.bin";
    const int fd = open(path.c_str(), O_CREAT | O_TRUNC | O_RDWR | O_CLOEXEC, 0600);
    NEED(fd >= 0);
    std::vector<uint32_t> data(5000);
    for (size_t i = 0; i < data.size(); ++i) data[i] = static_cast<uint32_t>(i * 2654435761u);
    NEED(write(fd, data.data(), 20000) == 20000 && lseek(fd, 0, SEEK_CUR) == 20000);
    struct stat status {};
    NEED(fstat(fd, &status) == 0 && status.st_size == 20000 && S_ISREG(status.st_mode));
    auto* mapped = static_cast<uint32_t*>(mmap(nullptr, 20000, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
    NEED(mapped != MAP_FAILED && mapped[4999] == data[4999]);
    mapped[1] = 99;
    NEED(msync(mapped, 20000, MS_SYNC) == 0 && munmap(mapped, 20000) == 0);
    uint32_t back = 0;
    NEED(pread(fd, &back, 4, 4) == 4 && back == 99);
    close(fd);
    NEED(unlink(path.c_str()) == 0 && access(path.c_str(), F_OK) == -1 && errno == ENOENT);
    char cwd[256];
    const int root = open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    NEED(getcwd(cwd, sizeof cwd) && std::string(cwd) == "/" && root >= 0);
    NEED(mkdir((directory + "/inner").c_str(), 0700) == 0 && chdir((directory + "/inner/../inner").c_str()) == 0);
    const int inside = open("here", O_CREAT | O_WRONLY | O_CLOEXEC, 0600);
    NEED(getcwd(cwd, sizeof cwd) && directory + "/inner" == cwd && inside >= 0 && access((directory + "/inner/here").c_str(), F_OK) == 0);
    close(inside);
    NEED(chdir("here") == -1 && errno == ENOTDIR && chdir("nowhere") == -1 && errno == ENOENT && unlink("here") == 0);
    NEED(fchdir(root) == 0 && getcwd(cwd, sizeof cwd) && std::string(cwd) == "/" && rmdir((directory + "/inner").c_str()) == 0);
    close(root);
    struct utsname name {};
    NEED(uname(&name) == 0 && std::string(name.machine) == MACHINE);
    return kOk;
}
std::string sockets() {
    const int server = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length = sizeof address;
    NEED(server >= 0 && bind(server, reinterpret_cast<sockaddr*>(&address), length) == 0 && listen(server, 1) == 0);
    NEED(getsockname(server, reinterpret_cast<sockaddr*>(&address), &length) == 0);
    std::thread client([&] {
        const int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof address) == 0) {
            send(fd, "hello", 5, 0);
            char reply[6] = {};
            if (recv(fd, reply, 5, MSG_WAITALL) == 5 && !strcmp(reply, "HELLO")) send(fd, "!", 1, 0);
        }
        close(fd);
    });
    const int epoll = epoll_create1(EPOLL_CLOEXEC);
    epoll_event event{};
    event.events = EPOLLIN;
    event.data.u64 = 0x123456789abcdefULL;
    int peer = -1;
    char text[8] = {};
    bool good = epoll_ctl(epoll, EPOLL_CTL_ADD, server, &event) == 0;
    epoll_event seen{};
    good = good && epoll_wait(epoll, &seen, 1, 20000) == 1 && seen.data.u64 == 0x123456789abcdefULL;
    if (good) peer = accept4(server, nullptr, nullptr, SOCK_CLOEXEC);
    good = good && peer >= 0 && recv(peer, text, 5, MSG_WAITALL) == 5 && !strcmp(text, "hello") && send(peer, "HELLO", 5, 0) == 5;
    pollfd ready{peer, POLLIN, 0};
    good = good && poll(&ready, 1, 20000) == 1 && recv(peer, text, 1, 0) == 1 && text[0] == '!';
    shutdown(server, SHUT_RDWR);
    close(server);
    client.join();
    close(peer);
    close(epoll);
    NEED(good);
    return kOk;
}

// ------------------------------------------------------------------ signals and code made at run time
sigjmp_buf g_jump;
volatile sig_atomic_t g_signals;
uintptr_t g_fault, g_pc;
#ifdef __aarch64__
uint64_t program_counter(const ucontext_t* context) { return context->uc_mcontext.pc; }
void loaded(ucontext_t* context, uint64_t value) {  // the load's result, and on to the next instruction
    context->uc_mcontext.regs[0] = value;
    context->uc_mcontext.pc += 4;
}
#else
uint64_t program_counter(const ucontext_t* context) { return context->uc_mcontext.arm_pc; }
void loaded(ucontext_t* context, uint64_t value) {
    context->uc_mcontext.arm_r0 = static_cast<unsigned long>(value);
    context->uc_mcontext.arm_pc += 4;
}
#endif
void jump_away(int, siginfo_t* info, void* context) {
    g_fault = reinterpret_cast<uintptr_t>(info->si_addr);
    g_pc = static_cast<uintptr_t>(program_counter(static_cast<ucontext_t*>(context)));
    siglongjmp(g_jump, 1);
}
void step_over(int, siginfo_t* info, void* context) {  // as a null check of a virtual machine does
    g_signals = g_signals + 1;
    g_fault = reinterpret_cast<uintptr_t>(info->si_addr);
    loaded(static_cast<ucontext_t*>(context), 1234);
}
#ifdef __aarch64__
__attribute__((noinline)) uint64_t load(uint64_t address) {
    register uint64_t x0 __asm__("x0") = address;
    __asm__ volatile("ldr x0, [x0]" : "+r"(x0) : : "memory");
    return x0;
}
#else
__attribute__((noinline, target("arm"))) uint64_t load(uint64_t address) {
    register uint32_t r0 __asm__("r0") = static_cast<uint32_t>(address);
    __asm__ volatile("ldr r0, [r0]" : "+r"(r0) : : "memory");
    return r0;
}
#endif
std::string signals() {
    struct sigaction action {}, old {};
    action.sa_flags = SA_SIGINFO;
    action.sa_sigaction = jump_away;
    NEED(sigaction(SIGSEGV, &action, &old) == 0);
    if (!sigsetjmp(g_jump, 1)) {
        load(0x18);
        NEED(false);
    }
    NEED(g_fault == 0x18 && g_pc - reinterpret_cast<uintptr_t>(&load) < 64);
    action.sa_sigaction = step_over;
    sigaction(SIGSEGV, &action, nullptr);
    void* none = mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    NEED(load(reinterpret_cast<uint64_t>(none) + 8) == 1234 && g_signals == 1 && g_fault == reinterpret_cast<uintptr_t>(none) + 8);
    munmap(none, 4096);
    NEED(sigaction(SIGSEGV, &old, nullptr) == 0);
    // A POSIX timer: bionic's own thread waits for its signal and calls back.
    static std::atomic<int> ticks;
    ticks = 0;
    sigevent event{};
    event.sigev_notify = SIGEV_THREAD;
    event.sigev_value.sival_int = 5;
    event.sigev_notify_function = [](sigval value) { ticks += value.sival_int; };
    timer_t timer{};
    NEED(timer_create(CLOCK_MONOTONIC, &event, &timer) == 0);
    itimerspec every{{0, 5000000}, {0, 5000000}}, left{};
    NEED(timer_settime(timer, 0, &every, nullptr) == 0);
    for (int i = 0; i < 400 && ticks < 15; ++i) usleep(5000);
    NEED(ticks >= 15 && timer_gettime(timer, &left) == 0 && left.it_interval.tv_nsec == 5000000 && timer_delete(timer) == 0);
    // A timer whose signal is for the process (GHC's run-time system): some thread runs the handler.
    static std::atomic<int> alarms;
    alarms = 0;
    action.sa_sigaction = [](int number, siginfo_t* info, void*) {
        if (number == SIGVTALRM && info->si_code == SI_TIMER && info->si_value.sival_int == 7) ++alarms;
    };
    NEED(sigaction(SIGVTALRM, &action, &old) == 0);
    event = {};
    event.sigev_notify = SIGEV_SIGNAL;
    event.sigev_signo = SIGVTALRM;
    event.sigev_value.sival_int = 7;
    NEED(timer_create(CLOCK_MONOTONIC, &event, &timer) == 0 && timer_settime(timer, 0, &every, nullptr) == 0);
    for (int i = 0; i < 400 && alarms < 3; ++i) usleep(5000);
    NEED(alarms >= 3 && timer_delete(timer) == 0);
    usleep(20000);  // a signal already on its way
    NEED(sigaction(SIGVTALRM, &old, nullptr) == 0);
    // The CPU time of a thread and of the process by their own clocks.
    clockid_t clock = 0;
    timespec used{};
    NEED(pthread_getcpuclockid(pthread_self(), &clock) == 0 && clock_gettime(clock, &used) == 0);
    NEED(clock_getcpuclockid(0, &clock) == 0 && clock_gettime(clock, &used) == 0 && used.tv_sec * 1000000000LL + used.tv_nsec > 0);
    return kOk;
}
std::string code() {
    auto* page = static_cast<uint32_t*>(mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    NEED(page != MAP_FAILED);
    for (int value = 1; value <= 3; ++value) {  // the same place, other code
        NEED(mprotect(page, 4096, PROT_READ | PROT_WRITE) == 0);
#ifdef __aarch64__
        page[0] = 0x91000000u | static_cast<uint32_t>(value) << 10;  // add x0, x0, #value
        page[1] = 0xd65f03c0u;                                      // ret
#else
        page[0] = 0xe2800000u | static_cast<uint32_t>(value);  // add r0, r0, #value
        page[1] = 0xe12fff1eu;                                // bx lr
#endif
        __builtin___clear_cache(reinterpret_cast<char*>(page), reinterpret_cast<char*>(page + 2));
        NEED(mprotect(page, 4096, PROT_READ | PROT_EXEC) == 0);
        NEED(reinterpret_cast<long (*)(long)>(page)(40) == 40 + value);
    }
    munmap(page, 4096);
    return kOk;
}
std::string libraries() {
    void* math = dlopen("libm.so", RTLD_NOW);
    NEED(math);
    auto cosine = reinterpret_cast<double (*)(double)>(dlsym(math, "cos"));
    NEED(cosine && cosine(0.0) == 1.0);
    dlclose(math);
    Dl_info info{};
    NEED(dladdr(reinterpret_cast<void*>(&libraries), &info) && strstr(info.dli_fname, "libarmapp.so"));
    NEED(!dlopen("libmissing.so", RTLD_NOW) && dlerror());
    int values[6] = {5, 3, 9, 1, 7, 2};  // a system library that calls back
    qsort(values, 6, sizeof(int), [](const void* a, const void* b) { return *static_cast<const int*>(a) - *static_cast<const int*>(b); });
    NEED(values[0] == 1 && values[5] == 9);
    return kOk;
}

// ------------------------------------------------------------------ sound: the queue calls back on a thread of the system
std::string sound() {
    SLObjectItf object = nullptr, mix = nullptr, player = nullptr;
    SLEngineItf engine = nullptr;
    NEED(slCreateEngine(&object, 0, nullptr, 0, nullptr, nullptr) == SL_RESULT_SUCCESS);
    NEED((*object)->Realize(object, SL_BOOLEAN_FALSE) == SL_RESULT_SUCCESS && (*object)->GetInterface(object, SL_IID_ENGINE, &engine) == SL_RESULT_SUCCESS);
    NEED((*engine)->CreateOutputMix(engine, &mix, 0, nullptr, nullptr) == SL_RESULT_SUCCESS && (*mix)->Realize(mix, SL_BOOLEAN_FALSE) == SL_RESULT_SUCCESS);
    SLDataLocator_AndroidSimpleBufferQueue queue_locator{SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, 2};
    SLDataFormat_PCM format{SL_DATAFORMAT_PCM, 1, SL_SAMPLINGRATE_48, SL_PCMSAMPLEFORMAT_FIXED_16, SL_PCMSAMPLEFORMAT_FIXED_16, SL_SPEAKER_FRONT_CENTER, SL_BYTEORDER_LITTLEENDIAN};
    SLDataSource source{&queue_locator, &format};
    SLDataLocator_OutputMix mix_locator{SL_DATALOCATOR_OUTPUTMIX, mix};
    SLDataSink sink{&mix_locator, nullptr};
    const SLInterfaceID ids[1] = {SL_IID_ANDROIDSIMPLEBUFFERQUEUE};
    const SLboolean required[1] = {SL_BOOLEAN_TRUE};
    NEED((*engine)->CreateAudioPlayer(engine, &player, &source, &sink, 1, ids, required) == SL_RESULT_SUCCESS && (*player)->Realize(player, SL_BOOLEAN_FALSE) == SL_RESULT_SUCCESS);
    SLPlayItf play = nullptr;
    SLAndroidSimpleBufferQueueItf queue = nullptr;
    NEED((*player)->GetInterface(player, SL_IID_PLAY, &play) == SL_RESULT_SUCCESS && (*player)->GetInterface(player, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, &queue) == SL_RESULT_SUCCESS);
    static std::atomic<int> played;
    static int16_t silence[960];
    played = 0;
    (*queue)->RegisterCallback(queue, [](SLAndroidSimpleBufferQueueItf from, void*) {
        if (++played < 5) (*from)->Enqueue(from, silence, sizeof silence);
    }, nullptr);
    (*queue)->Enqueue(queue, silence, sizeof silence);
    (*play)->SetPlayState(play, SL_PLAYSTATE_PLAYING);
    for (int i = 0; i < 200 && played < 5; ++i) usleep(50000);
    (*play)->SetPlayState(play, SL_PLAYSTATE_STOPPED);
    (*player)->Destroy(player);
    (*mix)->Destroy(mix);
    (*object)->Destroy(object);
    NEED(played == 5);
    return kOk;
}
std::string asset(JNIEnv* env, jobject assets) {
    AAsset* file = AAssetManager_open(AAssetManager_fromJava(env, assets), "greeting.txt", AASSET_MODE_BUFFER);
    NEED(file && AAsset_getLength64(file) == 11 && !memcmp(AAsset_getBuffer(file), "arm64 asset", 11));
    AAsset_close(file);
    return kOk;
}

// ------------------------------------------------------------------ the picture
GLuint g_program;
std::atomic<uint32_t> g_colour{0x0000ff};
int g_width, g_height;
GLuint shader(GLenum type, const char* source) {
    const GLuint id = glCreateShader(type);
    glShaderSource(id, 1, &source, nullptr);
    glCompileShader(id);
    return id;
}

double registered(JNIEnv*, jobject, jint a, jdouble b, jlong c, jfloat d, jstring) { return a + b + static_cast<double>(c) + d + 5; }
}  // namespace

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*) {
    g_vm = vm;
    JNIEnv* env;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
    const JNINativeMethod methods[] = {{"registered", "(IDJFLjava/lang/String;)D", reinterpret_cast<void*>(registered)}};
    if (env->RegisterNatives(env->FindClass("com/androdos/armapp/MainActivity"), methods, 1) != JNI_OK) return JNI_ERR;
    __android_log_print(ANDROID_LOG_INFO, "armapp", "loaded %s %.2f %s", ABI, 0.25, "ok");
    return JNI_VERSION_1_6;
}

#define ARM(type, name) extern "C" JNIEXPORT type JNICALL Java_com_androdos_armapp_MainActivity_##name
ARM(jlong, mixed)(JNIEnv* env, jclass, jbyte a, jshort b, jchar c, jboolean d, jint e, jlong f, jfloat g, jdouble h, jstring i, jobject j, jint k,
                  jlong l, jfloat m, jdouble n, jfloat o, jdouble p, jfloat q, jdouble r, jfloat s, jdouble t, jbyte u, jboolean v, jintArray w) {
    if (a != -3) return 101;
    if (b != -300) return 102;
    if (c != 0x5e9) return 103;
    if (!d) return 104;
    if (e != 1 << 30) return 105;
    if (f != -5LL * (1LL << 40)) return 106;
    if (g != 1.5f || h != -2.25) return 107;
    const char* text = env->GetStringUTFChars(i, nullptr);
    const bool same = !strcmp(text, "אב");
    env->ReleaseStringUTFChars(i, text);
    if (!same) return 109;
    if (!j || env->GetObjectRefType(j) != JNILocalRefType) return 110;
    if (k != 11 || l != 12) return 111;
    if (m != 0.5f || n != 0.25 || o != 3.5f || p != 4.5 || q != 5.5f || r != 6.5 || s != 7.5f || t != 8.5) return 112;
    if (u != 9 || v) return 120;
    return env->GetArrayLength(w) == 3 ? 1 : 121;
}
ARM(jstring, abi)(JNIEnv* env, jclass) { return env->NewStringUTF(ABI); }
ARM(jbyte, returnsByte)(JNIEnv*, jclass) { return -7; }
ARM(jshort, returnsShort)(JNIEnv*, jclass) { return -700; }
ARM(jchar, returnsChar)(JNIEnv*, jclass) { return 0x5e7; }
ARM(jboolean, returnsBoolean)(JNIEnv*, jclass) { return JNI_TRUE; }
ARM(jfloat, returnsFloat)(JNIEnv*, jclass) { return 1.25f; }
ARM(jdouble, returnsDouble)(JNIEnv*, jclass) { return -1e300; }
ARM(jstring, returnsString)(JNIEnv* env, jclass) { return env->NewStringUTF("חזרה"); }
ARM(void, fill)(JNIEnv* env, jclass, jobject buffer) {
    auto* data = static_cast<uint8_t*>(env->GetDirectBufferAddress(buffer));
    const uint64_t whole = 0x1122334455667788;
    const double real = 2.5;
    memcpy(data, &whole, 8);
    memcpy(data + 8, &real, 8);
}
ARM(jint, paint)(JNIEnv* env, jclass, jobject bitmap) {
    AndroidBitmapInfo info;
    void* pixels;
    if (AndroidBitmap_getInfo(env, bitmap, &info) || info.width != 16 || info.height != 8) return -100;
    // As Chromium does: this thread's JNIEnv has a copy of its table, with a function of the app's own.
    static JNINativeInterface copy;
    const JNINativeInterface* own = env->functions;
    copy = *own;
    env->functions = &copy;
    const int locked = AndroidBitmap_lockPixels(env, bitmap, &pixels);
    env->functions = own;
    if (locked) return locked;
    for (uint32_t y = 0; y < info.height; ++y)
        for (uint32_t x = 0; x < info.width; ++x) reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(pixels) + y * info.stride)[x] = 0xff20140a;
    return AndroidBitmap_unlockPixels(env, bitmap);
}
ARM(void, throwing)(JNIEnv* env, jclass, jint value) {
    env->ThrowNew(env->FindClass("java/lang/IllegalStateException"), ("from native code " + std::to_string(value)).c_str());
}
ARM(void, check)(JNIEnv* env, jclass, jobject activity, jstring report, jstring directory, jobject assets) {
    const char* path = env->GetStringUTFChars(report, nullptr);
    g_report = path;
    env->ReleaseStringUTFChars(report, path);
    path = env->GetStringUTFChars(directory, nullptr);
    const std::string cache = path;
    env->ReleaseStringUTFChars(directory, path);
    const std::pair<const char*, std::function<std::string()>> checks[] = {
        {"jni_calls", [&] { return jni_calls(env, activity); }}, {"jni_threads", [&] { return jni_threads(env, activity); }},
        {"cpp", cpp}, {"threads", threads}, {"atomics", atomics}, {"neon", neon}, {"files", [&] { return files(cache); }}, {"sockets", sockets},
        {"signals", signals},
        {"stop_threads", [] { return right(stop_threads()); }},
        {"java_threads", [&] {
            jclass own = env->GetObjectClass(activity);
            auto wrong = static_cast<jstring>(env->CallStaticObjectMethod(own, env->GetStaticMethodID(own, "javaThreads", "()Ljava/lang/String;")));
            if (!wrong) return right("");
            const char* text = env->GetStringUTFChars(wrong, nullptr);
            const std::string said = text;
            env->ReleaseStringUTFChars(wrong, text);
            return right(said.c_str());
        }}, {"own_pages", [] { return right(own_pages()); }}, {"seals", [] { return right(seals()); }}, {"reserved_address", [] { return right(reserved_address()); }}, {"code", code}, {"libraries", libraries}, {"asset", [&] { return asset(env, assets); }}, {"sound", sound}};
    for (const auto& [name, run] : checks) say(name, "%s", run().c_str());
}
ARM(jstring, prepareJavaThreads)(JNIEnv* env, jclass) { const char* wrong = jt_prepare(); return wrong[0] ? env->NewStringUTF(wrong) : nullptr; }
ARM(void, javaThread)(JNIEnv*, jclass, jint index) { jt_thread(index); }
ARM(jstring, stopJavaThreads)(JNIEnv* env, jclass) { const char* wrong = jt_stop(); return wrong[0] ? env->NewStringUTF(wrong) : nullptr; }
ARM(jstring, javaThreadsEnded)(JNIEnv* env, jclass) { const char* wrong = jt_ended(); return wrong[0] ? env->NewStringUTF(wrong) : nullptr; }
ARM(jstring, createPicture)(JNIEnv* env, jclass) {
    g_program = glCreateProgram();
    glAttachShader(g_program, shader(GL_VERTEX_SHADER, "attribute vec2 at; varying vec2 v; void main() { v = at; gl_Position = vec4(at, 0.0, 1.0); }"));
    glAttachShader(g_program, shader(GL_FRAGMENT_SHADER, "precision mediump float; varying vec2 v; uniform vec3 colour; void main() { gl_FragColor = vec4(v.y > 0.0 ? colour : vec3(0.0), 1.0); }"));
    glBindAttribLocation(g_program, 0, "at");
    glLinkProgram(g_program);
    GLint linked = 0;
    glGetProgramiv(g_program, GL_LINK_STATUS, &linked);
    char log[300] = "ok";
    if (!linked) glGetProgramInfoLog(g_program, sizeof log, nullptr, log);
    return env->NewStringUTF(log);
}
ARM(void, resize)(JNIEnv*, jclass, jint width, jint height) {
    g_width = width;
    g_height = height;
    glViewport(0, 0, width, height);
}
ARM(void, colour)(JNIEnv*, jclass, jfloat red, jfloat green, jfloat blue) {
    g_colour = static_cast<uint32_t>(red * 255) << 16 | static_cast<uint32_t>(green * 255) << 8 | static_cast<uint32_t>(blue * 255);
}
ARM(jstring, draw)(JNIEnv* env, jclass) {
    static const GLfloat corners[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    const uint32_t colour = g_colour;
    glClearColor(1, 1, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(g_program);
    glUniform3f(glGetUniformLocation(g_program, "colour"), static_cast<float>(colour >> 16 & 255) / 255, static_cast<float>(colour >> 8 & 255) / 255, static_cast<float>(colour & 255) / 255);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, corners);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    uint8_t up[4] = {}, down[4] = {};
    glReadPixels(g_width / 2, g_height * 3 / 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, up);
    glReadPixels(g_width / 2, g_height / 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, down);
    char seen[100];
    snprintf(seen, sizeof seen, "%02x%02x%02x %02x%02x%02x error %x", up[0], up[1], up[2], down[0], down[1], down[2], glGetError());
    return env->NewStringUTF(!strcmp(seen, "0000ff 000000 error 0") ? "ok" : seen);
}
namespace {
__attribute__((noinline)) void write_to(volatile int* address) { *address = 1; }
}
ARM(void, crash)(JNIEnv*, jclass, jlong address) { write_to(reinterpret_cast<int*>(static_cast<uintptr_t>(address))); }
