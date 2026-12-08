#pragma once
// libbinder's MemoryDealer hands out pieces of an ashmem heap to share with
// another process. The media units ask for one only to wrap a DataSource for
// the media.extractor service (RemoteDataSource), which does not run here;
// the pieces are process memory.
#include <stddef.h>
#include <vector>
#include <binder/IMemory.h>
#include <utils/RefBase.h>
namespace android {
class MemoryDealer : public RefBase {
public:
    MemoryDealer(size_t size, const char* name = nullptr, uint32_t flags = 0) : mSize(size) { (void)name; (void)flags; }
    sp<IMemory> allocate(size_t size) {
        if (size > mSize) return nullptr;
        return sp<HeapMemory>::make(size);
    }
    // The heap the pieces come from (its size is the dealer's capacity).
    sp<IMemoryHeap> getMemoryHeap() const { return sp<Heap>::make(mSize); }
private:
    class Heap : public IMemoryHeap {
    public:
        explicit Heap(size_t size) : mSize(size) {}
        void* getBase() const override { return nullptr; }
        size_t getSize() const override { return mSize; }
    private:
        size_t mSize;
    };
    class HeapMemory : public IMemory {
    public:
        explicit HeapMemory(size_t size) : mData(size) {}
        void* unsecurePointer() const override { return const_cast<uint8_t*>(mData.data()); }
        size_t size() const override { return mData.size(); }
    private:
        std::vector<uint8_t> mData;
    };
    size_t mSize;
};
}  // namespace android
