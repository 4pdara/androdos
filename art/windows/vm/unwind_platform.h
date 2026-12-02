#pragma once
#include <iosfwd>
#include <string>
#include <vector>
#include <utility>

namespace art::windows {
void DumpOsDescription(std::ostream&);
// Native PE frames on the calling thread only. Remote/context unwinding and
// ART managed frames require a separate implementation and are reported as such.
class StackUnwinder {
 public:
    StackUnwinder(std::vector<std::string> skip_names = {}, std::vector<std::string> skip_suffixes = {})
        : skip_names_(std::move(skip_names)), skip_suffixes_(std::move(skip_suffixes)) {}
    unsigned Dump(std::ostream&, unsigned long tid, const char* prefix,
                  const void* native_context, bool skip_frames) const;
 private:
    std::vector<std::string> skip_names_, skip_suffixes_;
};
}
