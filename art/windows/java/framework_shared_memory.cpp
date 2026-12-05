// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Portions reproduced from AOSP frameworks/base (Apache-2.0), commit
// 99b01a65cc4c104933788b3143285ab6bae65827:
//   core/jni/com_android_internal_os_ApplicationSharedMemory.cpp
//   core/jni/android_app_PropertyInvalidatedCache.{h,cpp}
// The data layouts (SharedMemory, SystemFeaturesCache, NonceStore/CacheNonce)
// and the PropertyInvalidatedCache semantics are kept as in AOSP; only the
// memory provider differs.
//
// Windows memory provider: on a device system_server creates an ashmem region
// and passes its descriptor to bindApplication. Here the host creates it with
// the original ApplicationSharedMemory.create(), backed by a pagefile section.
// Section descriptors live in their own small namespace (32-63), which the
// hosted libcore file table (IDs from 64) never issues, so libcore close() on
// one reports EBADF instead of closing an unrelated file. A section stays
// alive until process exit (one per process, under 9 KB).
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>

namespace {
// ---- android_app_PropertyInvalidatedCache.h (AOSP) ----
class alignas(8) NonceStore {
  protected:
    typedef signed char block_t;
    typedef std::atomic<int64_t> nonce_t;
    static_assert(nonce_t::is_always_lock_free == true);
    static constexpr int UNSET = 0;
    const int32_t kMaxNonce;
    const int32_t kMaxByte;
    const int32_t mNonceOffset;
    const int32_t mByteOffset;
    volatile std::atomic<int32_t> mByteHash;
    const int32_t _pad = 0;
    NonceStore(int maxNonce, int maxByte, volatile nonce_t* nonce, volatile block_t* block)
        : kMaxNonce(maxNonce), kMaxByte(maxByte),
          mNonceOffset(static_cast<int32_t>(offset(this, const_cast<nonce_t*>(nonce)))),
          mByteOffset(static_cast<int32_t>(offset(this, const_cast<block_t*>(block)))) {}
  public:
    int getMaxNonce() const {return kMaxNonce;}
    int32_t getMaxByte() const {return kMaxByte;}
    int64_t getNonce(int index) const {return index < 0 || index >= kMaxNonce ? UNSET : nonce()[index].load();}
    bool setNonce(int index, int64_t value) {
        if (index < 0 || index >= kMaxNonce) return false;
        nonce()[index] = value; return true;
    }
    int32_t getHash() const {return mByteHash;}
    int32_t getByteBlock(block_t* block, int32_t len) const {
        std::memcpy(block, const_cast<block_t*>(byteBlock()), std::min(kMaxByte, len)); return mByteHash;
    }
    void setByteBlock(int hash, const block_t* block, int32_t len) {
        std::memcpy(const_cast<block_t*>(byteBlock()), block, std::min(kMaxByte, len)); mByteHash = hash;
    }
  private:
    static size_t offset(void const* base, void const* member) {
        return reinterpret_cast<uintptr_t>(member) - reinterpret_cast<uintptr_t>(base);
    }
    volatile nonce_t* nonce() const {return reinterpret_cast<nonce_t*>(reinterpret_cast<uintptr_t>(this) + mNonceOffset);}
    volatile block_t* byteBlock() const {return reinterpret_cast<block_t*>(reinterpret_cast<uintptr_t>(this) + mByteOffset);}
};
static_assert(sizeof(NonceStore) == 24);
template <int MAX_NONCE, int MAX_BYTE> class CacheNonce : public NonceStore {
    volatile nonce_t mNonce[MAX_NONCE];
    volatile block_t mByteBlock[MAX_BYTE];
  public:
    static constexpr int kMaxNonceCount = MAX_NONCE;
    static constexpr int kMaxByteCount = MAX_BYTE;
    CacheNonce() : NonceStore(MAX_NONCE, MAX_BYTE, &mNonce[0], &mByteBlock[0]) {
        for (int i = 0; i < MAX_NONCE; i++) mNonce[i] = UNSET;
        mByteHash = UNSET;
        std::memset(const_cast<block_t*>(mByteBlock), UNSET, sizeof(mByteBlock));
    }
};
typedef CacheNonce<128, 8192> SystemCacheNonce;
static_assert(sizeof(SystemCacheNonce) == sizeof(NonceStore) + SystemCacheNonce::kMaxNonceCount * 8 +
                                            SystemCacheNonce::kMaxByteCount);

// ---- com_android_internal_os_ApplicationSharedMemory.cpp (AOSP) ----
class alignas(8) SystemFeaturesCache {
  public:
    static constexpr int32_t kMaxSystemFeatures = 512;
    bool writeSystemFeatures(JNIEnv* env, jintArray jfeatures);
    jintArray readSystemFeatures(JNIEnv* env) const {
        const auto length = static_cast<jint>(featuresLength.load(std::memory_order_seq_cst));
        jintArray result = env->NewIntArray(length);
        if (env->ExceptionCheck()) return nullptr;
        env->SetIntArrayRegion(result, 0, length, features.data());
        return result;
    }
  private:
    std::array<int32_t, kMaxSystemFeatures> features = {};
    std::atomic<int64_t> featuresLength = 0;
};
static_assert(sizeof(SystemFeaturesCache) == sizeof(int32_t) * SystemFeaturesCache::kMaxSystemFeatures + sizeof(int64_t));
class alignas(8) SharedMemory {
    volatile std::atomic<int64_t> latestNetworkTime;
    static constexpr int64_t INVALID_NETWORK_TIME = -1;
  public:
    SharedMemory() : latestNetworkTime(INVALID_NETWORK_TIME) {}
    int64_t getNetworkTime() const {return latestNetworkTime;}
    void setNetworkTime(int64_t offset) {latestNetworkTime = offset;}
    SystemFeaturesCache systemFeaturesCache;
    SystemCacheNonce systemPic;
};
static_assert(sizeof(SharedMemory) == 8 + sizeof(SystemFeaturesCache) + sizeof(SystemCacheNonce));
static_assert(offsetof(SharedMemory, systemFeaturesCache) == sizeof(int64_t));

void throw_new(JNIEnv* env, const char* type, const char* message) {
    auto klass = env->FindClass(type);
    if (klass) {env->ThrowNew(klass, message); env->DeleteLocalRef(klass);}
}
bool SystemFeaturesCache::writeSystemFeatures(JNIEnv* env, jintArray jfeatures) {
    if (featuresLength.load(std::memory_order_seq_cst) > 0) {
        throw_new(env, "java/lang/IllegalStateException", "SystemFeaturesCache already written."); return false;
    }
    const int32_t length = env->GetArrayLength(jfeatures);
    if (length > kMaxSystemFeatures) {
        throw_new(env, "java/lang/IllegalArgumentException", "SystemFeaturesCache only supports 512 elements"); return false;
    }
    env->GetIntArrayRegion(jfeatures, 0, length, features.data());
    featuresLength.store(length, std::memory_order_seq_cst);
    return true;
}

// Section descriptors (32-63) and their access.
constexpr jint kFirstSection = 32, kSectionCount = 32;
struct Section {HANDLE handle = nullptr; bool writable = false;};
std::mutex sections_lock;
std::array<Section, kSectionCount> sections;
jint add_section(HANDLE handle, bool writable) {
    std::lock_guard<std::mutex> guard(sections_lock);
    for (jint i = 0; i < kSectionCount; ++i) {
        if (!sections[i].handle) {sections[i] = {handle, writable}; return kFirstSection + i;}
    }
    return -1;
}
Section find_section(jint fd) {
    std::lock_guard<std::mutex> guard(sections_lock);
    if (fd < kFirstSection || fd >= kFirstSection + kSectionCount) return {};
    return sections[fd - kFirstSection];
}

jint shared_create(JNIEnv* env, jclass) {
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                        static_cast<DWORD>(sizeof(SharedMemory)), nullptr);
    if (!section) {throw_new(env, "java/lang/RuntimeException", "Failed to create shared memory section"); return -1;}
    const auto fd = add_section(section, true);
    if (fd < 0) {CloseHandle(section); throw_new(env, "java/lang/RuntimeException", "Shared memory descriptor quota exhausted");}
    return fd;
}
jlong shared_map(JNIEnv* env, jclass, jint fd, jboolean is_mutable) {
    const auto section = find_section(fd);
    if (!section.handle || (is_mutable && !section.writable)) {
        throw_new(env, "java/lang/RuntimeException", "Failed to mmap shared memory: invalid descriptor"); return 0;
    }
    void* view = MapViewOfFile(section.handle, is_mutable ? FILE_MAP_WRITE : FILE_MAP_READ, 0, 0, sizeof(SharedMemory));
    if (!view) {throw_new(env, "java/lang/RuntimeException", "Failed to mmap shared memory"); return 0;}
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(view));
}
void shared_init(JNIEnv*, jclass, jlong ptr) {new (reinterpret_cast<SharedMemory*>(ptr)) SharedMemory();}
void shared_unmap(JNIEnv* env, jclass, jlong ptr) {
    if (!UnmapViewOfFile(reinterpret_cast<void*>(ptr))) throw_new(env, "java/lang/RuntimeException", "Failed to munmap shared memory");
}
// ashmem_set_prot_region(PROT_READ) on a dup: a duplicate handle limited to read access.
jint shared_dup_read_only(JNIEnv* env, jclass, jint fd) {
    const auto section = find_section(fd);
    HANDLE duplicate = nullptr;
    if (!section.handle || !DuplicateHandle(GetCurrentProcess(), section.handle, GetCurrentProcess(), &duplicate,
                                            FILE_MAP_READ, FALSE, 0)) {
        throw_new(env, "java/lang/RuntimeException", "Failed to dup fd"); return -1;
    }
    const auto result = add_section(duplicate, false);
    if (result < 0) {CloseHandle(duplicate); throw_new(env, "java/lang/RuntimeException", "Shared memory descriptor quota exhausted");}
    return result;
}
void shared_set_time(jlong ptr, jlong offset) {reinterpret_cast<SharedMemory*>(ptr)->setNetworkTime(offset);}
jlong shared_get_time(jlong ptr) {return reinterpret_cast<SharedMemory*>(ptr)->getNetworkTime();}
jlong shared_nonce_block(JNIEnv*, jclass, jlong ptr) {
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(&reinterpret_cast<SharedMemory*>(ptr)->systemPic));
}
void shared_write_features(JNIEnv* env, jclass, jlong ptr, jintArray features) {
    reinterpret_cast<SharedMemory*>(ptr)->systemFeaturesCache.writeSystemFeatures(env, features);
}
jintArray shared_read_features(JNIEnv* env, jclass, jlong ptr) {
    return reinterpret_cast<SharedMemory*>(ptr)->systemFeaturesCache.readSystemFeatures(env);
}

// ---- android_app_PropertyInvalidatedCache.cpp (AOSP) ----
NonceStore* nonce_cache(jlong ptr) {return reinterpret_cast<NonceStore*>(ptr);}
jint cache_max_nonce(JNIEnv*, jclass, jlong ptr) {return nonce_cache(ptr)->getMaxNonce();}
jint cache_max_byte(JNIEnv*, jclass, jlong ptr) {return nonce_cache(ptr)->getMaxByte();}
void cache_set_block(JNIEnv* env, jclass, jlong ptr, jint hash, jbyteArray value) {
    if (!value) {throw_new(env, "java/lang/IllegalArgumentException", "null byte block"); return;}
    auto* bytes = env->GetByteArrayElements(value, nullptr);
    if (!bytes) return;
    nonce_cache(ptr)->setByteBlock(hash, bytes, env->GetArrayLength(value));
    env->ReleaseByteArrayElements(value, bytes, JNI_ABORT);
}
jint cache_get_block(JNIEnv* env, jclass, jlong ptr, jint hash, jbyteArray value) {
    if (nonce_cache(ptr)->getHash() == hash) return hash;
    auto* bytes = env->GetByteArrayElements(value, nullptr);
    if (!bytes) return 0;
    const auto result = nonce_cache(ptr)->getByteBlock(bytes, env->GetArrayLength(value));
    env->ReleaseByteArrayElements(value, bytes, 0);
    return result;
}
jint cache_block_hash(jlong ptr) {return nonce_cache(ptr)->getHash();}
jlong cache_get_nonce(jlong ptr, jint index) {return nonce_cache(ptr)->getNonce(index);}
jboolean cache_set_nonce(jlong ptr, jint index, jlong value) {return nonce_cache(ptr)->setNonce(index, value) ? JNI_TRUE : JNI_FALSE;}

JNINativeMethod shared_methods[] = {
    MAKE_JNI_NATIVE_METHOD("nativeCreate", "()I", shared_create),
    MAKE_JNI_NATIVE_METHOD("nativeMap", "(IZ)J", shared_map),
    MAKE_JNI_NATIVE_METHOD("nativeInit", "(J)V", shared_init),
    MAKE_JNI_NATIVE_METHOD("nativeUnmap", "(J)V", shared_unmap),
    MAKE_JNI_NATIVE_METHOD("nativeDupAsReadOnly", "(I)I", shared_dup_read_only),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeSetLatestNetworkTimeUnixEpochMillisAtZeroElapsedRealtimeMillis", "(JJ)V", shared_set_time),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetLatestNetworkTimeUnixEpochMillisAtZeroElapsedRealtimeMillis", "(J)J", shared_get_time),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetSystemNonceBlock", "(J)J", shared_nonce_block),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeWriteSystemFeaturesCache", "(J[I)V", shared_write_features),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeReadSystemFeaturesCache", "(J)[I", shared_read_features)
};
JNINativeMethod cache_methods[] = {
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetMaxNonce", "(J)I", cache_max_nonce),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetMaxByte", "(J)I", cache_max_byte),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeSetByteBlock", "(JI[B)V", cache_set_block),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetByteBlock", "(JI[B)I", cache_get_block),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetByteBlockHash", "(J)I", cache_block_hash),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetNonce", "(JI)J", cache_get_nonce),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeSetNonce", "(JIJ)Z", cache_set_nonce)
};
template <size_t N> bool bind(JNIEnv* env, const char* name, JNINativeMethod (&methods)[N]) {
    auto type = env->FindClass(name); if (!type) return false;
    const bool okay = env->RegisterNatives(type, methods, N) == JNI_OK;
    env->DeleteLocalRef(type); return okay && !env->ExceptionCheck();
}
}  // namespace

bool AndroDosRegisterFrameworkSharedMemory(JNIEnv* env) {
    return bind(env, "com/android/internal/os/ApplicationSharedMemory", shared_methods) &&
           bind(env, "android/app/PropertyInvalidatedCache", cache_methods);
}
