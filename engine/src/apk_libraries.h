// SPDX-License-Identifier: Apache-2.0
// The native libraries of an APK (lib/<abi>/<name>.so) as files. The engine
// unpacks a system app's once, into the copy of /system that every app reads
// (art/framework/SYSTEM-APPS.md): on a device they lie beside the APK too, where
// an app that loads the package's code finds them (Context.createPackageContext:
// maps through Google's or microG's services).
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace androdos {
// Raw deflate (RFC 1951), `size` bytes exactly. Throws std::runtime_error for data that is not that.
std::vector<uint8_t> inflate_raw(const uint8_t* data, size_t length, size_t size);

// Gives `place` every library of `abi`, its size and CRC-32 checked against the
// APK's list. A name is a plain one that ends in ".so". Returns how many.
size_t unpack_apk_libraries(const std::filesystem::path& apk, const std::string& abi,
                            const std::function<void(const std::string& name, const std::vector<uint8_t>& bytes)>& place);
}
