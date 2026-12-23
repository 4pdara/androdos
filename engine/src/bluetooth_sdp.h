// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The services a classic device says it has: the ServiceClassIDList of an SDP
// record, as the Bluetooth core specification (volume 3, part B) writes it.
// The record comes from the device, so nothing in it is trusted. Portable.
#pragma once
#include "bluetooth_wire.h"

namespace androdos::bluetooth {

// One data element: its type and content. false: there is none.
class SdpReader {
public:
    SdpReader(const uint8_t* data, size_t size) : at_(data), left_(size) {}
    bool next(uint8_t& type, const uint8_t*& content, size_t& size) {
        if (!left_) return false;
        const uint8_t head = *at_;
        type = static_cast<uint8_t>(head >> 3);
        const uint8_t index = head & 7;
        size_t before = 1;
        if (index < 5) size = type == 0 ? 0 : size_t{1} << index;
        else {
            const size_t bytes = size_t{1} << (index - 5);
            if (left_ < 1 + bytes) return false;
            size = 0;
            for (size_t i = 0; i < bytes; ++i) size = size << 8 | at_[1 + i];
            before += bytes;
        }
        if (size > left_ - before) return false;
        content = at_ + before;
        at_ += before + size;
        left_ -= before + size;
        return true;
    }

private:
    const uint8_t* at_;
    size_t left_;
};

inline std::vector<Uuid> service_classes(const Bytes& record) {
    constexpr uint8_t kNumber = 1, kUuid = 3, kSequence = 6;
    std::vector<Uuid> result;
    uint8_t type = 0;
    const uint8_t* content = nullptr;
    size_t size = 0;
    if (!SdpReader(record.data(), record.size()).next(type, content, size) || type != kSequence) return result;
    SdpReader attributes(content, size);
    while (attributes.next(type, content, size) && type == kNumber && size == 2) {
        const bool classes = content[0] == 0 && content[1] == 1;
        if (!attributes.next(type, content, size)) break;
        if (!classes || type != kSequence) continue;
        SdpReader list(content, size);
        while (list.next(type, content, size)) {
            if (type != kUuid) continue;
            if (size == 2 || size == 4) {
                uint32_t number = 0;
                for (size_t i = 0; i < size; ++i) number = number << 8 | content[i];
                result.push_back(short_uuid(number));
            } else if (size == 16) {
                Uuid uuid{};
                std::memcpy(uuid.data(), content, size);
                result.push_back(uuid);
            }
        }
        break;
    }
    return result;
}

}  // namespace androdos::bluetooth
