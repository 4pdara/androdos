// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The code points of UTF-16 text (core/fxcrt/code_point_view.h). Only a
// system with 16-bit wchar_t needs it, so AOSP's external/pdfium leaves the
// original's file out. A lone surrogate is given as it is.
#include "core/fxcrt/code_point_view.h"

namespace pdfium {
CodePointView::Iterator::Iterator(WideStringView str_view) : current_(str_view), next_(str_view), code_point_(Decode()) {}
CodePointView::Iterator::~Iterator() = default;

char32_t CodePointView::Iterator::Decode() {
    if (current_.IsEmpty()) return kSentinel;
    const char32_t first = static_cast<char16_t>(current_[0]);
    if (IsHighSurrogate(static_cast<wchar_t>(first)) && current_.GetLength() > 1 && IsLowSurrogate(current_[1])) {
        const SurrogatePair pair(static_cast<char16_t>(first), static_cast<char16_t>(current_[1]));
        next_ = current_.Substr(2);
        return pair.ToCodePoint();
    }
    next_ = current_.Substr(1);
    return first;
}

CodePointView::CodePointView(WideStringView backing) : backing_(backing) {}
CodePointView::~CodePointView() = default;
}  // namespace pdfium
