// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#pragma once
#include <windows.h>

namespace androdos {

// Waits for the app's process to end. When what it has committed passes 2.5 GB, and each whole GB after that, the log says
// what the memory is (ANDRODOS_APP_MEMORY_LOOK): kinds, sizes and counts, never what is in it. So a report of an app that
// took all of the PC's memory can be understood.
DWORD wait_for_app(HANDLE process);

}  // namespace androdos
