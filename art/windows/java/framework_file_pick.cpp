// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// com.androdos.host.HostWindowsFiles natives: the app's side of Windows' Open
// dialog (art/framework/ACTIVITY-HOST.md, "Files of the Windows user"). The
// engine gave the app two events (ANDRODOS_FILE_PICK=<request>,<done>,<engine
// pid>, engine/src/file_pick.cpp): the app may only signal the request and
// wait for the answer. It sends no data; the engine shows the dialog as the
// user, copies the chosen file into /data/picked/<n>/ and writes
// /data/picked/result.txt, which the Java side reads.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <cstdlib>
#include <cwchar>

namespace {
struct Channel {
    HANDLE request = nullptr, done = nullptr;
    DWORD engine = 0;
};

// Three decimal numbers; anything else means no channel (tests, older engines).
bool parse(const wchar_t* text, unsigned long long (&values)[3]) {
    const wchar_t* at = text;
    for (int i = 0; i < 3; ++i) {
        if (*at < L'0' || *at > L'9') return false;
        wchar_t* end = nullptr;
        values[i] = std::wcstoull(at, &end, 10);
        if (end == at || end - at > 20) return false;
        at = end;
        if (i < 2) {
            if (*at != L',') return false;
            ++at;
        }
    }
    return *at == L'\0';
}

// AllowSetForegroundWindow from user32.dll (this unit is built with NOUSER),
// loaded from System32 on first use, like the keystore's crypt32.dll.
void allow_foreground(DWORD process) {
    using Allow = BOOL(WINAPI*)(DWORD);
    static const Allow allow = [] {
        HMODULE module = LoadLibraryExW(L"user32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return module ? reinterpret_cast<Allow>(reinterpret_cast<void*>(GetProcAddress(module, "AllowSetForegroundWindow"))) : nullptr;
    }();
    if (allow) allow(process);
}

const Channel& channel() {
    static const Channel value = [] {
        Channel c{};
        wchar_t text[80]{};
        const DWORD length = GetEnvironmentVariableW(L"ANDRODOS_FILE_PICK", text, 80);
        unsigned long long numbers[3]{};
        if (length == 0 || length >= 80 || !parse(text, numbers) || numbers[0] == 0 || numbers[1] == 0) return c;
        c.request = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(numbers[0]));
        c.done = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(numbers[1]));
        c.engine = static_cast<DWORD>(numbers[2]);
        return c;
    }();
    return value;
}

// static boolean available()
jboolean files_available(JNIEnv*, jclass) {
    return channel().request ? JNI_TRUE : JNI_FALSE;
}

// static int pick(): 1 when the engine answered (the dialog closed), 0 when
// there is no channel, -1 when signalling or waiting failed. Blocks until the
// user closes the dialog: the Java side calls it off the main thread.
jint files_pick(JNIEnv*, jclass) {
    const Channel& c = channel();
    if (!c.request) return 0;
    // The app's window is in front; let the engine's dialog come in front of it.
    if (c.engine) allow_foreground(c.engine);
    if (!SetEvent(c.request)) return -1;
    return WaitForSingleObject(c.done, INFINITE) == WAIT_OBJECT_0 ? 1 : -1;
}

JNINativeMethod files_methods[] = {
    MAKE_JNI_NATIVE_METHOD("available", "()Z", files_available),
    MAKE_JNI_NATIVE_METHOD("pick", "()I", files_pick),
};
}  // namespace

// Registered by the activity host (framework_activity.cpp) with the host jar's other natives.
bool AndroDosRegisterHostWindowsFiles(JNIEnv* env) {
    auto type = env->FindClass("com/androdos/host/HostWindowsFiles");
    if (!type) return false;
    const bool okay = env->RegisterNatives(type, files_methods, sizeof(files_methods) / sizeof(files_methods[0])) == JNI_OK;
    env->DeleteLocalRef(type);
    return okay && !env->ExceptionCheck();
}
