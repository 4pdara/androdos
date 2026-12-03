#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace art::windows {
bool CanonicalPath(const std::string& path,std::string* result);
// Reads only the current process; failed/incomplete copies are not consumable.
bool ReadProcessBytes(const void* address,void* output,size_t bytes) noexcept;
struct CodeRange { const uint8_t* begin=nullptr; size_t size=0; };
CodeRange NativeImageCodeRange(const void* address) noexcept;
}
