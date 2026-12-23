// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.util.jar.StrictJarFile's natives, which the original verifier of old
// apps' JAR (v1) signatures reads the APK with (ApkSignatureVerifier: a split
// set at installation, PackageInfo's signatures). As the original
// core/jni/android_util_jar_StrictJarFile.cpp over the same libziparchive,
// except that the descriptor is one of libcore's own table
// (art/windows/java/owned_files.cpp): the archive owns a C runtime descriptor
// for the same file.
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <jni.h>
#include <nativehelper/JNIHelp.h>
#include <nativehelper/ScopedLocalRef.h>
#include <nativehelper/ScopedUtfChars.h>
#include <nativehelper/jni_macros.h>
#include <ziparchive/zip_archive.h>
#include <memory>
#include <string>
#include "guest_system_mount.hpp"

namespace {
jclass entry_class = nullptr;
jmethodID entry_constructor = nullptr;

struct Iteration {
    void* cookie = nullptr;
    ~Iteration() { EndIteration(cookie); }
};

ZipArchiveHandle archive(jlong handle) { return reinterpret_cast<ZipArchiveHandle>(handle); }

jlong fail(JNIEnv* env, int32_t error) {
    jniThrowException(env, "java/io/IOException", ErrorCodeString(error));
    return -1;
}

jobject new_entry(JNIEnv* env, const ZipEntry& entry, jstring name) {
    return env->NewObject(entry_class, entry_constructor, name, nullptr, static_cast<jlong>(entry.crc32), static_cast<jlong>(entry.compressed_length),
                          static_cast<jlong>(entry.uncompressed_length), static_cast<jint>(entry.method), static_cast<jint>(0), nullptr,
                          static_cast<jlong>(entry.offset));
}

// A C runtime descriptor for the file one of libcore's descriptors names, or -1.
int runtime_descriptor(jint descriptor) {
    using FileHandle = HANDLE (*)(jint);
    static const FileHandle file_handle = [] {
        HMODULE javacore = GetModuleHandleW(L"libjavacore.so");
        return javacore ? reinterpret_cast<FileHandle>(reinterpret_cast<void*>(GetProcAddress(javacore, "AndroDosGuestFileHandle"))) : nullptr;
    }();
    const HANDLE file = file_handle ? file_handle(descriptor) : nullptr;
    if (!file) return -1;
    const int result = _open_osfhandle(reinterpret_cast<intptr_t>(file), _O_RDONLY | _O_BINARY);
    if (result < 0) CloseHandle(file);
    return result;
}

// static long nativeOpenJarFile(String name, int fd)
jlong open_jar(JNIEnv* env, jclass, jstring name, jint descriptor) {
    ScopedUtfChars text(env, name);
    if (!text.c_str()) return -1;
    const int file = runtime_descriptor(descriptor);
    if (file < 0) return fail(env, -1);
    ZipArchiveHandle handle = nullptr;
    if (const int32_t error = OpenArchiveFd(file, text.c_str(), &handle, true)) {
        CloseArchive(handle);
        return fail(env, error);
    }
    return reinterpret_cast<jlong>(handle);
}

// static long nativeStartIteration(long nativeHandle, String prefix)
jlong start_iteration(JNIEnv* env, jclass, jlong handle, jstring prefix) {
    ScopedUtfChars text(env, prefix);
    if (!text.c_str()) return -1;
    auto iteration = std::make_unique<Iteration>();
    if (const int32_t error = StartIteration(archive(handle), &iteration->cookie, text.c_str(), "")) return fail(env, error);
    return reinterpret_cast<jlong>(iteration.release());
}

// static ZipEntry nativeNextEntry(long iterationHandle): null at the end, which ends the iteration.
jobject next_entry(JNIEnv* env, jclass, jlong handle) {
    auto* iteration = reinterpret_cast<Iteration*>(handle);
    ZipEntry entry;
    std::string name;
    if (Next(iteration->cookie, &entry, &name)) {
        delete iteration;
        return nullptr;
    }
    ScopedLocalRef<jstring> text(env, env->NewStringUTF(name.c_str()));
    return text.get() ? new_entry(env, entry, text.get()) : nullptr;
}

// static ZipEntry nativeFindEntry(long nativeHandle, String entryName)
jobject find_entry(JNIEnv* env, jclass, jlong handle, jstring name) {
    ScopedUtfChars text(env, name);
    ZipEntry entry;
    return text.c_str() && !FindEntry(archive(handle), text.c_str(), &entry) ? new_entry(env, entry, name) : nullptr;
}

// static void nativeClose(long nativeHandle)
void close_jar(JNIEnv*, jclass, jlong handle) { CloseArchive(archive(handle)); }

JNINativeMethod methods[] = {
    MAKE_JNI_NATIVE_METHOD("nativeOpenJarFile", "(Ljava/lang/String;I)J", open_jar),
    MAKE_JNI_NATIVE_METHOD("nativeStartIteration", "(JLjava/lang/String;)J", start_iteration),
    MAKE_JNI_NATIVE_METHOD("nativeNextEntry", "(J)Ljava/util/zip/ZipEntry;", next_entry),
    MAKE_JNI_NATIVE_METHOD("nativeFindEntry", "(JLjava/lang/String;)Ljava/util/zip/ZipEntry;", find_entry),
    MAKE_JNI_NATIVE_METHOD("nativeClose", "(J)V", close_jar),
};
}  // namespace

// A C runtime descriptor to read the file of a guest or host path, or -1
// (ObbScanner: the original opens the path itself).
int AndroDosOpenGuestFile(const char* path) {
    const int size = path ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, nullptr, 0) : 0;
    if (size <= 1) return -1;
    std::wstring wide(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide.data(), size);
    wide.resize(wide.size() - 1);
    for (auto& c : wide) if (c == L'/') c = L'\\';
    if (adr_system_mount::translate(wide) == ERROR_INVALID_NAME) return -1;  // any other name stays as it is
    return _wopen(wide.c_str(), _O_RDONLY | _O_BINARY);
}

bool AndroDosRegisterStrictJar(JNIEnv* env) {
    ScopedLocalRef<jclass> entry(env, env->FindClass("java/util/zip/ZipEntry"));
    if (!entry.get()) return false;
    entry_class = static_cast<jclass>(env->NewGlobalRef(entry.get()));
    entry_constructor = env->GetMethodID(entry.get(), "<init>", "(Ljava/lang/String;Ljava/lang/String;JJJII[BJ)V");
    ScopedLocalRef<jclass> type(env, env->FindClass("android/util/jar/StrictJarFile"));
    return entry_class && entry_constructor && type.get() && env->RegisterNatives(type.get(), methods, sizeof(methods) / sizeof(methods[0])) == JNI_OK &&
        !env->ExceptionCheck();
}
