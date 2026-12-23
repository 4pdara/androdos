// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// com.androdos.host.HostBluetoothSource natives: the app's side of the PC's
// Bluetooth (art/framework/BLUETOOTH-HOST.md): ANDRODOS_BLUETOOTH=<commands>,
// <events>, two pipes of the engine's broker (engine/src/bluetooth.cpp). They
// carry whole frames (bluetooth_wire.h) and check their heads; what is in them
// is HostBluetoothSource's. Nothing of it is logged.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <cwchar>
#include <mutex>
#include "../../../engine/src/bluetooth_wire.h"

namespace {
namespace wire = androdos::bluetooth;
struct Channel { HANDLE commands = nullptr, events = nullptr; };

const Channel& channel() {
    static const Channel value = [] {
        Channel c{};
        wchar_t text[64]{};
        const DWORD length = GetEnvironmentVariableW(L"ANDRODOS_BLUETOOTH", text, 64);
        unsigned long long commands = 0, events = 0;
        wchar_t end = 0;
        if (length == 0 || length >= 64 || swscanf(text, L"%llu,%llu%lc", &commands, &events, &end) != 2 || !commands || !events) return c;
        c.commands = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(commands));
        c.events = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(events));
        return c;
    }();
    return value;
}

bool read_all(HANDLE pipe, void* data, size_t size) {
    for (size_t have = 0; have < size;) {
        DWORD count = 0;
        if (!ReadFile(pipe, static_cast<char*>(data) + have, static_cast<DWORD>(size - have), &count, nullptr) || !count) return false;
        have += count;
    }
    return true;
}

// static boolean available()
jboolean bluetooth_available(JNIEnv*, jclass) { return channel().commands ? JNI_TRUE : JNI_FALSE; }

// static boolean send(byte[] frame): one command, its head included.
jboolean bluetooth_send(JNIEnv* env, jclass, jbyteArray frame) {
    const Channel& c = channel();
    jbyte bytes[sizeof(wire::Head) + wire::kMostCommand];
    const jsize size = frame ? env->GetArrayLength(frame) : 0;
    if (!c.commands || size < static_cast<jsize>(sizeof(wire::Head)) || size > static_cast<jsize>(sizeof(bytes))) return JNI_FALSE;
    env->GetByteArrayRegion(frame, 0, size, bytes);
    wire::Head head{};
    std::memcpy(&head, bytes, sizeof(head));
    if (!wire::valid_command(head) || head.size != static_cast<uint32_t>(size) - sizeof(head)) return JNI_FALSE;
    static std::mutex& turn = *new std::mutex;
    std::lock_guard<std::mutex> hold(turn);
    DWORD count = 0;
    return WriteFile(c.commands, bytes, static_cast<DWORD>(size), &count, nullptr) && count == static_cast<DWORD>(size) ? JNI_TRUE : JNI_FALSE;
}

// static byte[] receive(int[2] head): waits for the next event; its payload,
// and in head its kind and id. null: no more come. One thread calls it.
jbyteArray bluetooth_receive(JNIEnv* env, jclass, jintArray numbers) {
    const Channel& c = channel();
    wire::Head head{};
    if (!c.events || !numbers || env->GetArrayLength(numbers) != 2 || !read_all(c.events, &head, sizeof(head)) || !wire::valid_event(head)) return nullptr;
    wire::Bytes payload(head.size);
    if (!payload.empty() && !read_all(c.events, payload.data(), payload.size())) return nullptr;
    const jbyteArray result = env->NewByteArray(static_cast<jsize>(payload.size()));
    if (!result) return nullptr;
    if (!payload.empty()) env->SetByteArrayRegion(result, 0, static_cast<jsize>(payload.size()), reinterpret_cast<const jbyte*>(payload.data()));
    const jint values[2] = {static_cast<jint>(head.verb), static_cast<jint>(head.id)};
    env->SetIntArrayRegion(numbers, 0, 2, values);
    return result;
}

JNINativeMethod bluetooth_methods[] = {
    MAKE_JNI_NATIVE_METHOD("available", "()Z", bluetooth_available),
    MAKE_JNI_NATIVE_METHOD("send", "([B)Z", bluetooth_send),
    MAKE_JNI_NATIVE_METHOD("receive", "([I)[B", bluetooth_receive),
};
}  // namespace

// Registered by the activity host (framework_activity.cpp) with the host jar's other natives.
bool AndroDosRegisterHostBluetooth(JNIEnv* env) {
    auto type = env->FindClass("com/androdos/host/HostBluetoothSource");
    if (!type) return false;
    const bool okay = env->RegisterNatives(type, bluetooth_methods, sizeof(bluetooth_methods) / sizeof(bluetooth_methods[0])) == JNI_OK;
    env->DeleteLocalRef(type);
    return okay && !env->ExceptionCheck();
}
