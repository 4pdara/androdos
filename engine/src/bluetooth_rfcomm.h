// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#pragma once
#include "bluetooth_radio.h"

namespace androdos::bluetooth {

// RFCOMM through Windows' sockets (AF_BTH), as Radio::stream says.
std::unique_ptr<Stream> windows_stream(uint64_t address, const Uuid& service, uint8_t channel, bool secure);

}  // namespace androdos::bluetooth
