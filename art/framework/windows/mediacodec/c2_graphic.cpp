// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The graphic-buffer side of the Codec2 vndk (art/framework/MEDIA-HOST.md).
// On Android, graphic blocks come from gralloc (the allocator HAL and
// mapper), AHardwareBuffer (libnativewindow) and output Surfaces
// (BufferQueue, AIDL IGraphicBufferAllocator), with sync fences and
// futex-shared sync memory.
//
// Milestone 3 (video): the platform allocator store's gralloc allocator is
// served by a host "gralloc" in the app's memory, with the plane layouts the
// original C2AllocatorGralloc.cpp reports (PopulatePlaneLayout) for the
// formats Codec2's software video decoders ask for: YV12 and YCBCR_420_888
// as lockYCbCr gives a YV12 buffer (Y, then Cr, then Cb; Y stride aligned to
// 16, chroma stride ALIGN(stride / 2, 16), the YV12 definition of
// system/graphics.h), YCBCR_P010 (16-bit Y, interleaved 16-bit CbCr),
// RGBA_8888/RGBX_8888 and RGBA_1010102. A mapping is the whole buffer, as
// gralloc's lock gives it. The AHardwareBuffer allocator and the BufferQueue
// and IGBA block pools still fail cleanly: output Surfaces receive the
// decoder's blocks from the host MediaCodec (jni/media_codec.cpp). Linear
// (audio and compressed) blocks are the dma-buf heap allocator's (original
// C2DmaBufAllocator.cpp).
#include <C2AllocatorBlob.h>
#include <C2AllocatorGralloc.h>
#include <C2BqBufferPriv.h>
#include <C2IgbaBufferPriv.h>
#include <C2SurfaceSyncObj.h>
#include <codec2/common/HalSelection.h>
#include <android/hardware_buffer.h>
#include <system/graphics.h>
#include <ui/Fence.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace android {

const sp<Fence> Fence::NO_FENCE = sp<Fence>::make();

// The HIDL Codec2 HAL's types are what the vndk would use for buffer pools
// shared with a HAL process; with no Codec2 service, neither HAL is selected.
bool IsCodec2AidlHalSelected() { return false; }
bool IsCodec2AidlInputSurfaceSelected() { return false; }

namespace {
std::shared_ptr<const C2Allocator::Traits> graphic_traits(const char* name, C2Allocator::id_t id) {
    return std::make_shared<C2Allocator::Traits>(C2Allocator::Traits{
            name, id, C2Allocator::GRAPHIC, C2MemoryUsage(0), C2MemoryUsage(0)});
}

constexpr uint32_t align(uint32_t value, uint32_t to) { return (value + to - 1) / to * to; }

// The host gralloc handle: a native handle without file descriptors whose
// ints carry the buffer's metadata (C2HandleGralloc keeps the same).
constexpr int kHostGrallocMagic = 0x41444731;   // 'ADG1'
constexpr int kHostGrallocInts = 8;   // magic, id low, id high, width, height, format, stride, size
struct HostGrallocHandle : public C2Handle {
    int ints[kHostGrallocInts];
};

std::atomic<uint64_t> gNextBuffer{1};

C2PlaneInfo plane(C2PlaneInfo::channel_t channel, int32_t colInc, int32_t rowInc, uint32_t sampling, uint32_t allocated,
                  uint32_t depth, uint32_t shift, C2PlaneInfo::endianness_t endian, uint32_t root, uint32_t offset) {
    C2PlaneInfo info{};
    info.channel = channel;
    info.colInc = colInc;
    info.rowInc = rowInc;
    info.colSampling = sampling;
    info.rowSampling = sampling;
    info.allocatedDepth = allocated;
    info.bitDepth = depth;
    info.rightShift = shift;
    info.endianness = endian;
    info.rootIx = root;
    info.offset = offset;
    return info;
}

class HostGraphicAllocation : public C2GraphicAllocation {
public:
    HostGraphicAllocation(uint32_t width, uint32_t height, uint32_t format, C2Allocator::id_t allocator)
        : C2GraphicAllocation(width, height), mFormat(format), mAllocator(allocator) {
        // Strides as gralloc's software implementations allocate them.
        switch (format) {
            case HAL_PIXEL_FORMAT_YCBCR_P010:
                mStride = align(width, 16);
                mSize = static_cast<size_t>(mStride) * 2 * (height + (height + 1) / 2);
                break;
            case HAL_PIXEL_FORMAT_RGBA_8888:
            case HAL_PIXEL_FORMAT_RGBX_8888:
            case HAL_PIXEL_FORMAT_RGBA_1010102:
            case HAL_PIXEL_FORMAT_BGRA_8888:
                mStride = align(width, 16);
                mSize = static_cast<size_t>(mStride) * 4 * height;
                break;
            case HAL_PIXEL_FORMAT_BLOB:
                mStride = width;
                mSize = static_cast<size_t>(width) * height;
                break;
            default:   // YV12, YCBCR_420_888, IMPLEMENTATION_DEFINED: a YV12 buffer
                mStride = align(width, 16);
                mSize = static_cast<size_t>(mStride) * height +
                        2 * static_cast<size_t>(align(mStride / 2, 16)) * ((height + 1) / 2);
                break;
        }
        mMemory = static_cast<uint8_t*>(std::calloc(mSize + 64, 1));
        const uint64_t id = gNextBuffer.fetch_add(1);
        mHandle.version = sizeof(C2Handle);
        mHandle.numFds = 0;
        mHandle.numInts = kHostGrallocInts;
        const int values[kHostGrallocInts] = {kHostGrallocMagic, static_cast<int>(id & 0xffffffffu), static_cast<int>(id >> 32),
                                              static_cast<int>(width), static_cast<int>(height), static_cast<int>(format),
                                              static_cast<int>(mStride), static_cast<int>(mSize)};
        std::memcpy(mHandle.ints, values, sizeof(values));
    }
    ~HostGraphicAllocation() override { std::free(mMemory); }
    bool valid() const { return mMemory != nullptr; }

    c2_status_t map(C2Rect, C2MemoryUsage, C2Fence* fence, C2PlanarLayout* layout, uint8_t** addr) override {
        if (fence) *fence = C2Fence();
        if (!layout || !addr) return C2_BAD_VALUE;
        std::lock_guard<std::mutex> guard(mLock);
        uint8_t* base = mMemory;
        const int32_t stride = static_cast<int32_t>(mStride);
        switch (mFormat) {
            case HAL_PIXEL_FORMAT_YCBCR_P010:
                addr[C2PlanarLayout::PLANE_Y] = base;
                addr[C2PlanarLayout::PLANE_U] = base + static_cast<size_t>(stride) * 2 * height();
                addr[C2PlanarLayout::PLANE_V] = addr[C2PlanarLayout::PLANE_U] + 2;
                layout->type = C2PlanarLayout::TYPE_YUV;
                layout->numPlanes = 3;
                layout->rootPlanes = 2;
                layout->planes[C2PlanarLayout::PLANE_Y] =
                        plane(C2PlaneInfo::CHANNEL_Y, 2, 2 * stride, 1, 16, 10, 6, C2PlaneInfo::NATIVE, C2PlanarLayout::PLANE_Y, 0);
                layout->planes[C2PlanarLayout::PLANE_U] =
                        plane(C2PlaneInfo::CHANNEL_CB, 4, 2 * stride, 2, 16, 10, 6, C2PlaneInfo::NATIVE, C2PlanarLayout::PLANE_U, 0);
                layout->planes[C2PlanarLayout::PLANE_V] =
                        plane(C2PlaneInfo::CHANNEL_CR, 4, 2 * stride, 2, 16, 10, 6, C2PlaneInfo::NATIVE, C2PlanarLayout::PLANE_U, 2);
                break;
            case HAL_PIXEL_FORMAT_RGBA_8888:
            case HAL_PIXEL_FORMAT_RGBX_8888:
                addr[C2PlanarLayout::PLANE_R] = base;
                addr[C2PlanarLayout::PLANE_G] = base + 1;
                addr[C2PlanarLayout::PLANE_B] = base + 2;
                layout->type = C2PlanarLayout::TYPE_RGB;
                layout->numPlanes = 3;
                layout->rootPlanes = 1;
                layout->planes[C2PlanarLayout::PLANE_R] =
                        plane(C2PlaneInfo::CHANNEL_R, 4, 4 * stride, 1, 8, 8, 0, C2PlaneInfo::NATIVE, C2PlanarLayout::PLANE_R, 0);
                layout->planes[C2PlanarLayout::PLANE_G] =
                        plane(C2PlaneInfo::CHANNEL_G, 4, 4 * stride, 1, 8, 8, 0, C2PlaneInfo::NATIVE, C2PlanarLayout::PLANE_R, 1);
                layout->planes[C2PlanarLayout::PLANE_B] =
                        plane(C2PlaneInfo::CHANNEL_B, 4, 4 * stride, 1, 8, 8, 0, C2PlaneInfo::NATIVE, C2PlanarLayout::PLANE_R, 2);
                break;
            case HAL_PIXEL_FORMAT_RGBA_1010102:
                for (int i = 0; i < 4; ++i) addr[i] = base;
                layout->type = C2PlanarLayout::TYPE_YUVA;
                layout->numPlanes = 4;
                layout->rootPlanes = 1;
                layout->planes[C2PlanarLayout::PLANE_Y] = plane(C2PlaneInfo::CHANNEL_Y, 4, 4 * stride, 1, 32, 10, 10,
                                                                C2PlaneInfo::LITTLE_END, C2PlanarLayout::PLANE_Y, 0);
                layout->planes[C2PlanarLayout::PLANE_U] = plane(C2PlaneInfo::CHANNEL_CB, 4, 4 * stride, 1, 32, 10, 0,
                                                                C2PlaneInfo::LITTLE_END, C2PlanarLayout::PLANE_Y, 0);
                layout->planes[C2PlanarLayout::PLANE_V] = plane(C2PlaneInfo::CHANNEL_CR, 4, 4 * stride, 1, 32, 10, 20,
                                                                C2PlaneInfo::LITTLE_END, C2PlanarLayout::PLANE_Y, 0);
                layout->planes[C2PlanarLayout::PLANE_A] = plane(C2PlaneInfo::CHANNEL_A, 4, 4 * stride, 1, 32, 2, 30,
                                                                C2PlaneInfo::LITTLE_END, C2PlanarLayout::PLANE_Y, 0);
                break;
            case HAL_PIXEL_FORMAT_BLOB:
                *addr = base;
                layout->type = C2PlanarLayout::TYPE_UNKNOWN;
                layout->numPlanes = 0;
                layout->rootPlanes = 0;
                break;
            default: {
                // lockYCbCr of a YV12 buffer: Y, then Cr, then Cb.
                const int32_t cstride = static_cast<int32_t>(align(mStride / 2, 16));
                uint8_t* cr = base + static_cast<size_t>(stride) * height();
                uint8_t* cb = cr + static_cast<size_t>(cstride) * ((height() + 1) / 2);
                addr[C2PlanarLayout::PLANE_Y] = base;
                addr[C2PlanarLayout::PLANE_U] = cb;
                addr[C2PlanarLayout::PLANE_V] = cr;
                layout->type = C2PlanarLayout::TYPE_YUV;
                layout->numPlanes = 3;
                layout->rootPlanes = 3;
                layout->planes[C2PlanarLayout::PLANE_Y] =
                        plane(C2PlaneInfo::CHANNEL_Y, 1, stride, 1, 8, 8, 0, C2PlaneInfo::NATIVE, C2PlanarLayout::PLANE_Y, 0);
                layout->planes[C2PlanarLayout::PLANE_U] =
                        plane(C2PlaneInfo::CHANNEL_CB, 1, cstride, 2, 8, 8, 0, C2PlaneInfo::NATIVE, C2PlanarLayout::PLANE_U, 0);
                layout->planes[C2PlanarLayout::PLANE_V] =
                        plane(C2PlaneInfo::CHANNEL_CR, 1, cstride, 2, 8, 8, 0, C2PlaneInfo::NATIVE, C2PlanarLayout::PLANE_V, 0);
                break;
            }
        }
        ++mMapped;
        return C2_OK;
    }
    c2_status_t unmap(uint8_t**, C2Rect, C2Fence* fence) override {
        if (fence) *fence = C2Fence();
        std::lock_guard<std::mutex> guard(mLock);
        if (!mMapped) return C2_NOT_FOUND;
        --mMapped;
        return C2_OK;
    }
    C2Allocator::id_t getAllocatorId() const override { return mAllocator; }
    const C2Handle* handle() const override { return &mHandle; }
    bool equals(const std::shared_ptr<const C2GraphicAllocation>& other) const override {
        return other && other->handle() == handle();
    }

private:
    uint32_t mFormat;
    uint32_t mStride = 0;
    size_t mSize = 0;
    uint8_t* mMemory = nullptr;
    C2Allocator::id_t mAllocator;
    HostGrallocHandle mHandle{};
    std::mutex mLock;
    int mMapped = 0;
};
}  // namespace

class C2AllocatorGralloc::Impl {
public:
    explicit Impl(id_t id) : traits(graphic_traits("android.allocator.gralloc", id)) {}
    std::shared_ptr<const Traits> traits;
};
C2AllocatorGralloc::C2AllocatorGralloc(id_t id, bool) : mImpl(new Impl(id)) {}
C2AllocatorGralloc::~C2AllocatorGralloc() { delete mImpl; }
C2Allocator::id_t C2AllocatorGralloc::getId() const { return mImpl->traits->id; }
C2String C2AllocatorGralloc::getName() const { return mImpl->traits->name; }
std::shared_ptr<const C2Allocator::Traits> C2AllocatorGralloc::getTraits() const { return mImpl->traits; }
c2_status_t C2AllocatorGralloc::newGraphicAllocation(uint32_t width, uint32_t height, uint32_t format, C2MemoryUsage,
                                                     std::shared_ptr<C2GraphicAllocation>* allocation) {
    allocation->reset();
    if (!width || !height || width > 16384 || height > 16384) return C2_BAD_VALUE;
    auto made = std::make_shared<HostGraphicAllocation>(width, height, format, mImpl->traits->id);
    if (!made->valid()) return C2_NO_MEMORY;
    *allocation = made;
    return C2_OK;
}
c2_status_t C2AllocatorGralloc::priorGraphicAllocation(const C2Handle*, std::shared_ptr<C2GraphicAllocation>* allocation) {
    // No handle crosses a process boundary here: every allocation is made in this process.
    allocation->reset();
    return C2_OMITTED;
}
c2_status_t C2AllocatorGralloc::status() const { return C2_OK; }
bool C2AllocatorGralloc::CheckHandle(const C2Handle* const handle) {
    return handle && handle->numFds == 0 && handle->numInts == kHostGrallocInts && handle->data[0] == kHostGrallocMagic;
}

class C2AllocatorAhwb::Impl {
public:
    explicit Impl(id_t id) : traits(graphic_traits("android.allocator.ahwb", id)) {}
    std::shared_ptr<const Traits> traits;
};
C2AllocatorAhwb::C2AllocatorAhwb(id_t id) : mImpl(new Impl(id)) {}
C2AllocatorAhwb::~C2AllocatorAhwb() { delete mImpl; }
C2Allocator::id_t C2AllocatorAhwb::getId() const { return mImpl->traits->id; }
C2String C2AllocatorAhwb::getName() const { return mImpl->traits->name; }
std::shared_ptr<const C2Allocator::Traits> C2AllocatorAhwb::getTraits() const { return mImpl->traits; }
c2_status_t C2AllocatorAhwb::newGraphicAllocation(uint32_t, uint32_t, uint32_t, C2MemoryUsage,
                                                  std::shared_ptr<C2GraphicAllocation>* allocation) {
    allocation->reset();
    return C2_OMITTED;
}
c2_status_t C2AllocatorAhwb::priorGraphicAllocation(const C2Handle*, std::shared_ptr<C2GraphicAllocation>* allocation) {
    allocation->reset();
    return C2_OMITTED;
}
c2_status_t C2AllocatorAhwb::status() const { return C2_NO_INIT; }

// Gralloc handles inside C2 handles: no gralloc handle exists here.
native_handle_t* UnwrapNativeCodec2GrallocHandle(const C2Handle* const) { return nullptr; }
C2Handle* WrapNativeCodec2GrallocHandle(const native_handle_t* const, uint32_t, uint32_t, uint32_t, uint64_t, uint32_t,
                                        uint32_t, uint64_t, uint32_t) {
    return nullptr;
}
void _UnwrapNativeCodec2GrallocMetadata(const C2Handle* const, uint32_t* width, uint32_t* height, uint32_t* format,
                                        uint64_t* usage, uint32_t* stride, uint32_t* generation, uint64_t* igbp_id,
                                        uint32_t* igbp_slot) {
    *width = *height = *format = *stride = *generation = *igbp_slot = 0;
    *usage = *igbp_id = 0;
}
bool C2AllocatorAhwb::CheckHandle(const C2Handle* const) { return false; }

// The blob allocator makes linear blocks out of gralloc BLOB buffers.
C2AllocatorBlob::C2AllocatorBlob(id_t id)
    : mTraits(std::make_shared<Traits>(Traits{"android.allocator.blob", id, LINEAR, C2MemoryUsage(0), C2MemoryUsage(0)})) {}
C2AllocatorBlob::~C2AllocatorBlob() {}
C2Allocator::id_t C2AllocatorBlob::getId() const { return mTraits->id; }
C2String C2AllocatorBlob::getName() const { return mTraits->name; }
std::shared_ptr<const C2Allocator::Traits> C2AllocatorBlob::getTraits() const { return mTraits; }
c2_status_t C2AllocatorBlob::newLinearAllocation(uint32_t, C2MemoryUsage, std::shared_ptr<C2LinearAllocation>* allocation) {
    allocation->reset();
    return C2_OMITTED;
}
c2_status_t C2AllocatorBlob::priorLinearAllocation(const C2Handle*, std::shared_ptr<C2LinearAllocation>* allocation) {
    allocation->reset();
    return C2_OMITTED;
}
bool C2AllocatorBlob::CheckHandle(const C2Handle* const) { return false; }

}  // namespace android

// Futex-shared sync memory between a codec HAL and its client's Surface.
C2SyncVariables* C2SurfaceSyncMemory::mem() { return mMem; }
int C2SyncVariables::lock() { return -ENOSYS; }
int C2SyncVariables::unlock() { return -ENOSYS; }
uint32_t C2SyncVariables::getWaitIdLocked() { return 0; }
c2_status_t C2SyncVariables::waitForChange(uint32_t, c2_nsecs_t) { return C2_OMITTED; }

// Output surfaces (BufferQueue and the AIDL graphic buffer allocator).
class C2BufferQueueBlockPool::Impl {};
C2BufferQueueBlockPool::C2BufferQueueBlockPool(const std::shared_ptr<C2Allocator>& allocator, const local_id_t localId)
    : mAllocator(allocator), mLocalId(localId) {}
C2BufferQueueBlockPool::~C2BufferQueueBlockPool() {}
c2_status_t C2BufferQueueBlockPool::fetchGraphicBlock(uint32_t, uint32_t, uint32_t, C2MemoryUsage,
                                                      std::shared_ptr<C2GraphicBlock>* block) {
    block->reset();
    return C2_OMITTED;
}
c2_status_t C2BufferQueueBlockPool::fetchGraphicBlock(uint32_t, uint32_t, uint32_t, C2MemoryUsage,
                                                      std::shared_ptr<C2GraphicBlock>* block, C2Fence*) {
    block->reset();
    return C2_OMITTED;
}
void C2BufferQueueBlockPool::setRenderCallback(const OnRenderCallback&) {}
void C2BufferQueueBlockPool::configureProducer(const android::sp<HGraphicBufferProducer>&) {}
void C2BufferQueueBlockPool::configureProducer(const android::sp<HGraphicBufferProducer>&, native_handle_t*, uint64_t, uint32_t, uint64_t) {}
void C2BufferQueueBlockPool::getConsumerUsage(uint64_t* consumerUsage) { *consumerUsage = 0; }
void C2BufferQueueBlockPool::invalidate() {}
void C2BufferQueueBlockPool::setDeferDeallocationAfterStop() {}
void C2BufferQueueBlockPool::clearDeferredBlocks() {}

C2IgbaBlockPool::C2IgbaBlockPool(const std::shared_ptr<C2Allocator>& allocator,
                                 const std::shared_ptr<::aidl::android::hardware::media::c2::IGraphicBufferAllocator>& igba,
                                 ::android::base::unique_fd&& ufd, const bool blockFence, const local_id_t localId)
    : mAllocator(allocator), mIgba(igba), mBlockFence(blockFence), mLocalId(localId), mValid(false) {
    (void)ufd;
}
c2_status_t C2IgbaBlockPool::fetchGraphicBlock(uint32_t, uint32_t, uint32_t, C2MemoryUsage, std::shared_ptr<C2GraphicBlock>* block) {
    block->reset();
    return C2_OMITTED;
}
c2_status_t C2IgbaBlockPool::fetchGraphicBlock(uint32_t, uint32_t, uint32_t, C2MemoryUsage, std::shared_ptr<C2GraphicBlock>* block,
                                               C2Fence*) {
    block->reset();
    return C2_OMITTED;
}
void C2IgbaBlockPool::invalidate() { mValid = false; }

// libnativewindow's AHardwareBuffer (gralloc buffers): none can be allocated.
extern "C" int AHardwareBuffer_allocate(const AHardwareBuffer_Desc*, AHardwareBuffer** outBuffer) {
    *outBuffer = nullptr;
    return -ENODEV;
}
extern "C" int AHardwareBuffer_isSupported(const AHardwareBuffer_Desc*) { return 0; }
extern "C" void AHardwareBuffer_release(AHardwareBuffer*) {}
extern "C" void AHardwareBuffer_acquire(AHardwareBuffer*) {}
extern "C" void AHardwareBuffer_describe(const AHardwareBuffer*, AHardwareBuffer_Desc* desc) {
    if (desc) *desc = AHardwareBuffer_Desc{};
}
extern "C" int AHardwareBuffer_lockPlanes(AHardwareBuffer*, uint64_t, int32_t, const ARect*, AHardwareBuffer_Planes*) { return -ENODEV; }
extern "C" int AHardwareBuffer_unlock(AHardwareBuffer*, int32_t* fence) {
    if (fence) *fence = -1;
    return -ENODEV;
}
