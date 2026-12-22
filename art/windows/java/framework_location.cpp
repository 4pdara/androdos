// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// com.androdos.host.HostLocationSource natives: the app's side of the PC's
// location (art/framework/LOCATION-HOST.md): ANDRODOS_LOCATION=<commands>,
// <records>, two pipes of the engine's broker (engine/src/location.cpp). The
// records are checked here too (location_wire.h); no position is logged.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <cwchar>
#include <mutex>
#include "../../../engine/src/location_wire.h"

namespace {
namespace wire = androdos::location_wire;
struct Channel { HANDLE commands = nullptr, records = nullptr; };

const Channel& channel() {
    static const Channel value = [] {
        Channel c{};
        wchar_t text[64]{};
        const DWORD length = GetEnvironmentVariableW(L"ANDRODOS_LOCATION", text, 64);
        unsigned long long commands = 0, records = 0;
        wchar_t end = 0;
        if (length == 0 || length >= 64 || swscanf(text, L"%llu,%llu%lc", &commands, &records, &end) != 2 || !commands || !records) return c;
        c.commands = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(commands));
        c.records = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(records));
        return c;
    }();
    return value;
}

// static boolean available()
jboolean location_available(JNIEnv*, jclass) { return channel().commands ? JNI_TRUE : JNI_FALSE; }

// static boolean send(int verb, int intervalMillis, boolean precise)
jboolean location_send(JNIEnv*, jclass, jint verb, jint interval, jboolean precise) {
    const Channel& c = channel();
    if (!c.commands || verb < wire::kQuery || verb > wire::kStop) return JNI_FALSE;
    const wire::Command command = wire::command(static_cast<wire::Verb>(verb), interval < 0 ? 0u : static_cast<uint32_t>(interval), precise == JNI_TRUE);
    static std::mutex& turn = *new std::mutex;
    std::lock_guard<std::mutex> hold(turn);
    DWORD count = 0;
    return WriteFile(c.commands, &command, sizeof(command), &count, nullptr) && count == sizeof(command) ? JNI_TRUE : JNI_FALSE;
}

// static int receive(long[4] numbers, double[7] values): waits for the next
// record. 1: numbers[0] is the state. 2: a position; numbers are its source,
// fields, time (ms since 1970) and age (ms), values its latitude, longitude,
// accuracy, altitude, altitude accuracy, speed and bearing. 0: no more come.
// One thread calls it.
jint location_receive(JNIEnv* env, jclass, jlongArray numbers, jdoubleArray values) {
    const Channel& c = channel();
    if (!c.records || !numbers || !values || env->GetArrayLength(numbers) != 4 || env->GetArrayLength(values) != 7) return 0;
    wire::Record r{};
    for (DWORD have = 0, count = 0; have < sizeof(r); have += count)
        if (!ReadFile(c.records, reinterpret_cast<char*>(&r) + have, static_cast<DWORD>(sizeof(r)) - have, &count, nullptr) || count == 0) return 0;
    if (!wire::valid(r)) return 0;
    if (r.kind == wire::kState) {
        const jlong state = r.state;
        env->SetLongArrayRegion(numbers, 0, 1, &state);
        return 1;
    }
    const jlong whole[4] = {r.source, r.fields, r.unix_ms, r.age_ms};
    const jdouble real[7] = {r.latitude, r.longitude, r.accuracy, r.altitude, r.altitude_accuracy, r.speed, r.bearing};
    env->SetLongArrayRegion(numbers, 0, 4, whole);
    env->SetDoubleArrayRegion(values, 0, 7, real);
    return 2;
}

JNINativeMethod location_methods[] = {
    MAKE_JNI_NATIVE_METHOD("available", "()Z", location_available),
    MAKE_JNI_NATIVE_METHOD("send", "(IIZ)Z", location_send),
    MAKE_JNI_NATIVE_METHOD("receive", "([J[D)I", location_receive),
};
}  // namespace

// Registered by the activity host (framework_activity.cpp) with the host jar's other natives.
bool AndroDosRegisterHostLocation(JNIEnv* env) {
    auto type = env->FindClass("com/androdos/host/HostLocationSource");
    if (!type) return false;
    const bool okay = env->RegisterNatives(type, location_methods, sizeof(location_methods) / sizeof(location_methods[0])) == JNI_OK;
    env->DeleteLocalRef(type);
    return okay && !env->ExceptionCheck();
}
