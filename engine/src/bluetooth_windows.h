// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#pragma once
#include "bluetooth_radio.h"
#include <filesystem>

namespace androdos::bluetooth {
// This PC's own radio. home: DATA_ROOT\APP_ID, for the app's name in a question.
std::unique_ptr<Radio> windows_radio(const std::filesystem::path& home);
}  // namespace androdos::bluetooth
