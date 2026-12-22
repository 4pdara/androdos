// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libpdfclient.so's JNI_OnLoad (art/framework/PDF-HOST.md): the natives of
// android.graphics.pdf.PdfDocumentProxy, which PdfRenderer and
// PdfRendererPreV work through, are libpdfclient's original functions; a
// device finds them by name. PdfEditor's (pdf_editor.cpp) are hwui's.
#include <jni.h>
#include <nativehelper/JNIHelp.h>
#include <nativehelper/jni_macros.h>
#include <cstdio>
// libpdfclient's own JNI_OnLoad (pdf_document_jni.cc is compiled so): it starts PDFium.
#define JNI_OnLoad AndroDosPdfClientOnLoad
#include "pdf_document_jni.h"
#undef JNI_OnLoad
#include "pdf_lock.h"

std::recursive_mutex& AndroDosPdfLock() {
    static std::recursive_mutex lock;
    return lock;
}
bool AndroDosRegisterPdfEditor(JNIEnv* env);

#define NATIVE(name, signature, function) \
    MAKE_JNI_NATIVE_METHOD(name, signature, AndroDosPdfLocked<Java_android_graphics_pdf_PdfDocumentProxy_##function>::Call)

extern "C" __declspec(dllexport) jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
    const JNINativeMethod methods[] = {
        NATIVE("createFromFd", "(ILjava/lang/String;)Landroid/graphics/pdf/models/jni/LoadPdfResult;", createFromFd),
        NATIVE("destroy", "()V", destroy),
        NATIVE("saveToFd", "(I)Z", saveToFd),
        NATIVE("getPageWidth", "(I)I", getPageWidth),
        NATIVE("getPageHeight", "(I)I", getPageHeight),
        NATIVE("render", "(ILandroid/graphics/Bitmap;IIII[FIIZ)Z", render),
        NATIVE("cloneWithoutSecurity", "(I)Z", cloneWithoutSecurity),
        NATIVE("getPageText", "(I)Ljava/lang/String;", getPageText),
        NATIVE("getPageAltText", "(I)Ljava/util/List;", getPageAltText),
        NATIVE("searchPageText", "(ILjava/lang/String;)Landroid/graphics/pdf/models/jni/MatchRects;", searchPageText),
        NATIVE("selectPageText", "(ILandroid/graphics/pdf/models/jni/SelectionBoundary;Landroid/graphics/pdf/models/jni/SelectionBoundary;)Landroid/graphics/pdf/models/jni/PageSelection;", selectPageText),
        NATIVE("getPageLinks", "(I)Landroid/graphics/pdf/models/jni/LinkRects;", getPageLinks),
        NATIVE("getPageGotoLinks", "(I)Ljava/util/List;", getPageGotoLinks),
        NATIVE("retainPage", "(I)V", retainPage),
        NATIVE("releasePage", "(I)V", releasePage),
        NATIVE("isPdfLinearized", "()Z", isPdfLinearized),
        NATIVE("scaleForPrinting", "()Z", scaleForPrinting),
        NATIVE("getFormType", "()I", getFormType),
        NATIVE("getFormWidgetInfo", "(III)Landroid/graphics/pdf/models/FormWidgetInfo;", getFormWidgetInfo__III),
        NATIVE("getFormWidgetInfo", "(II)Landroid/graphics/pdf/models/FormWidgetInfo;", getFormWidgetInfo__II),
        NATIVE("getFormWidgetInfos", "(I[I)Ljava/util/List;", getFormWidgetInfos),
        NATIVE("clickOnPage", "(III)Ljava/util/List;", clickOnPage),
        NATIVE("setFormFieldText", "(IILjava/lang/String;)Ljava/util/List;", setFormFieldText),
        NATIVE("setFormFieldSelectedIndices", "(II[I)Ljava/util/List;", setFormFieldSelectedIndices),
        NATIVE("getPageAnnotations", "(I)Ljava/util/List;", getPageAnnotations),
        NATIVE("addPageAnnotation", "(ILandroid/graphics/pdf/component/PdfAnnotation;)I", addPageAnnotation),
        NATIVE("removePageAnnotation", "(II)Z", removePageAnnotation),
        NATIVE("updatePageAnnotation", "(IILandroid/graphics/pdf/component/PdfAnnotation;)Z", updatePageAnnotation),
        NATIVE("getPageObjects", "(I)Ljava/util/List;", getPageObjects),
        NATIVE("addPageObject", "(ILandroid/graphics/pdf/component/PdfPageObject;)I", addPageObject),
        NATIVE("updatePageObject", "(IILandroid/graphics/pdf/component/PdfPageObject;)Z", updatePageObject),
        NATIVE("removePageObject", "(II)Z", removePageObject),
    };
    if (jniRegisterNativeMethods(env, "android/graphics/pdf/PdfDocumentProxy", methods, sizeof(methods) / sizeof(methods[0])) < 0 ||
        !AndroDosRegisterPdfEditor(env))
        return JNI_ERR;
    const jint version = AndroDosPdfClientOnLoad(vm, nullptr);
    std::fprintf(stderr, "ANDRODOS_PDF pdfium loaded natives=%zu\n", sizeof(methods) / sizeof(methods[0]));
    return version;
}
