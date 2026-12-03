#pragma once
// ART quick code and Android JNI use the x86-64 System V convention. Hosted
// Windows C++ and Win32 APIs keep their normal Microsoft convention.
#if defined(_WIN32) && defined(__x86_64__)
#define ART_RUNTIME_ABI __attribute__((sysv_abi))
#ifdef __cplusplus
#include <utility>
namespace art::windows {
template<auto Function, class = decltype(Function)> struct SysVBridge;
template<auto Function, class Result, class... Args>
struct SysVBridge<Function, Result (*)(Args...)> {
    static ART_RUNTIME_ABI __attribute__((noinline)) Result Call(Args... args) {
        return Function(std::forward<Args>(args)...);
    }
    static constexpr auto pointer=&Call;
};
template<auto Function, class Result, class... Args>
struct SysVBridge<Function, Result (*)(Args...) noexcept> {
    static ART_RUNTIME_ABI __attribute__((noinline)) Result Call(Args... args) noexcept {
        return Function(std::forward<Args>(args)...);
    }
    static constexpr auto pointer=&Call;
};
template<auto Function, class Result, class... Args>
struct SysVBridge<Function, Result (ART_RUNTIME_ABI *)(Args...)> {
    static constexpr auto pointer=Function;
};
template<auto Function, class Result, class... Args>
struct SysVBridge<Function, Result (ART_RUNTIME_ABI *)(Args...) noexcept> {
    static constexpr auto pointer=Function;
};
template<auto Function, class Method>
constexpr Method HostedNativeMethod(Method checked) {
    checked.fnPtr=reinterpret_cast<void*>(SysVBridge<Function>::pointer);
    return checked;
}
}
#endif
#else
#define ART_RUNTIME_ABI
#endif
