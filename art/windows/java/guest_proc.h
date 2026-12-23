// SPDX-License-Identifier: Apache-2.0
// The /proc files an Android app reads about itself and the device
// (art/windows/NDK-HOST.md), made when they are opened, for Java's libcore
// (owned_files.cpp) and native code (bionic_runtime.cpp).
#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace adr_proc {
// An ELF library app_native.cpp loaded: its image and guest path.
struct Library {
    struct Segment {uint64_t address,size,offset;};  // PT_LOAD: its first page in the image, bytes, file offset
    uint64_t start,end;std::string path;std::vector<Segment> segments;
};
std::vector<Library> libraries();  // app_native.cpp
// "libname.so+0x1234" of an address in one of them, for the log of a fatal
// fault: false elsewhere, or while a library is being loaded or unloaded.
bool code_name(uint64_t address,char* out,size_t size) noexcept;  // app_native.cpp
// Whether a path can be one of these files (/proc, /sys/devices/system/cpu), without looking further.
bool made(const char* guest);
// Whether the guest path is one of these files, and its text now.
bool text(const std::string& guest,std::string* out);
// The app process's name (Process.setArgV0), its cmdline.
void set_process_name(const std::string& name);
}
