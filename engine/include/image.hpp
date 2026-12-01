#pragma once
#include "elf.hpp"

namespace androdos {
class Image {
    uint8_t* base_ = nullptr;
    size_t size_ = 0;
public:
    explicit Image(std::span<const uint8_t> file);
    ~Image();
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;
    void* entry = nullptr;
    size_t relocations = 0;
};
}
