// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Decoded pictures as a byte-buffer client of MediaCodec receives them
// (art/framework/MEDIA-HOST.md, milestone 3), shared by the host MediaCodec
// (jni/media_codec.cpp) and the reference tool (reference.cpp) so both give
// the same bytes.
#pragma once

#include <C2Buffer.h>
#include <media/hardware/VideoAPI.h>
#include <media/stagefright/foundation/ABuffer.h>
#include <media/stagefright/foundation/AMessage.h>
#include <memory>
#include <vector>

namespace android {

struct VideoOutput {
    sp<ABuffer> data;        // the client's buffer: the mapped picture itself, or a copy
    sp<ABuffer> imageData;   // its MediaImage2 ("image-data")
    C2Rect crop;
    bool wrapped = false;
    // What a wrapped buffer points into: kept until the client releases it.
    std::shared_ptr<C2Buffer> buffer;
    std::unique_ptr<const C2GraphicView> view;
};

// CCodec's RawGraphicOutputBuffers::wrap (ConstGraphicBlockBuffer::Allocate,
// Codec2Buffer.cpp): the original GraphicView2MediaImageConverter decides
// from the client's colour format (KEY_COLOR_FORMAT of |format|, flexible
// YUV by default) and the block's layout whether the client sees the mapped
// block or a copy in the converter's layout.
status_t WrapGraphicOutput(const std::shared_ptr<C2Buffer>& buffer, const sp<AMessage>& format, VideoOutput* out);

// The picture a MediaImage2 describes, as compact planes (Y, then U, then V
// at their subsampled sizes, cropped to the image's width and height): what
// an app reads through Image.getPlanes(), and FFmpeg's yuv420p raw video.
std::vector<uint8_t> CompactImage(const uint8_t* base, const MediaImage2& image);

}  // namespace android
