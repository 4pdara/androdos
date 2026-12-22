// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The NDK system libraries' functions that live outside app_native.cpp
// (art/windows/NDK-HOST.md, "The rest of the NDK's system libraries"). An app
// library's import binds to what these give, or to the loud stub on null.
#pragma once
// The System V entry point (or the address of the data) of `name`, or null.
void* AndroDosNdkSymbol(const char* name) noexcept;
