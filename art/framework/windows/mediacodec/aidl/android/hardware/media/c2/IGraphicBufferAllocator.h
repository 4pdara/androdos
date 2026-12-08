#pragma once
// AIDL android.hardware.media.c2.IGraphicBufferAllocator (the AIDL Codec2
// HAL's output-surface allocator). C2Store.cpp names it for C2IgbaBlockPool,
// which is the host stub of mediacodec/c2_graphic.cpp (no output surfaces
// in the audio milestone): only the type remains.
namespace aidl::android::hardware::media::c2 {
class IGraphicBufferAllocator {
public:
    virtual ~IGraphicBufferAllocator() {}
};
}  // namespace aidl::android::hardware::media::c2
