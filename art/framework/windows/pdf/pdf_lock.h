// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#pragma once
#include <jni.h>
#include <mutex>
// PDFium is used by one thread at a time. A device has two copies of it, each
// with its own lock (libpdfclient's and PdfEditor's); here there is one.
std::recursive_mutex& AndroDosPdfLock();
template <auto Function, class = decltype(Function)> struct AndroDosPdfLocked;
template <auto Function, class Result, class... Args> struct AndroDosPdfLocked<Function, Result (*)(Args...)> {
    static Result Call(Args... args) {
        std::lock_guard<std::recursive_mutex> guard(AndroDosPdfLock());
        return Function(args...);
    }
};
// libpdfclient's functions: the convention of natives (JNICALL).
template <auto Function, class Result, class... Args> struct AndroDosPdfLocked<Function, Result (JNICALL *)(Args...)> {
    static Result Call(Args... args) {
        std::lock_guard<std::recursive_mutex> guard(AndroDosPdfLock());
        return Function(args...);
    }
};
