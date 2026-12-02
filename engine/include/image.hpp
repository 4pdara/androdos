#pragma once
#include "dynamic.hpp"
#include "tls.hpp"

namespace androdos {
class Image {
    struct Mapping;
    ModuleSet modules_;
    std::vector<std::unique_ptr<Mapping>> mappings_;
    std::vector<TlsIndex> tls_arguments_;
    std::unique_ptr<TlsDomain> tls_domain_;
    std::unique_ptr<TlsBinding> main_binding_;
    std::vector<void*> initialization_schedule_;
    bool initialized_ = false;
    void* thread_fini_ = nullptr;
public:
    explicit Image(const std::filesystem::path& file, bool native_activity = false);
    ~Image();
    void initialize();
    void finalize_thread();
    bool executable(uint64_t address) const;
    bool writable(uint64_t address, uint64_t size) const;
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;
    void* entry = nullptr;
    size_t relocations = 0, symbol_relocations = 0, loaded_modules = 0;
    size_t initializers = 0, relro_pages = 0, tls_relocations = 0;
    void* tls_probe = nullptr;
    void* tls_snapshot = nullptr;
    void* resource_probe = nullptr;
    void* aosp_probe = nullptr;
    void* sync_probe = nullptr;
    void* thread_probe = nullptr;
    bool uses_palette = false, uses_art_memmap = false, uses_art_dex = false;
    TlsDomain* tls_domain() const { return tls_domain_.get(); }
};
// Platform bridge, implemented beside the probe ABI adapters.
void invoke_initializer(void* entry);
}
