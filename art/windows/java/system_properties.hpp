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
// What the app's native code is: x86_64, or ARM code that is translated (guest_arm64.hpp, guest_arm32.hpp).
// That is the ABI the app sees. ART itself is 64-bit in all of them.
inline constexpr bool is_abi(const char* name) {
    constexpr const char prefix[]="ro.product.cpu.abi";
    for(std::size_t i=0;i+1<sizeof prefix;++i)if(name[i]!=prefix[i])return false;
    return true;
}
enum class AppAbi {x86_64,arm64,arm32};
inline const char* system_property_value(const SystemProperty& p,AppAbi abi) {
    const char* v=p.value;
    if(v[0]=='w')return device_time_zone();
    if(abi==AppAbi::x86_64 || !(is_abi(p.name)))return v;
    if(abi==AppAbi::arm64)return *v?"arm64-v8a":v;
    // As on a phone with 32-bit code: Build.CPU_ABI, CPU_ABI2 and the lists, none of 64 bits.
    const char* last=p.name;for(const char* c=p.name;*c;++c)if(*c=='.')last=c+1;
    return last[3]=='2'?"armeabi":last[3]=='l'?(last[7]=='6'?"":"armeabi-v7a,armeabi"):"armeabi-v7a";
}
inline constexpr std::size_t kSystemPropertyCount=sizeof(kSystemProperties)/sizeof(kSystemProperties[0]);
}  // namespace androdos
