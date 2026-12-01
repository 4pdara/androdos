#include "tls.hpp"
#include <algorithm>
#include <cstring>
#include <new>

namespace androdos {
namespace { thread_local TlsBinding* current_binding = nullptr; }
TlsDomain::TlsDomain(std::vector<TlsTemplate> templates) : templates_(std::move(templates)) {
    if (templates_.size() > 32) throw ElfError("Too many TLS modules");
    uint64_t total = 0;
    for (const auto& t : templates_) {
        if (t.size > 256 * 1024 || t.initial.size() > t.size || t.alignment == 0 ||
            t.alignment > 65536 || (t.alignment & (t.alignment - 1)) != 0)
            throw ElfError("Invalid TLS template");
        total += t.size;
    }
    if (total > 1024 * 1024) throw ElfError("TLS templates exceed memory budget");
}
TlsDomain::~TlsDomain() { if (bindings_.load() != 0) std::terminate(); }
size_t TlsDomain::modules() const {
    size_t count = 0; for (const auto& t : templates_) if (t.size != 0) ++count;
    return count;
}
struct TlsBinding::Block {
    uint8_t* data;
    size_t size, alignment;
    explicit Block(const TlsTemplate& t) : size(static_cast<size_t>(t.size)),
        alignment(static_cast<size_t>(std::max(uint64_t(16), t.alignment))) {
        data = static_cast<uint8_t*>(::operator new(size, std::align_val_t(alignment)));
        std::memset(data, 0, size);
        if (!t.initial.empty()) std::memcpy(data, t.initial.data(), t.initial.size());
    }
    ~Block() { ::operator delete(data, std::align_val_t(alignment)); }
};
TlsBinding::TlsBinding(TlsDomain& domain) : domain_(domain) {
    if (current_binding) throw ElfError("A TLS domain is already attached to this thread");
    const auto previous = domain_.bindings_.fetch_add(1);
    if (previous >= 8) { domain_.bindings_.fetch_sub(1); throw ElfError("TLS thread limit exceeded"); }
    try {
        for (const auto& t : domain_.templates_)
            blocks_.push_back(t.size == 0 ? nullptr : std::make_unique<Block>(t));
        current_binding = this;
    } catch (...) { blocks_.clear(); domain_.bindings_.fetch_sub(1); throw; }
}
TlsBinding::~TlsBinding() {
    if (current_binding != this) std::terminate();
    current_binding = nullptr; blocks_.clear(); domain_.bindings_.fetch_sub(1);
}
TlsBinding* TlsBinding::current() noexcept { return current_binding; }
void* TlsBinding::address(TlsIndex index) const noexcept {
    if (index.module == 0 || index.module > blocks_.size()) return nullptr;
    const auto& block = blocks_[static_cast<size_t>(index.module - 1)];
    if (!block || index.offset >= block->size) return nullptr;
    return block->data + index.offset;
}
}
