// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Timed waits while media plays. A device's kernel ends a timed wait within a
// fraction of a millisecond; Windows ends it at the next tick of the system
// timer, 15.6 ms apart by default, so each message NuPlayer's loopers post
// for a time (the next sound to write, the next picture to decide) is handled
// up to 15.6 ms late, and the mixer thread's 2 ms sleep takes a whole tick.
// While one of these is on, the process has asked for 1 ms ticks
// (timeBeginPeriod, which counts its callers, and which an AppContainer may
// call). It is off again when nothing plays: short ticks cost battery.
#pragma once
#include <windows.h>

namespace androdos::media {
class TimerResolution {
public:
    TimerResolution() = default;
    TimerResolution(const TimerResolution&) = delete;
    TimerResolution& operator=(const TimerResolution&) = delete;
    ~TimerResolution() { set(false); }
    // Not thread-safe: the owner's lock or thread. True if 1 ms ticks are held.
    bool set(bool on) {
        if (on == held) return held;
        if (on) held = functions().begin && functions().begin(1) == 0;   // TIMERR_NOERROR
        else { functions().end(1); held = false; }
        return held;
    }
private:
    using Period = UINT(WINAPI*)(UINT);
    struct Functions {
        Period begin = nullptr, end = nullptr;
        Functions() {
            // winmm.dll, loaded once (no import: only this uses it here).
            const HMODULE module = LoadLibraryExW(L"winmm.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!module) return;
            begin = reinterpret_cast<Period>(reinterpret_cast<void*>(GetProcAddress(module, "timeBeginPeriod")));
            end = reinterpret_cast<Period>(reinterpret_cast<void*>(GetProcAddress(module, "timeEndPeriod")));
            if (!end) begin = nullptr;
        }
    };
    static const Functions& functions() {
        static const Functions* const loaded = new Functions();
        return *loaded;
    }
    bool held = false;
};
}  // namespace androdos::media
