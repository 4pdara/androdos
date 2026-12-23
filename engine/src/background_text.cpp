// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "background_text.h"
#include "notification_text.h"

namespace androdos {
namespace {

constexpr size_t kLongestName = 64;

uint64_t folder_hash(const std::u16string& folder) {
    uint64_t hash = 14695981039346656037ull;
    for (char16_t c : folder) {
        if (c >= u'A' && c <= u'Z') c = static_cast<char16_t>(c + 32);
        hash = (hash ^ static_cast<uint64_t>(c)) * 1099511628211ull;
    }
    return hash;
}

}  // namespace

bool keeps_running(const std::string& file) { return file == "close=background\n"; }

std::string icon_text(const std::string& known, const std::string& own, const std::string& id) {
    std::string name = notification_text(known, kLongestName, TextKind::Name);
    if (name.empty()) name = notification_text(own, kLongestName, TextKind::Name);
    return (name.empty() ? id : name) + " \xE2\x80\x93 AndroDos";
}

std::u16string background_event(const std::u16string& folder, const std::u16string& what) {
    std::u16string digits;
    for (uint64_t rest = folder_hash(folder); rest || digits.empty(); rest /= 10)
        digits.insert(digits.begin(), static_cast<char16_t>(u'0' + rest % 10));
    return u"Local\\AndroDos.App." + digits + u"." + what;
}

uint32_t icon_number(const std::u16string& folder) {
    const uint64_t hash = folder_hash(folder);
    const uint32_t number = static_cast<uint32_t>(hash ^ (hash >> 32));
    return number ? number : 1;
}

}  // namespace androdos
