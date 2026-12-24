// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "app_memory.h"
#include <psapi.h>
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <sstream>
#include <syncstream>
#include <string>
#include <utility>
#include <vector>

namespace androdos {
namespace {

constexpr uint64_t kMegabyte = 1024 * 1024, kFirst = 2560 * kMegabyte, kStep = 1024 * kMegabyte;
constexpr DWORD kEveryMs = 2000;
constexpr size_t kGroups = 10;

struct Group { uint64_t committed = 0, count = 0; };

uint64_t committed_now(HANDLE process) {
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    return K32GetProcessMemoryInfo(process, &counters, sizeof(counters)) ? counters.PagefileUsage : 0;
}

// The next power of two in KB: allocations of a like size are one line.
uint64_t size_class(uint64_t bytes) {
    uint64_t size = 64;
    while (size * 1024 < bytes) size *= 2;
    return size;
}

void look(HANDLE process, uint64_t committed) {
    std::map<std::pair<DWORD, uint64_t>, Group> groups;  // the kind and the size of the whole allocation
    std::map<DWORD, uint64_t> kinds;
    MEMORY_BASIC_INFORMATION region{};
    const void* allocation = nullptr;
    DWORD kind = 0;
    uint64_t size = 0, used = 0;
    const auto add = [&] {
        if (!allocation || !used) return;
        kinds[kind] += used;
        Group& group = groups[{kind, size_class(size)}];
        group.committed += used;
        ++group.count;
    };
    for (uint64_t at = 0; VirtualQueryEx(process, reinterpret_cast<const void*>(at), &region, sizeof(region)) == sizeof(region);) {
        if (region.State != MEM_FREE) {
            if (region.AllocationBase != allocation) {
                add();
                allocation = region.AllocationBase;
                kind = region.Type;
                size = used = 0;
            }
            size += region.RegionSize;
            if (region.State == MEM_COMMIT) used += region.RegionSize;
        }
        const uint64_t next = reinterpret_cast<uint64_t>(region.BaseAddress) + region.RegionSize;
        if (next <= at) break;
        at = next;
    }
    add();
    std::vector<std::pair<std::pair<DWORD, uint64_t>, Group>> order(groups.begin(), groups.end());
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second.committed > b.second.committed; });
    const auto name = [](DWORD type) { return type == MEM_IMAGE ? "image" : type == MEM_MAPPED ? "mapped" : "private"; };
    std::ostringstream line;
    line << "ANDRODOS_APP_MEMORY_LOOK committed_mb=" << committed / kMegabyte;
    for (const DWORD type : {DWORD{MEM_PRIVATE}, DWORD{MEM_MAPPED}, DWORD{MEM_IMAGE}}) line << ' ' << name(type) << "_mb=" << kinds[type] / kMegabyte;
    line << " largest=";
    for (size_t i = 0; i < order.size() && i < kGroups; ++i)
        line << (i ? "," : "") << name(order[i].first.first) << '/' << order[i].first.second << "KB*" << order[i].second.count << ':' << order[i].second.committed / kMegabyte << "MB";
    std::osyncstream(std::cerr) << line.str() << "\n";
}

}  // namespace

DWORD wait_for_app(HANDLE process) {
    for (uint64_t next = kFirst;;) {
        const DWORD result = WaitForSingleObject(process, kEveryMs);
        if (result != WAIT_TIMEOUT) return result;
        const uint64_t committed = committed_now(process);
        if (committed < next) continue;
        look(process, committed);
        while (next <= committed) next += kStep;
    }
}

}  // namespace androdos
