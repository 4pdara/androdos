#pragma once
// A6 M-c: memory and compiler hooks for ART's JIT on Windows x64.
//
// The JIT code cache is one pagefile-backed section mapped twice, as ART's
// dual-view code cache does with a memfd on Linux: the code is written through
// a read-write view and executed from a read-execute view of the same pages; no
// view is ever both writable and executable, and a view cannot be re-protected
// beyond the access it was mapped with. The read-only data view and the
// read-execute code view lie next to each other below 4 GiB (compiled x86-64
// code reads its root tables through 32-bit absolute addresses).
#include <cstddef>
#include <cstdint>
#include <string>

namespace art {
namespace jit {
class JitCompilerInterface;
}  // namespace jit

namespace windows {

struct JitViews {
    uint8_t* data = nullptr;      // read-only view of section bytes [0, data_capacity), below 4 GiB
    uint8_t* code = nullptr;      // read-execute view of [data_capacity, capacity), directly after `data`
    uint8_t* writable = nullptr;  // read-write view of the whole section (data, then code); never executable
    size_t data_capacity = 0;
    size_t code_capacity = 0;
};

// Creates the section (reserved, committed on demand) and its three views, and
// commits the first `initial_data` and `initial_code` bytes of each part. The
// views live as long as the process: ART creates one JIT code cache per process.
bool CreateJitViews(size_t data_capacity, size_t code_capacity, size_t initial_data,
                    size_t initial_code, JitViews* views, std::string* error);
// Commits the section pages behind [address, address + bytes), which must lie in
// the writable view range [view, view + view_bytes).
bool CommitJitPages(const void* view, size_t view_bytes, const void* address, size_t bytes) noexcept;
// After code was written through the writable view: flushes the instruction cache
// for the executable range and serializes every processor of the process (the
// counterpart of membarrier(MEMBARRIER_CMD_PRIVATE_EXPEDITED_SYNC_CORE)).
bool FlushJitCode(const void* code, size_t bytes) noexcept;

// The JIT compiler is linked into the app runtime (AndroDosArtVm.dll) beside the
// VM, as libart links libart-compiler on Android; the core runtime used by the
// interpreter-only tests and dex2oat does not register one.
using JitCompilerFactory = jit::JitCompilerInterface* (*)();
void SetJitCompilerFactory(JitCompilerFactory factory) noexcept;
JitCompilerFactory GetJitCompilerFactory() noexcept;

}  // namespace windows
}  // namespace art
