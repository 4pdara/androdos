// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// AndroDos (Windows): the pixel formats libstagefright's FrameDecoder names
// for a picture drawn by the GPU (frameworks/native libui ui/GraphicTypes.h,
// android.hardware.graphics.common's PixelFormat). Values are Android's.
#pragma once
#include <cstdint>

namespace android::ui {
enum class PixelFormat : int32_t { RGBA_8888 = 1, RGB_565 = 4, BGRA_8888 = 5, RGBA_1010102 = 43 };
}  // namespace android::ui
