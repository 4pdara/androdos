// A6 M1/M-a acceptance: compiled code from a Windows dex2oat odex, inside the AppContainer.
//
// The engine stages two copies of the same fixture jar beside the runtime (read-only,
// engine-owned; the app process's "/", so /compiled-fixture.jar, the location dex2oat.exe
// recorded): compiled-fixture.jar with the odex dex2oat.exe wrote, and
// keyless-fixture.jar whose odex lacks the thread-register key. Each is loaded through
// its own PathClassLoader under the boot class loader. The first must run compiled
// (entry point is optimized code inside the executable odex), the second must be refused
// and run interpreted; results are compared with each other and with C++. The compiled
// null dereference and the compiled infinite recursion must raise exceptions that the
// compiled code catches.
#include <jni.h>
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "compiled_introspect.h"
#include "vm_abi.h"

namespace {
// CompiledFixture.checksum(n) in C++, with Java's wrapping arithmetic.
int32_t ReferenceChecksum(int32_t n) {
    std::vector<int32_t> values(static_cast<size_t>(n));
    for (int32_t i = 0; i < n; ++i) values[i] = (i * 31 + 7) % 1013;
    uint64_t sum = 0;
    for (int32_t i = 0; i < n; ++i) {
        sum += static_cast<uint64_t>(static_cast<int64_t>(values[i]) * static_cast<int64_t>(i + 1));
        sum ^= sum >> 13;
    }
    return static_cast<int32_t>(sum & 0x7fffffff) + static_cast<int32_t>(std::to_string(n).size());
}

struct Fixture {
    jclass type = nullptr;
    jmethodID checksum = nullptr, null_check = nullptr, stack_overflow = nullptr, suspend = nullptr;
};
}  // namespace

extern "C" __declspec(dllexport) int AndroDosArtVmRunCompiledTest(const char* boot_classpath,
                                                                  AdrCompiledTestStats* stats) {
    if (!stats || stats->version != ADR_COMPILED_TEST_VERSION || !boot_classpath) return 64;
    *stats = {ADR_COMPILED_TEST_VERSION};
#define CHECK_TEST(condition) do { if (!(condition)) { stats->failure_line = __LINE__; return 1; } } while (false)
    HANDLE token = nullptr;
    CHECK_TEST(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token));
    DWORD contained = 0, bytes = 0;
    const bool token_ok = GetTokenInformation(token, TokenIsAppContainer, &contained, sizeof(contained), &bytes) != FALSE;
    CloseHandle(token);
    CHECK_TEST(token_ok && contained == 1);
    stats->appcontainer = 1;
    // No -Xint: methods with code in an executable odex run compiled; everything
    // else (the boot class path) stays interpreted. No JIT, no image.
    std::vector<std::string> values = {std::string("-Xbootclasspath:") + boot_classpath, "-Xusejit:false",
                                       "-Xnoimage-dex2oat", "-Xms8m", "-Xmx32m"};
    std::vector<JavaVMOption> options;
    for (auto& value : values) options.push_back({value.data(), nullptr});
    JavaVMInitArgs args{};
    args.version = JNI_VERSION_1_6;
    args.nOptions = static_cast<jint>(options.size());
    args.options = options.data();
    args.ignoreUnrecognized = JNI_FALSE;
    JavaVM* vm = nullptr;
    JNIEnv* env = nullptr;
    std::fputs("ANDRODOS_COMPILED_STAGE=JNI_CreateJavaVM\n", stderr);
    std::fflush(stderr);
    CHECK_TEST(JNI_CreateJavaVM(&vm, &env, &args) == JNI_OK && vm && env);
    stats->vm_created = 1;
    auto clear_exception = [&]() {
        if (!env->ExceptionCheck()) return false;
        env->ExceptionDescribe();
        env->ExceptionClear();
        return true;
    };

    // The thread-register key: the runtime refuses the key-less odex, admits the other.
    char reason[512]{};
    CHECK_TEST(!AndroDosOpenOat("/oat/x86_64/keyless-fixture.odex", "/keyless-fixture.jar", reason, sizeof(reason)));
    std::fprintf(stderr, "ANDRODOS_COMPILED_KEYLESS_REFUSAL=%s\n", reason);
    CHECK_TEST(std::strstr(reason, "not compiled for the Windows TEB thread slot") != nullptr);
    stats->keyless_refused = 1;
    reason[0] = '\0';
    CHECK_TEST(AndroDosOpenOat("/oat/x86_64/compiled-fixture.odex", "/compiled-fixture.jar", reason, sizeof(reason)));
    stats->compiled_odex_opened = 1;

    std::fputs("ANDRODOS_COMPILED_STAGE=class-loaders\n", stderr);
    std::fflush(stderr);
    auto boot_type = env->FindClass("java/lang/BootClassLoader");
    CHECK_TEST(!clear_exception() && boot_type);
    auto boot_instance = env->GetStaticMethodID(boot_type, "getInstance", "()Ljava/lang/BootClassLoader;");
    CHECK_TEST(!clear_exception() && boot_instance);
    auto boot = env->CallStaticObjectMethod(boot_type, boot_instance);
    CHECK_TEST(!clear_exception() && boot);
    auto loader_type = env->FindClass("dalvik/system/PathClassLoader");
    CHECK_TEST(!clear_exception() && loader_type);
    auto loader_init = env->GetMethodID(loader_type, "<init>", "(Ljava/lang/String;Ljava/lang/ClassLoader;)V");
    CHECK_TEST(!clear_exception() && loader_init);
    auto load_class = env->GetMethodID(loader_type, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    CHECK_TEST(!clear_exception() && load_class);
    auto name = env->NewStringUTF("com.androdos.compiled.CompiledFixture");
    CHECK_TEST(!clear_exception() && name);
    auto load = [&](const char* path, Fixture* fixture) {
        auto location = env->NewStringUTF(path);
        if (clear_exception() || !location) return false;
        auto loader = env->NewObject(loader_type, loader_init, location, boot);
        if (clear_exception() || !loader) return false;
        fixture->type = static_cast<jclass>(env->CallObjectMethod(loader, load_class, name));
        if (clear_exception() || !fixture->type) return false;
        fixture->checksum = env->GetStaticMethodID(fixture->type, "checksum", "(I)I");
        fixture->null_check = env->GetStaticMethodID(fixture->type, "nullCheck", "()I");
        fixture->stack_overflow = env->GetStaticMethodID(fixture->type, "stackOverflow", "()I");
        fixture->suspend = env->GetStaticMethodID(fixture->type, "suspendUnderCollections", "()I");
        return !clear_exception() && fixture->checksum && fixture->null_check && fixture->stack_overflow &&
               fixture->suspend;
    };
    Fixture compiled, reference;
    CHECK_TEST(load("/compiled-fixture.jar", &compiled));
    CHECK_TEST(load("/keyless-fixture.jar", &reference));
    CHECK_TEST(!env->IsSameObject(compiled.type, reference.type));

    // Values: compiled == interpreted == C++.
    std::fputs("ANDRODOS_COMPILED_STAGE=checksum\n", stderr);
    std::fflush(stderr);
    for (const jint n : {1, 17, 1000, 4096, 65536}) {
        const jint fast = env->CallStaticIntMethod(compiled.type, compiled.checksum, n);
        CHECK_TEST(!clear_exception());
        const jint slow = env->CallStaticIntMethod(reference.type, reference.checksum, n);
        CHECK_TEST(!clear_exception());
        std::fprintf(stderr, "ANDRODOS_COMPILED_CHECKSUM n=%d compiled=%d interpreted=%d reference=%d\n",
                     static_cast<int>(n), static_cast<int>(fast), static_cast<int>(slow),
                     static_cast<int>(ReferenceChecksum(n)));
        CHECK_TEST(fast == slow && fast == ReferenceChecksum(n));
        ++stats->checksum_cases;
    }

    // Implicit null check in compiled code, caught by compiled code.
    std::fputs("ANDRODOS_COMPILED_STAGE=null-pointer\n", stderr);
    std::fflush(stderr);
    CHECK_TEST(env->CallStaticIntMethod(compiled.type, compiled.null_check) == 1 && !clear_exception());
    CHECK_TEST(env->CallStaticIntMethod(reference.type, reference.null_check) == 1 && !clear_exception());
    stats->null_pointer_caught = 1;

    // Suspension of compiled code: 20 collections on another (ART-created) thread can
    // stop this thread only at the compiled loop's suspend check (pTestSuspend).
    std::fputs("ANDRODOS_COMPILED_STAGE=suspend-checks\n", stderr);
    std::fflush(stderr);
    const jint rounds = env->CallStaticIntMethod(compiled.type, compiled.suspend);
    CHECK_TEST(!clear_exception() && rounds > 0);
    stats->suspend_rounds = static_cast<uint64_t>(rounds);
    std::fprintf(stderr, "ANDRODOS_COMPILED_SUSPEND rounds=%d\n", static_cast<int>(rounds));

    // Stack probe in compiled code, caught by compiled code; then the stack use.
    std::fputs("ANDRODOS_COMPILED_STAGE=stack-overflow\n", stderr);
    std::fflush(stderr);
    // The bottom of this thread's stack is zeroed first, so the scan afterwards sees only
    // what the overflow (vectored handler, throw and delivery) wrote there.
    AdrStackUse before{};
    CHECK_TEST(AndroDosStackUse(env, &before, /*clear=*/true));
    const jint depth = env->CallStaticIntMethod(compiled.type, compiled.stack_overflow);
    CHECK_TEST(!clear_exception() && depth > 1000);
    stats->stack_overflow_depth = static_cast<uint64_t>(depth);
    AdrStackUse use{};
    CHECK_TEST(AndroDosStackUse(env, &use, /*clear=*/false));
    CHECK_TEST(use.protected_begin == before.protected_begin);
    // The vectored handler, the throw and the delivery stayed within the overflow gap:
    // nothing below it, in ART's protected region, was written.
    CHECK_TEST(use.lowest_touched >= use.protected_begin + use.protected_bytes);
    stats->protected_bytes = use.protected_bytes;
    stats->reserved_bytes = use.reserved_bytes;
    stats->overflow_headroom_bytes = use.lowest_touched - use.protected_begin;
    stats->stack_threads = use.threads;
    stats->stack_committed_bytes = use.committed_bytes;
    stats->stack_guard_bytes = use.guard_bytes;
    std::fprintf(stderr, "ANDRODOS_COMPILED_STACK depth=%d earlier_use=%llu protected=%llu reserved=%llu headroom=%llu threads=%llu committed=%llu guard=%llu\n",
                 static_cast<int>(depth),
                 static_cast<unsigned long long>(before.lowest_touched - before.protected_begin),
                 static_cast<unsigned long long>(use.protected_bytes),
                 static_cast<unsigned long long>(use.reserved_bytes),
                 static_cast<unsigned long long>(stats->overflow_headroom_bytes),
                 static_cast<unsigned long long>(use.threads), static_cast<unsigned long long>(use.committed_bytes),
                 static_cast<unsigned long long>(use.guard_bytes));
    const jint interpreted_depth = env->CallStaticIntMethod(reference.type, reference.stack_overflow);
    CHECK_TEST(!clear_exception() && interpreted_depth > 0);
    stats->reference_overflow_depth = static_cast<uint64_t>(interpreted_depth);

    // Which code ran: compiled entry points inside the executable odex, with a matching
    // OatQuickMethodHeader, versus the interpreter bridge for the refused odex.
    std::fputs("ANDRODOS_COMPILED_STAGE=entry-points\n", stderr);
    std::fflush(stderr);
    for (const auto& [fixture, is_compiled] : {std::pair{&compiled, true}, std::pair{&reference, false}}) {
        for (jmethodID method : {fixture->checksum, fixture->null_check, fixture->stack_overflow, fixture->suspend}) {
            AdrMethodCode code{};
            CHECK_TEST(AndroDosMethodCode(env, method, &code));
            std::fprintf(stderr, "ANDRODOS_COMPILED_ENTRY compiled=%d entry=0x%llx bridge=%d stub=%d oat_exec=%d in_oat=%d header=%d optimized=%d size=%u\n",
                         is_compiled ? 1 : 0, static_cast<unsigned long long>(code.entry), code.interpreter_bridge,
                         code.resolution_stub, code.oat_executable, code.entry_in_oat, code.header_matches,
                         code.optimized, code.code_size);
            if (is_compiled) {
                CHECK_TEST(code.oat_executable && code.entry_in_oat && code.header_matches && code.optimized &&
                           code.code_size > 0 && !code.interpreter_bridge && !code.resolution_stub);
                ++stats->compiled_methods;
                if (method == fixture->checksum) stats->checksum_code_bytes = code.code_size;
            } else {
                CHECK_TEST(!code.oat_executable && !code.entry_in_oat && code.interpreter_bridge);
                ++stats->reference_interpreted;
            }
        }
    }

    std::fputs("ANDRODOS_COMPILED_STAGE=DestroyJavaVM\n", stderr);
    std::fflush(stderr);
    CHECK_TEST(vm->DestroyJavaVM() == JNI_OK);
    stats->vm_destroyed = 1;
    std::fputs("ANDRODOS_COMPILED_STAGE=complete\n", stderr);
    std::fflush(stderr);
    return 0;
#undef CHECK_TEST
}
