// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What libpdfclient and PDFium need from the system (art/framework/PDF-HOST.md):
// the app's file descriptors, bitmaps, and a bound on memory.
#include <windows.h>
#include <jni.h>
#include <malloc.h>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <unordered_map>
#include <android/bitmap.h>
#include "ndk_assets.h"

namespace {
template <class Function> Function from(const wchar_t* module, const char* name) {
    HMODULE handle = GetModuleHandleW(module);
    return handle ? reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(handle, name))) : nullptr;
}

// A duplicate handle per descriptor in use: PDFium reads a document in small
// blocks. Descriptor numbers are never used twice (owned_files.cpp), and
// libpdfclient owns the descriptors Java detached for it until it closes them.
// PdfEditor's stay Java's; AndroDosPdfForget drops their handles.
std::mutex files_lock;
std::unordered_map<int, HANDLE> files;

HANDLE file(int fd) {
    std::lock_guard<std::mutex> guard(files_lock);
    auto found = files.find(fd);
    if (found != files.end()) return found->second;
    static const auto open = from<HANDLE (*)(jint)>(L"libjavacore.so", "AndroDosGuestFileHandle");
    HANDLE handle = open && fd >= 0 ? open(fd) : nullptr;
    if (handle && GetFileType(handle) != FILE_TYPE_DISK) {
        CloseHandle(handle);
        handle = nullptr;
    }
    if (handle) files.emplace(fd, handle);
    else errno = EBADF;
    return handle;
}
}  // namespace

extern "C" void AndroDosPdfForget(int fd) {
    std::lock_guard<std::mutex> guard(files_lock);
    auto found = files.find(fd);
    if (found == files.end()) return;
    CloseHandle(found->second);
    files.erase(found);
}
// Positions are 32-bit, as PDFium's own (unsigned long): a file of 2 GB and
// more cannot be positioned in, and is refused as unreadable.
extern "C" long AndroDosPdfSeek(int fd, long offset, int whence) {
    HANDLE handle = file(fd);
    if (!handle) return -1;
    LARGE_INTEGER distance, position;
    distance.QuadPart = offset;
    const DWORD method = whence == SEEK_SET ? FILE_BEGIN : whence == SEEK_CUR ? FILE_CURRENT : FILE_END;
    if (!SetFilePointerEx(handle, distance, &position, method)) {
        errno = EINVAL;
        return -1;
    }
    if (position.QuadPart > LONG_MAX) {
        errno = EOVERFLOW;
        return -1;
    }
    return static_cast<long>(position.QuadPart);
}
extern "C" long AndroDosPdfRead(int fd, void* buffer, size_t size) {
    HANDLE handle = file(fd);
    DWORD count = 0;
    if (!handle) return -1;
    if (!ReadFile(handle, buffer, size > LONG_MAX ? LONG_MAX : static_cast<DWORD>(size), &count, nullptr)) {
        if (GetLastError() == ERROR_HANDLE_EOF) return 0;
        errno = EIO;
        return -1;
    }
    return static_cast<long>(count);
}
extern "C" long AndroDosPdfReadAt(int fd, void* buffer, size_t size, unsigned long position) {
    if (position > LONG_MAX || AndroDosPdfSeek(fd, static_cast<long>(position), SEEK_SET) < 0) return -1;
    return AndroDosPdfRead(fd, buffer, size);
}
extern "C" long AndroDosPdfWrite(int fd, const void* buffer, size_t size) {
    HANDLE handle = file(fd);
    DWORD count = 0;
    if (!handle) return -1;
    if (!WriteFile(handle, buffer, size > LONG_MAX ? LONG_MAX : static_cast<DWORD>(size), &count, nullptr)) {
        errno = GetLastError() == ERROR_DISK_FULL ? ENOSPC : EIO;
        return -1;
    }
    return static_cast<long>(count);
}
extern "C" int AndroDosPdfSync(int fd) {
    HANDLE handle = file(fd);
    return handle && FlushFileBuffers(handle) ? 0 : -1;
}
extern "C" int AndroDosPdfClose(int fd) {
    AndroDosPdfForget(fd);
    static const auto close = from<bool (*)(jint)>(L"libjavacore.so", "AndroDosGuestCloseFile");
    if (close && close(fd)) return 0;
    errno = EBADF;
    return -1;
}

namespace {
const AndroDosNdkBitmaps* bitmaps() {
    static const AndroDosNdkBitmaps* table = [] {
        const auto get = from<const AndroDosNdkBitmaps* (*)()>(L"AndroDosFrameworkResources.dll", "AndroDosNdkBitmapFunctions");
        const AndroDosNdkBitmaps* found = get ? get() : nullptr;
        return found && found->size >= sizeof(*found) ? found : nullptr;
    }();
    return table;
}
static_assert(sizeof(AndroidBitmapInfo) == sizeof(AndroDosBitmapInfo));
}  // namespace
extern "C" int AndroidBitmap_getInfo(JNIEnv* env, jobject bitmap, AndroidBitmapInfo* info) {
    *info = {};
    return bitmaps() ? bitmaps()->get_info(env, bitmap, reinterpret_cast<AndroDosBitmapInfo*>(info)) : -1;
}
extern "C" int AndroidBitmap_lockPixels(JNIEnv* env, jobject bitmap, void** pixels) {
    return bitmaps() ? bitmaps()->lock_pixels(env, bitmap, pixels) : -1;
}
extern "C" int AndroidBitmap_unlockPixels(JNIEnv* env, jobject bitmap) {
    return bitmaps() ? bitmaps()->unlock_pixels(env, bitmap) : -1;
}

// PDFium's own heap (its streams, bitmaps and page contents), for all of the
// app's documents together. PDFium asks for a large optional block in a way
// that may fail (an image is then left out) and ends the process, the app's
// own, when it cannot go on, as on a device.
namespace {
constexpr size_t kHeapLimit = size_t{1} << 30;
std::atomic<size_t> heap{0};
bool reserve(size_t size) {
    size_t used = heap.load(std::memory_order_relaxed);
    do {
        if (used > kHeapLimit || size > kHeapLimit - used) {
            static std::atomic<bool> told{false};
            if (!told.exchange(true)) std::fprintf(stderr, "ANDRODOS_PDF heap limit reached\n");
            return false;
        }
    } while (!heap.compare_exchange_weak(used, used + size, std::memory_order_relaxed));
    return true;
}
// The heap counts what the allocator says each block has.
void* counted(void* block, size_t asked) {
    if (!block) {
        heap.fetch_sub(asked, std::memory_order_relaxed);
        return nullptr;
    }
    heap.fetch_add(_msize(block) - asked, std::memory_order_relaxed);
    return block;
}
}  // namespace
extern "C" void* AndroDosPdfMalloc(size_t size) {
    return reserve(size) ? counted(std::malloc(size), size) : nullptr;
}
extern "C" void* AndroDosPdfCalloc(size_t count, size_t size) {
    size_t total;
    if (__builtin_mul_overflow(count, size, &total) || !reserve(total)) return nullptr;
    return counted(std::calloc(count, size), total);
}
extern "C" void AndroDosPdfFree(void* block) {
    if (!block) return;
    heap.fetch_sub(_msize(block), std::memory_order_relaxed);
    std::free(block);
}
extern "C" void* AndroDosPdfRealloc(void* block, size_t size) {
    if (!block) return AndroDosPdfMalloc(size);
    const size_t before = _msize(block);
    if (!size) {
        AndroDosPdfFree(block);
        return nullptr;
    }
    if (!reserve(size)) return nullptr;
    void* moved = counted(std::realloc(block, size), size);
    if (moved) heap.fetch_sub(before, std::memory_order_relaxed);
    return moved;
}

// PdfUtils.cpp counts its documents and starts and ends PDFium with them.
// Here PdfRenderer shares it: it starts with the library and stays.
extern "C" void AndroDosPdfKeepLibrary() {}
