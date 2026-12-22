// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The Android UID of this process, one answer for Java and native code. The
// engine gives it (ANDRODOS_UID in the Windows environment) to an app that runs
// beside system apps with processes of their own and to those processes
// (art/framework/SYSTEM-APPS.md): there UIDs tell packages apart. Else 10000,
// Process.FIRST_APPLICATION_UID. It grants nothing on Windows, where the
// AppContainer SID is the boundary, and nothing in another process, which gets
// the caller's UID from the engine and not from the caller.
#pragma once
#include <windows.h>
#include <cstdint>

inline uint32_t AndroDosAppUid() {
    static const uint32_t uid = [] {
        char text[8]{};
        const DWORD length = GetEnvironmentVariableA("ANDRODOS_UID", text, sizeof(text));
        uint32_t value = 0;
        for (DWORD i = 0; i < length && length < sizeof(text); ++i) {
            if (text[i] < '0' || text[i] > '9') return uint32_t{10000};
            value = value * 10 + static_cast<uint32_t>(text[i] - '0');
        }
        return value >= 10000 && value <= 19999 ? value : uint32_t{10000};  // FIRST_ to LAST_APPLICATION_UID
    }();
    return uid;
}
