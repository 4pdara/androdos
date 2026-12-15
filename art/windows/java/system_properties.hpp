// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
//
// The system properties an app process sees, for both readers: Java
// (android.os.SystemProperties' natives, framework_services.cpp) and native
// code over the original bionic libc (its property area, "/dev/__properties__",
// bionic_runtime.cpp). One table, so the two never disagree.
//
// These describe this implementation's API/ABI, not a certified Android
// device. In particular no build fingerprint, security patch claim or Google
// property.
#pragma once
#include <cstddef>

namespace androdos {
struct SystemProperty {const char* name;const char* value;};
inline constexpr SystemProperty kSystemProperties[]={
    {"ro.build.version.sdk","36"},
    {"ro.build.version.sdk_full","36.0"},
    {"ro.build.version.codename","REL"},
    {"ro.build.version.all_codenames","REL"},
    {"ro.build.version.release","16"},
    {"ro.product.cpu.abi","x86_64"},
    {"ro.product.cpu.abilist","x86_64"},
    {"ro.product.cpu.abilist64","x86_64"},
    {"ro.product.cpu.abilist32",""},
    {"ro.hardware","androdos"}
};
inline constexpr std::size_t kSystemPropertyCount=sizeof(kSystemProperties)/sizeof(kSystemProperties[0]);
}  // namespace androdos
