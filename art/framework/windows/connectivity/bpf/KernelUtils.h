// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Windows stand-in for the Connectivity module's bpf_headers
// <bpf/KernelUtils.h> as the original framework-connectivity JNI uses it.
// On a device these read uname(2); the AndroDos guest is an x86_64 Android
// 16 process (its uname is x86_64, art/framework/ACTIVITY-HOST.md), so the
// answers are fixed.
#pragma once
namespace android {
namespace bpf {
static inline bool isKernel64Bit() { return true; }
static inline bool isX86() { return true; }
}  // namespace bpf
}  // namespace android
