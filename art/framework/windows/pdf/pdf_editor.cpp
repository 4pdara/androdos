// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.graphics.pdf.PdfEditor (hidden; the print spooler's class): hwui's
// original jni/pdf/PdfEditor.cpp and PdfUtils.cpp over this library's PDFium.
// The class loads no library itself; the VM's stand-in of nativeOpen does
// (art/windows/java/framework_services.cpp).
#include "pdf/PdfEditor.cpp"
#include <nativehelper/jni_macros.h>
#include <unordered_map>
#include "pdf_lock.h"

extern "C" void AndroDosPdfForget(int fd);

namespace {
// The descriptor each open document reads: it stays Java's.
std::unordered_map<jlong, jint> documents;

jlong open_document(JNIEnv* env, jclass type, jint fd, jlong size) {
    const jlong document = android::nativeOpen(env, type, fd, size);
    if (env->ExceptionCheck()) AndroDosPdfForget(fd);
    else documents[document] = fd;
    return document;
}
void close_document(JNIEnv* env, jclass type, jlong document) {
    android::nativeClose(env, type, document);
    auto found = documents.find(document);
    if (found == documents.end()) return;
    AndroDosPdfForget(found->second);
    documents.erase(found);
}
void save_document(JNIEnv* env, jclass type, jlong document, jint fd) {
    android::nativeWrite(env, type, document, fd);
    AndroDosPdfForget(fd);
}
}  // namespace

#define NATIVE(name, signature, function) MAKE_JNI_NATIVE_METHOD(name, signature, AndroDosPdfLocked<function>::Call)

bool AndroDosRegisterPdfEditor(JNIEnv* env) {
    using namespace android;
    gPointClassInfo.x = GetFieldIDOrDie(env, FindClassOrDie(env, "android/graphics/Point"), "x", "I");
    gPointClassInfo.y = GetFieldIDOrDie(env, FindClassOrDie(env, "android/graphics/Point"), "y", "I");
    jclass rect = FindClassOrDie(env, "android/graphics/Rect");
    gRectClassInfo.left = GetFieldIDOrDie(env, rect, "left", "I");
    gRectClassInfo.top = GetFieldIDOrDie(env, rect, "top", "I");
    gRectClassInfo.right = GetFieldIDOrDie(env, rect, "right", "I");
    gRectClassInfo.bottom = GetFieldIDOrDie(env, rect, "bottom", "I");
    const JNINativeMethod methods[] = {
        NATIVE("nativeOpen", "(IJ)J", ::open_document),
        NATIVE("nativeClose", "(J)V", ::close_document),
        NATIVE("nativeGetPageCount", "(J)I", nativeGetPageCount),
        NATIVE("nativeRemovePage", "(JI)I", nativeRemovePage),
        NATIVE("nativeWrite", "(JI)V", ::save_document),
        NATIVE("nativeSetTransformAndClip", "(JIJIIII)V", nativeSetTransformAndClip),
        NATIVE("nativeGetPageSize", "(JILandroid/graphics/Point;)V", nativeGetPageSize),
        NATIVE("nativeScaleForPrinting", "(J)Z", nativeScaleForPrinting),
        NATIVE("nativeGetPageMediaBox", "(JILandroid/graphics/Rect;)Z", nativeGetPageMediaBox),
        NATIVE("nativeSetPageMediaBox", "(JILandroid/graphics/Rect;)V", nativeSetPageMediaBox),
        NATIVE("nativeGetPageCropBox", "(JILandroid/graphics/Rect;)Z", nativeGetPageCropBox),
        NATIVE("nativeSetPageCropBox", "(JILandroid/graphics/Rect;)V", nativeSetPageCropBox),
    };
    return jniRegisterNativeMethods(env, "android/graphics/pdf/PdfEditor", methods, sizeof(methods) / sizeof(methods[0])) >= 0;
}
