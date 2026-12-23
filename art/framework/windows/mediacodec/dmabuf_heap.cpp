// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The host dma-buf heap behind the original C2DmaBufAllocator.cpp
// (BufferAllocator/BufferAllocator.h): Alloc returns the descriptor of a new
// zero-filled shareable memory object of the requested size, which the
// allocator maps with mmap and releases with native_handle_close, as with a
// kernel dma-buf. It allocates one per linear block: every compressed access
// unit and every decoded sound buffer of a playback.
// Windows: the object is memory of this process, which is where every codec
// and its client run, and its descriptor is a number of this heap (far above
// any C runtime descriptor). The three calls that take one know them: mmap
// and munmap (win32/mman.cpp) and the close and dup of libcutils'
// native_handle.cpp (compiled against AndroDosMediaClose and
// AndroDosMediaDup, scripts/media-codec-build.py). The object lives until its
// last descriptor is closed and its last view unmapped. (Before, each was a
// temporary file, because the C runtime refuses to own a pagefile section:
// one block cost a file's creation, mapping and deletion, 200 of them in the
// first tenths of a second of a clip, on both decoders' threads, which then
// stood still together whenever the disk did; MEDIA-HOST.md, "Pictures late
// at the start: the decoders' temporary files".)
// Linux reference: a memfd.
#include <BufferAllocator/BufferAllocator.h>
#include <cerrno>
#include <cstdint>
#ifdef _WIN32
#include <io.h>
#include <malloc.h>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#ifdef _WIN32
namespace {
constexpr size_t kPage = 4096;
constexpr int kFirstDescriptor = 0x40000000;   // the C runtime has at most 8192 descriptors

struct Object {
    explicit Object(size_t length) : size((length + kPage - 1) / kPage * kPage), memory(_aligned_malloc(size, kPage)) {
        if (memory) std::memset(memory, 0, size);
    }
    ~Object() { _aligned_free(memory); }
    Object(const Object&) = delete;
    Object& operator=(const Object&) = delete;
    const size_t size;
    void* const memory;
};

struct Heap {
    std::mutex lock;
    std::map<int, std::shared_ptr<Object>> descriptors;
    std::multimap<uintptr_t, std::shared_ptr<Object>> views;   // by the address mmap returned
    int next = kFirstDescriptor;
    // A new descriptor of the object (with the lock held).
    int add(std::shared_ptr<Object> object) {
        while (descriptors.count(next)) next = next == INT32_MAX ? kFirstDescriptor : next + 1;
        const int fd = next;
        descriptors.emplace(fd, std::move(object));
        next = next == INT32_MAX ? kFirstDescriptor : next + 1;
        return fd;
    }
};
Heap& heap() {
    static Heap* made = new Heap;   // codecs may still release blocks while the process ends
    return *made;
}
}  // namespace

// mmap of a descriptor of this heap: false when fd is not one (a C runtime
// descriptor, mapped by win32/mman.cpp). *address is null, with errno set, if
// the object does not hold the range.
bool AndroDosMediaHeapMap(int fd, size_t length, long long offset, void** address) {
    if (fd < kFirstDescriptor) return false;
    *address = nullptr;
    Heap& h = heap();
    std::lock_guard<std::mutex> guard(h.lock);
    auto found = h.descriptors.find(fd);
    if (found == h.descriptors.end()) {
        errno = EBADF;
        return true;
    }
    const std::shared_ptr<Object>& object = found->second;
    if (offset < 0 || static_cast<unsigned long long>(offset) >= object->size || length > object->size - static_cast<size_t>(offset)) {
        errno = ENOMEM;
        return true;
    }
    void* view = static_cast<uint8_t*>(object->memory) + offset;
    h.views.emplace(reinterpret_cast<uintptr_t>(view), object);
    *address = view;
    return true;
}

// munmap of a view of this heap: false when the address is not one.
bool AndroDosMediaHeapUnmap(void* address) {
    std::shared_ptr<Object> object;   // freed after the lock, if this was its last use
    Heap& h = heap();
    std::lock_guard<std::mutex> guard(h.lock);
    auto found = h.views.find(reinterpret_cast<uintptr_t>(address));
    if (found == h.views.end()) return false;
    object = std::move(found->second);
    h.views.erase(found);
    return true;
}

// close and dup as libcutils' native_handle.cpp calls them: of a descriptor
// of this heap, or of the C runtime (a fence's, a file's).
extern "C" int AndroDosMediaClose(int fd) {
    if (fd < kFirstDescriptor) return _close(fd);
    std::shared_ptr<Object> object;
    Heap& h = heap();
    std::lock_guard<std::mutex> guard(h.lock);
    auto found = h.descriptors.find(fd);
    if (found == h.descriptors.end()) {
        errno = EBADF;
        return -1;
    }
    object = std::move(found->second);
    h.descriptors.erase(found);
    return 0;
}

extern "C" int AndroDosMediaDup(int fd) {
    if (fd < kFirstDescriptor) return _dup(fd);
    Heap& h = heap();
    std::lock_guard<std::mutex> guard(h.lock);
    auto found = h.descriptors.find(fd);
    if (found == h.descriptors.end()) {
        errno = EBADF;
        return -1;
    }
    return h.add(found->second);
}
#endif

int BufferAllocator::Alloc(const std::string& heap_name, size_t len, unsigned int heap_flags, size_t legacy_align) {
    (void)heap_flags; (void)legacy_align;
    // The heaps C2DmaBufAllocator asks for by default: the system heap,
    // cached or uncached (CPU access is coherent here either way).
    if (heap_name != "system" && heap_name != "system-uncached") return -ENOENT;
    if (len == 0) return -EINVAL;
#ifdef _WIN32
    if (len > SIZE_MAX - kPage) return -ENOMEM;
    auto object = std::make_shared<Object>(len);
    if (!object->memory) return -ENOMEM;
    Heap& h = heap();
    std::lock_guard<std::mutex> guard(h.lock);
    return h.add(std::move(object));
#else
    const int fd = memfd_create("androdos-dmabuf", MFD_CLOEXEC);
    if (fd < 0) return -errno;
    if (ftruncate(fd, static_cast<off_t>(len)) != 0) {
        const int error = errno;
        close(fd);
        return -error;
    }
    return fd;
#endif
}

int BufferAllocator::AllocSystem(bool cpu_access_needed, size_t len, unsigned int heap_flags, size_t legacy_align) {
    return Alloc(cpu_access_needed ? "system" : "system-uncached", len, heap_flags, legacy_align);
}
