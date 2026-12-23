// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Layers under a window, or a device that has none: a transaction's callbacks come either way
// (Ndk.java). The NDK's surface_control.h is C++ only.
#include <android/native_window.h>
#include <android/surface_control.h>
#include <dlfcn.h>
#include <jni.h>
#include <media/NdkImageReader.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>

namespace {
struct Seen {
    pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
    int committed=0,completed=0;size_t layers=0;const char* error=nullptr;
};
void on_commit(void* context,ASurfaceTransactionStats*) {
    auto* s=static_cast<Seen*>(context);pthread_mutex_lock(&s->lock);
    ++s->committed;if(s->completed)s->error="committed after completed";
    pthread_mutex_unlock(&s->lock);
}
void on_complete(void* context,ASurfaceTransactionStats* stats) {
    auto* s=static_cast<Seen*>(context);ASurfaceControl** controls=nullptr;size_t n=99;
    ASurfaceTransactionStats_getASurfaceControls(stats,&controls,&n);
    if(controls)ASurfaceTransactionStats_releaseASurfaceControls(controls);
    const int fence=ASurfaceTransactionStats_getPresentFenceFd(stats);if(fence>=0)close(fence);
    pthread_mutex_lock(&s->lock);
    if(n!=s->layers)s->error="controls of the statistics";
    if(ASurfaceTransactionStats_getLatchTime(stats)<=0)s->error="latch time";
    ++s->completed;pthread_cond_broadcast(&s->changed);pthread_mutex_unlock(&s->lock);
}
const char* check() {
    static Seen s;AImageReader* reader=nullptr;ANativeWindow* window=nullptr;
    if(AImageReader_new(16,8,AIMAGE_FORMAT_RGBA_8888,2,&reader) || AImageReader_getWindow(reader,&window))return "reader";
    ASurfaceControl* layer=ASurfaceControl_createFromWindow(window,"layer");
    ASurfaceTransaction* t=ASurfaceTransaction_create();if(!t)return "no transaction";
    if(layer){ASurfaceTransaction_setVisibility(t,layer,ASURFACE_TRANSACTION_VISIBILITY_SHOW);ASurfaceTransaction_setZOrder(t,layer,1);s.layers=1;}
    ASurfaceTransaction_setOnCommit(t,&s,on_commit);ASurfaceTransaction_setOnComplete(t,&s,on_complete);
    ASurfaceTransaction_apply(t);
    timespec end;clock_gettime(CLOCK_REALTIME,&end);end.tv_sec+=20;
    pthread_mutex_lock(&s.lock);int r=0;while(!s.completed && !r)r=pthread_cond_timedwait(&s.changed,&s.lock,&end);
    const char* error=s.error?s.error:r?"not completed":s.committed!=1?"not committed":nullptr;pthread_mutex_unlock(&s.lock);
    if(error)return error;
    ASurfaceTransaction_delete(t);if(layer)ASurfaceControl_release(layer);
    AImageReader_delete(reader);
    // An engine that looks for layers finds them only where a window has them.
    void* library=dlopen("libandroid.so",RTLD_NOW);
    if(!library || !dlsym(library,"ANativeWindow_getWidth") || !!dlsym(library,"ASurfaceControl_createFromWindow")!=!!layer)return "dlsym";
    return nullptr;
}
}  // namespace
extern "C" JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_layers(JNIEnv* env,jclass) {
    const char* error=check();return error?env->NewStringUTF(error):nullptr;
}
