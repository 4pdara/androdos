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
// property. Its names say what it is, AndroDos, never another maker's device
// (Build.MANUFACTURER, BRAND, MODEL...: apps show and report them, and read
// them without a check for "unknown"). The heap limits are the runtime's
// -Xmx (framework_probe.cpp), which ActivityManager.getMemoryClass tells
// apps; image caches are sized by it (16 MB without them).
#pragma once
#include <cstddef>
#include "device_time_zone.hpp"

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
    {"persist.sys.timezone","windows"},  // Windows' time zone (device_time_zone.cpp)
    {"ro.build.version.release_or_codename","16"},
    {"ro.build.version.release_or_preview_display","16"},
    {"ro.build.id","AndroDos"},
    {"ro.build.display.id","AndroDos 16"},  // Dart's Platform.operatingSystemVersion throws without it (Supabase in Flutter apps)
    {"ro.product.manufacturer","AndroDos"},
    {"ro.product.brand","AndroDos"},
    {"ro.product.model","AndroDos"},
    {"ro.product.name","androdos"},
    {"ro.product.device","androdos"},
    {"ro.product.board","androdos"},
    {"ro.hardware","androdos"},
    {"fw.revocable_fd","true"},  // PackageInstaller sessions write to the file itself, not through a socket (HostInstallSessions)
    {"dalvik.vm.heapgrowthlimit","384m"},
    {"dalvik.vm.heapsize","384m"}
};
// The app's code is arm64-v8a, translated (guest_arm64.hpp): that is the ABI it sees.
inline const char* system_property_value(const SystemProperty& p,bool arm64) {
    const char* v=p.value;
    if(v[0]=='w')return device_time_zone();
    return arm64 && v[0]=='x' && v[1]=='8' && v[2]=='6'?"arm64-v8a":v;
}
inline constexpr std::size_t kSystemPropertyCount=sizeof(kSystemProperties)/sizeof(kSystemProperties[0]);
}  // namespace androdos
