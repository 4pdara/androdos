// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#pragma once
namespace androdos {
// The device's time zone as an IANA name ("Asia/Jerusalem"): persist.sys.timezone.
// Windows' own setting, read once in the process.
const char* device_time_zone();
}  // namespace androdos
