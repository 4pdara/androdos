#pragma once
#include "elf.hpp"
#include <atomic>
#include <memory>

namespace androdos {
struct TlsIndex { uint64_t module, offset; };
struct TlsTemplate {
    std::vector<uint8_t> initial;
    uint64_t size = 0, alignment = 1;
};
class TlsBinding;
class TlsDomain {
    friend class TlsBinding;
    const std::vector<TlsTemplate> templates_;
    std::atomic<unsigned> bindings_{0};
public:
    explicit TlsDomain(std::vector<TlsTemplate> templates);
    ~TlsDomain();
    TlsDomain(const TlsDomain&) = delete;
    unsigned live_bindings() const { return bindings_.load(); }
    size_t modules() const;
};
class TlsBinding {
    struct Block;
    TlsDomain& domain_;
    std::vector<std::unique_ptr<Block>> blocks_;
public:
    explicit TlsBinding(TlsDomain& domain);
    ~TlsBinding();
    TlsBinding(const TlsBinding&) = delete;
    void* address(TlsIndex index) const noexcept;
    static TlsBinding* current() noexcept;
};
}
