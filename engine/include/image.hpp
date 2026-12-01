#pragma once
#include "dynamic.hpp"

namespace androdos {
class Image {
    struct Mapping;
    ModuleSet modules_;
    std::vector<std::unique_ptr<Mapping>> mappings_;
public:
    explicit Image(const std::filesystem::path& file);
    ~Image();
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;
    void* entry = nullptr;
    size_t relocations = 0, symbol_relocations = 0, loaded_modules = 0;
    size_t initializers = 0, relro_pages = 0;
};
// Platform bridge, implemented beside the probe ABI adapters.
void invoke_initializer(void* entry);
}
