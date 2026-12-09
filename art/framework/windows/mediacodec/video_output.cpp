// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// See video_output.h.
#include "video_output.h"

#include <Codec2BufferUtils.h>
#include <media/stagefright/MediaErrors.h>
#include <utils/Errors.h>

namespace android {

status_t WrapGraphicOutput(const std::shared_ptr<C2Buffer>& buffer, const sp<AMessage>& format, VideoOutput* out) {
    if (!buffer || buffer->data().type() != C2BufferData::GRAPHIC || buffer->data().graphicBlocks().size() != 1u) {
        return BAD_VALUE;
    }
    // A copy: data() returns the buffer data by value.
    const C2ConstGraphicBlock block = buffer->data().graphicBlocks()[0];
    auto view = std::make_unique<const C2GraphicView>(block.map().get());
    if (view->error() != C2_OK) return NO_MEMORY;
    GraphicView2MediaImageConverter converter(*view, format, false /* copy */);
    if (converter.initCheck() != OK) return converter.initCheck();
    out->crop = view->crop();
    sp<ABuffer> data = converter.wrap();
    if (data != nullptr) {
        out->wrapped = true;
        out->buffer = buffer;
        out->view = std::move(view);
    } else {
        data = new ABuffer(converter.backBufferSize());
        if (!converter.setBackBuffer(data)) return NO_MEMORY;
        status_t err = converter.copyToMediaImage();
        if (err != OK) return err;
        out->wrapped = false;
    }
    out->data = data;
    out->imageData = converter.imageData();
    return OK;
}

std::vector<uint8_t> CompactImage(const uint8_t* base, const MediaImage2& image) {
    std::vector<uint8_t> out;
    const uint32_t bytes = (image.mBitDepthAllocated + 7) / 8;
    for (uint32_t i = 0; i < image.mNumPlanes && i < MediaImage2::MAX_NUM_PLANES; ++i) {
        const MediaImage2::PlaneInfo& plane = image.mPlane[i];
        const uint32_t h = plane.mHorizSubsampling ? plane.mHorizSubsampling : 1;
        const uint32_t v = plane.mVertSubsampling ? plane.mVertSubsampling : 1;
        const uint32_t width = (image.mWidth + h - 1) / h, height = (image.mHeight + v - 1) / v;
        for (uint32_t row = 0; row < height; ++row) {
            const uint8_t* line = base + plane.mOffset + static_cast<size_t>(row) * plane.mRowInc;
            for (uint32_t col = 0; col < width; ++col) {
                const uint8_t* sample = line + static_cast<size_t>(col) * plane.mColInc;
                out.insert(out.end(), sample, sample + bytes);
            }
        }
    }
    return out;
}

}  // namespace android
