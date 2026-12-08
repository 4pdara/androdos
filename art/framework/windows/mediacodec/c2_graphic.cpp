// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The graphic-buffer side of the Codec2 vndk for this audio milestone
// (art/framework/MEDIA-HOST.md). On Android, graphic blocks come from
// gralloc (the allocator HAL and mapper), AHardwareBuffer (libnativewindow)
// and output Surfaces (BufferQueue, AIDL IGraphicBufferAllocator), with
// sync fences and futex-shared sync memory. None of that exists here yet;
// video decoders (milestone 3) need it, over the host buffer queue and D3D11.
// Until then the platform allocator store keeps every original allocator id,
// and the graphic ones report that they cannot allocate: a graphic block
// request fails as on a device without the gralloc HAL. Linear (audio)
// blocks are the dma-buf heap allocator's (original C2DmaBufAllocator.cpp).
#include <C2AllocatorBlob.h>
#include <C2AllocatorGralloc.h>
#include <C2BqBufferPriv.h>
#include <C2IgbaBufferPriv.h>
#include <C2SurfaceSyncObj.h>
#include <codec2/common/HalSelection.h>
#include <android/hardware_buffer.h>
#include <ui/Fence.h>
#include <cerrno>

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
c2_status_t C2AllocatorGralloc::newGraphicAllocation(uint32_t, uint32_t, uint32_t, C2MemoryUsage,
                                                     std::shared_ptr<C2GraphicAllocation>* allocation) {
    allocation->reset();
    return C2_OMITTED;
}
c2_status_t C2AllocatorGralloc::priorGraphicAllocation(const C2Handle*, std::shared_ptr<C2GraphicAllocation>* allocation) {
    allocation->reset();
    return C2_OMITTED;
}
c2_status_t C2AllocatorGralloc::status() const { return C2_NO_INIT; }
bool C2AllocatorGralloc::CheckHandle(const C2Handle* const) { return false; }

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
