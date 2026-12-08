#pragma once
// libui's GraphicBuffer: a gralloc buffer. No gralloc here
// (mediacodec/c2_graphic.cpp); a GraphicBuffer wraps nothing.
#include <cstdint>
#include <cutils/native_handle.h>
#include <system/window.h>
#include <utils/RefBase.h>
namespace android {
// As libui's, an ANativeWindowBuffer (handle, size, format, usage, stride).
class GraphicBuffer : public ANativeWindowBuffer, public virtual RefBase {
public:
    enum HandleWrapMethod { WRAP_HANDLE, TAKE_HANDLE, TAKE_UNREGISTERED_HANDLE, CLONE_HANDLE };
    GraphicBuffer() {}
    GraphicBuffer(const native_handle_t* buffer, HandleWrapMethod, uint32_t w, uint32_t h, int32_t f, uint32_t layers,
                  uint64_t u, uint32_t s) {
        handle = buffer; width = static_cast<int>(w); height = static_cast<int>(h); format = f; layerCount = layers;
        usage = u; stride = static_cast<int>(s);
    }
    uint32_t getWidth() const { return static_cast<uint32_t>(width); }
    uint32_t getHeight() const { return static_cast<uint32_t>(height); }
    ANativeWindowBuffer* getNativeBuffer() const { return const_cast<GraphicBuffer*>(this); }
    using RefBase::incStrong;
    using RefBase::decStrong;
};
}  // namespace android
