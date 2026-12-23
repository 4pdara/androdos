// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// com.androdos.host.HostDesktop natives: the app's side of what it asks of
// the Windows user's desktop (art/framework/ACTIVITY-HOST.md, "The Windows
// user's desktop"): ANDRODOS_DESKTOP=<requests>,<answers>,<engine pid>, one
// line written, one line read (engine/src/desktop_request.cpp). HostChannel's
// natives are the pipes the engine makes for notifications and the clipboard
// (engine/src/app_channel.h): each message is its length in 4 bytes and itself.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string>
#include <vector>

namespace {
struct Channel { HANDLE requests = nullptr, answers = nullptr; DWORD engine = 0; };

const Channel& channel() {
    static const Channel value = [] {
        Channel c{};
        wchar_t text[80]{};
        const DWORD length = GetEnvironmentVariableW(L"ANDRODOS_DESKTOP", text, 80);
        unsigned long long requests = 0, answers = 0, engine = 0;
        wchar_t end = 0;
        if (length == 0 || length >= 80 || swscanf(text, L"%llu,%llu,%llu%lc", &requests, &answers, &engine, &end) != 3 || !requests || !answers) return c;
        c.requests = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(requests));
        c.answers = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(answers));
        c.engine = static_cast<DWORD>(engine);
        return c;
    }();
    return value;
}

// AllowSetForegroundWindow (this unit is built with NOUSER).
void allow_foreground(DWORD process) {
    using Allow = BOOL(WINAPI*)(DWORD);
    static const Allow allow = [] {
        HMODULE module = LoadLibraryExW(L"user32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return module ? reinterpret_cast<Allow>(reinterpret_cast<void*>(GetProcAddress(module, "AllowSetForegroundWindow"))) : nullptr;
    }();
    if (allow && process) allow(process);
}

// static boolean available()
jboolean desktop_available(JNIEnv*, jclass) { return channel().requests ? JNI_TRUE : JNI_FALSE; }

// static void allowForeground(): Windows opens a window of another process
// behind this one's otherwise. Only the process the user works with can allow it.
void desktop_allow_foreground(JNIEnv*, jclass) { allow_foreground(static_cast<DWORD>(-1)); }  // ASFW_ANY: the process may not have started yet

// static byte[] request(byte[] line): the engine's answer to one line (UTF-8,
// without its end), or null. Waits for the user when the engine asks them.
jbyteArray desktop_request(JNIEnv* env, jclass, jbyteArray line) {
    const Channel& c = channel();
    if (!c.requests || !line) return nullptr;
    std::string text(static_cast<size_t>(env->GetArrayLength(line)), '\0');
    env->GetByteArrayRegion(line, 0, static_cast<jsize>(text.size()), reinterpret_cast<jbyte*>(text.data()));
    if (text.find('\n') != std::string::npos) return nullptr;
    text += '\n';
    std::string answer;
    {
        static std::mutex& turn = *new std::mutex;
        std::lock_guard<std::mutex> hold(turn);
        allow_foreground(c.engine);
        DWORD count = 0;
        if (!WriteFile(c.requests, text.data(), static_cast<DWORD>(text.size()), &count, nullptr) || count != text.size()) return nullptr;
        for (char next = 0; answer.size() < 8192;) {
            if (!ReadFile(c.answers, &next, 1, &count, nullptr) || count != 1) return nullptr;
            if (next == '\n') break;
            answer += next;
        }
    }
    auto result = env->NewByteArray(static_cast<jsize>(answer.size()));
    if (result) env->SetByteArrayRegion(result, 0, static_cast<jsize>(answer.size()), reinterpret_cast<const jbyte*>(answer.data()));
    return result;
}

// static int adopt(long handle, boolean writable, boolean append): a
// descriptor of libcore's table for a file handle the engine gave this
// process (closed when it cannot be one: -1).
jint desktop_adopt(JNIEnv*, jclass, jlong handle, jboolean writable, jboolean append) {
    using Adopt = jint (*)(HANDLE, jint, jint);
    static const Adopt adopt = [] {
        HMODULE javacore = GetModuleHandleW(L"libjavacore.so");
        return javacore ? reinterpret_cast<Adopt>(reinterpret_cast<void*>(GetProcAddress(javacore, "AndroDosGuestAdoptFile"))) : nullptr;
    }();
    const HANDLE file = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(handle));
    if (!adopt) {
        CloseHandle(file);
        return -1;
    }
    return adopt(file, writable, append);
}

bool read_all(HANDLE pipe, char* bytes, size_t size) {
    for (DWORD count = 0; size; bytes += count, size -= count)
        if (!ReadFile(pipe, bytes, static_cast<DWORD>(size), &count, nullptr) || count == 0) return false;
    return true;
}

// static byte[] receive(long pipe): the engine's next message; null when the pipe ended.
jbyteArray channel_receive(JNIEnv* env, jclass, jlong pipe) {
    const HANDLE from = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(pipe));
    uint32_t size = 0;
    if (!read_all(from, reinterpret_cast<char*>(&size), sizeof(size)) || size > 16 * 1024 * 1024) return nullptr;
    std::string message(size, '\0');
    if (!read_all(from, message.data(), size)) return nullptr;
    auto result = env->NewByteArray(static_cast<jsize>(size));
    if (result) env->SetByteArrayRegion(result, 0, static_cast<jsize>(size), reinterpret_cast<const jbyte*>(message.data()));
    return result;
}

// static boolean send(long pipe, byte[] message)
jboolean channel_send(JNIEnv* env, jclass, jlong pipe, jbyteArray message) {
    if (!message) return JNI_FALSE;
    const uint32_t size = static_cast<uint32_t>(env->GetArrayLength(message));
    std::string bytes(sizeof(size) + size, '\0');
    memcpy(bytes.data(), &size, sizeof(size));
    env->GetByteArrayRegion(message, 0, static_cast<jsize>(size), reinterpret_cast<jbyte*>(bytes.data() + sizeof(size)));
    DWORD count = 0;
    return WriteFile(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(pipe)), bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr) &&
        count == bytes.size();
}

JNINativeMethod channel_methods[] = {
    MAKE_JNI_NATIVE_METHOD("receive", "(J)[B", channel_receive),
    MAKE_JNI_NATIVE_METHOD("send", "(J[B)Z", channel_send),
};

JNINativeMethod desktop_methods[] = {
    MAKE_JNI_NATIVE_METHOD("available", "()Z", desktop_available),
    MAKE_JNI_NATIVE_METHOD("request", "([B)[B", desktop_request),
    MAKE_JNI_NATIVE_METHOD("allowForeground", "()V", desktop_allow_foreground),
    MAKE_JNI_NATIVE_METHOD("adopt", "(JZZ)I", desktop_adopt),
};
}  // namespace

// Registered by the activity host (framework_activity.cpp) with the host jar's other natives.
bool AndroDosRegisterHostDesktop(JNIEnv* env) {
    const auto natives = [env](const char* name, const JNINativeMethod* methods, jint count) {
        auto type = env->FindClass(name);
        if (!type) return false;
        const bool okay = env->RegisterNatives(type, methods, count) == JNI_OK;
        env->DeleteLocalRef(type);
        return okay && !env->ExceptionCheck();
    };
    return natives("com/androdos/host/HostDesktop", desktop_methods, sizeof(desktop_methods) / sizeof(desktop_methods[0])) &&
        natives("com/androdos/host/HostChannel", channel_methods, sizeof(channel_methods) / sizeof(channel_methods[0]));
}
