// SPDX-License-Identifier: Apache-2.0
// android.graphics.SurfaceTexture (art/framework/GPU-HOST.md, "TextureView and
// SurfaceTexture"): the natives of android_graphics_SurfaceTexture.cpp over the
// compositor's buffer queue. Whatever draws into a Surface (OpenGL ES,
// Canvas, a video decoder) queues frames to it; updateTexImage puts the
// newest one into the app's GL_TEXTURE_EXTERNAL_OES texture through an
// EGLImage of a 2D texture, on ANGLE as on a device. TextureView takes the
// frames in HWUI instead (hwui_texture_layer.cpp).
#include "app_gl.h"
#include "ndk_graphics.h"
#include "texture_queue.h"
#include <android/surface_texture_jni.h>
#include <android_runtime/AndroidRuntime.h>
#include <nativehelper/jni_macros.h>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

namespace {
jfieldID texture_field=nullptr,producer_field=nullptr;
constexpr jint kInvalidOperation=-38,kNotInitialized=-19,kUnknownError=INT32_MIN;  // utils/Errors.h INVALID_OPERATION, NO_INIT, UNKNOWN_ERROR
void throw_new(JNIEnv* env,const char* type,const char* message) {
    if(jclass c=env->FindClass(type)){env->ThrowNew(c,message);env->DeleteLocalRef(c);}
}
ASurfaceTexture* native_of(JNIEnv* env,jobject self) {
    return self && texture_field?reinterpret_cast<ASurfaceTexture*>(env->GetLongField(self,texture_field)):nullptr;
}
void drop(ASurfaceTexture* st){if(st && st->refs.fetch_sub(1)==1)delete st;}

struct ImageFunctions{PFNEGLCREATEIMAGEKHRPROC create=nullptr;PFNEGLDESTROYIMAGEKHRPROC destroy=nullptr;PFNGLEGLIMAGETARGETTEXTURE2DOESPROC target=nullptr;};
const ImageFunctions& image_functions() {
    static const ImageFunctions functions=[]{ImageFunctions f;auto& gl=androdos_app_gl;
        f.create=reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(gl.eglGetProcAddress("eglCreateImageKHR"));
        f.destroy=reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(gl.eglGetProcAddress("eglDestroyImageKHR"));
        f.target=reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(gl.eglGetProcAddress("glEGLImageTargetTexture2DOES"));return f;}();
    return functions;
}
// The texture and image of a context: gone with it, or deleted while it is current.
void forget_source(ASurfaceTexture& st,bool current) {
    if(current) {
        if(st.image)image_functions().destroy(androdos_app_gl.eglGetCurrentDisplay(),st.image);
        if(st.source)androdos_app_gl.glDeleteTextures(1,&st.source);
    }
    st.image=nullptr;st.source=0;st.source_width=st.source_height=0;
}
// The frame into the source texture (the app's unpack state and 2D binding
// kept), then the external texture onto it.
bool upload(ASurfaceTexture& st,const uint32_t* bgra,int width,int height) {
    auto& gl=androdos_app_gl;const auto& images=image_functions();
    if(!images.create || !images.destroy || !images.target)return false;
    std::vector<uint32_t> rgba(static_cast<size_t>(width)*height);
    for(size_t i=0;i<rgba.size();++i){const uint32_t v=bgra[i];rgba[i]=(v&0xFF00FF00u)|((v&0xFF)<<16)|((v>>16)&0xFF);}
    const char* version=reinterpret_cast<const char*>(gl.glGetString(GL_VERSION));
    const bool es3=version && std::strncmp(version,"OpenGL ES 3",11)==0;
    GLint bound=0,alignment=4,row=0,skip_rows=0,skip_pixels=0,buffer=0;
    gl.glGetIntegerv(GL_TEXTURE_BINDING_2D,&bound);gl.glGetIntegerv(GL_UNPACK_ALIGNMENT,&alignment);
    if(es3) {
        gl.glGetIntegerv(GL_UNPACK_ROW_LENGTH,&row);gl.glGetIntegerv(GL_UNPACK_SKIP_ROWS,&skip_rows);
        gl.glGetIntegerv(GL_UNPACK_SKIP_PIXELS,&skip_pixels);gl.glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&buffer);
        if(buffer)gl.glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
        gl.glPixelStorei(GL_UNPACK_ROW_LENGTH,0);gl.glPixelStorei(GL_UNPACK_SKIP_ROWS,0);gl.glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);
    }
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    if(st.source && (st.source_width!=width || st.source_height!=height))forget_source(st,true);
    const bool fresh=st.source==0;
    if(fresh) {
        gl.glGenTextures(1,&st.source);gl.glBindTexture(GL_TEXTURE_2D,st.source);
        gl.glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);gl.glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        gl.glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);gl.glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        gl.glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
        st.source_width=width;st.source_height=height;
    } else {
        gl.glBindTexture(GL_TEXTURE_2D,st.source);
        gl.glTexSubImage2D(GL_TEXTURE_2D,0,0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
    }
    gl.glBindTexture(GL_TEXTURE_2D,static_cast<GLuint>(bound));gl.glPixelStorei(GL_UNPACK_ALIGNMENT,alignment);
    if(es3) {
        gl.glPixelStorei(GL_UNPACK_ROW_LENGTH,row);gl.glPixelStorei(GL_UNPACK_SKIP_ROWS,skip_rows);gl.glPixelStorei(GL_UNPACK_SKIP_PIXELS,skip_pixels);
        if(buffer)gl.glBindBuffer(GL_PIXEL_UNPACK_BUFFER,static_cast<GLuint>(buffer));
    }
    if(fresh) {
        const EGLint attributes[]={EGL_NONE};
        st.image=images.create(gl.eglGetCurrentDisplay(),gl.eglGetCurrentContext(),EGL_GL_TEXTURE_2D_KHR,
            reinterpret_cast<EGLClientBuffer>(static_cast<uintptr_t>(st.source)),attributes);
        static std::atomic<int> logged{0};
        if(!st.image || logged.fetch_add(1)<4) {
            std::fprintf(stderr,"ANDRODOS_SURFACE_TEXTURE image=%s size=%dx%d egl=0x%x\n",st.image?"made":"failed",width,height,st.image?0:gl.eglGetError());std::fflush(stderr);
        }
        if(!st.image){forget_source(st,true);return false;}
    }
    gl.glBindTexture(GL_TEXTURE_EXTERNAL_OES,st.texture);
    images.target(GL_TEXTURE_EXTERNAL_OES,st.image);
    return true;
}
// The context the texture belongs to must be current (GLConsumer::checkAndUpdateEglStateLocked).
bool own_context(ASurfaceTexture& st) {
    void* context=androdos_app_gl.eglGetCurrentContext();
    if(!context)return false;
    if(st.context && st.context!=context)return false;
    st.context=context;return true;
}

void init(JNIEnv* env,jobject self,jboolean detached,jint name,jboolean,jobject weak) {
    const auto* bridge=AndroDosWindowBridge();
    if(!texture_field || !producer_field || !bridge){throw_new(env,"android/view/Surface$OutOfResourcesException","Unable to create native SurfaceTexture");return;}
    void* queue=bridge->texture_create(env,weak);if(!queue)return;
    auto* st=new(std::nothrow) ASurfaceTexture;void* producer=st?bridge->retain(queue):nullptr;
    if(!producer){delete st;bridge->release(queue);throw_new(env,"android/view/Surface$OutOfResourcesException","Unable to create native SurfaceTexture");return;}
    st->bridge=bridge;st->queue=queue;st->attached=!detached;st->texture=detached?0:static_cast<unsigned>(name);
    env->SetLongField(self,texture_field,reinterpret_cast<jlong>(st));
    env->SetLongField(self,producer_field,reinterpret_cast<jlong>(producer));
}
void finalize(JNIEnv* env,jobject self) {
    ASurfaceTexture* st=native_of(env,self);if(!st)return;
    void* producer=reinterpret_cast<void*>(env->GetLongField(self,producer_field));
    env->SetLongField(self,producer_field,0);env->SetLongField(self,texture_field,0);
    st->bridge->texture_abandon(st->queue);
    if(producer)st->bridge->release(producer);
    drop(st);
}
void set_size(JNIEnv* env,jobject self,jint width,jint height){if(auto* st=native_of(env,self))st->bridge->texture_size(st->queue,width,height);}
// The newest frame into the external texture: 0, or an Android status.
jint update_texture(ASurfaceTexture& st) {
    std::lock_guard<std::mutex> hold(st.lock);
    if(st.bridge->texture_abandoned(st.queue))return kNotInitialized;
    if(!st.attached || !own_context(st))return kInvalidOperation;
    uint64_t number=0;const uint32_t* pixels=nullptr;int width=0,height=0;int64_t time_ns=0;
    void* frame=st.bridge->texture_frame(st.queue,st.number,&number,&pixels,&width,&height,&time_ns);
    if(!frame){androdos_app_gl.glBindTexture(GL_TEXTURE_EXTERNAL_OES,st.texture);return 0;}  // bound even without a new frame
    const bool done=upload(st,pixels,width,height);
    st.bridge->texture_frame_release(frame);
    if(!done)return kUnknownError;
    st.number=number;st.time_ns=time_ns;return 0;
}
void update_tex_image(JNIEnv* env,jobject self) {
    ASurfaceTexture* st=native_of(env,self);if(!st)return;
    const jint status=update_texture(*st);
    if(status==kUnknownError)throw_new(env,"java/lang/RuntimeException","Error during updateTexImage (see logcat for details)");
    else if(status)throw_new(env,"java/lang/IllegalStateException","Unable to update texture contents (see logcat for details)");
}
void release_tex_image(JNIEnv* env,jobject self) {
    ASurfaceTexture* st=native_of(env,self);if(!st)return;
    std::lock_guard<std::mutex> hold(st->lock);
    if(st->attached && !own_context(*st))throw_new(env,"java/lang/IllegalStateException","Unable to release texture contents (see logcat for details)");
}
jint detach_texture(ASurfaceTexture* st) {
    if(!st)return kInvalidOperation;
    std::lock_guard<std::mutex> hold(st->lock);
    if(!st->attached || st->bridge->texture_abandoned(st->queue) || !own_context(*st))return kInvalidOperation;
    forget_source(*st,true);
    if(st->texture)androdos_app_gl.glDeleteTextures(1,&st->texture);  // GLConsumer::detachFromContext deletes it
    st->texture=0;st->context=nullptr;st->attached=false;st->number=0;return 0;
}
jint detach(JNIEnv* env,jobject self){return detach_texture(native_of(env,self));}
jint attach_texture(ASurfaceTexture* st,jint name) {
    if(!st)return kInvalidOperation;
    std::lock_guard<std::mutex> hold(st->lock);
    if(st->attached || st->bridge->texture_abandoned(st->queue) || !own_context(*st))return kInvalidOperation;
    st->attached=true;st->texture=static_cast<unsigned>(name);st->number=0;  // the last frame shows again
    androdos_app_gl.glBindTexture(GL_TEXTURE_EXTERNAL_OES,st->texture);return 0;
}
jint attach(JNIEnv* env,jobject self,jint name){return attach_texture(native_of(env,self),name);}
const jfloat* matrix(ASurfaceTexture& st) {
    // Frames are stored top row first: flipped, as GLConsumer's matrix for a
    // buffer with no transform; the identity before the first frame.
    static const jfloat flipped[16]={1,0,0,0, 0,-1,0,0, 0,0,1,0, 0,1,0,1},identity[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    std::lock_guard<std::mutex> hold(st.lock);return st.number?flipped:identity;
}
void transform(JNIEnv* env,jobject self,jfloatArray out){if(auto* st=native_of(env,self))env->SetFloatArrayRegion(out,0,16,matrix(*st));}
jlong timestamp(JNIEnv* env,jobject self){auto* st=native_of(env,self);if(!st)return 0;std::lock_guard<std::mutex> hold(st->lock);return st->time_ns;}
jint data_space(JNIEnv*,jobject){return 0;}  // HAL_DATASPACE_UNKNOWN: sRGB pixels, untagged
void release(JNIEnv* env,jobject self) {
    ASurfaceTexture* st=native_of(env,self);if(!st)return;
    st->bridge->texture_abandon(st->queue);
    std::lock_guard<std::mutex> hold(st->lock);
    if(st->context)forget_source(*st,androdos_app_gl.eglGetCurrentContext()==st->context);
}
jboolean is_released(JNIEnv* env,jobject self){auto* st=native_of(env,self);return !st || st->bridge->texture_abandoned(st->queue)?JNI_TRUE:JNI_FALSE;}

const JNINativeMethod methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeInit","(ZIZLjava/lang/ref/WeakReference;)V",init),
    MAKE_JNI_NATIVE_METHOD("nativeFinalize","()V",finalize),
    MAKE_JNI_NATIVE_METHOD("nativeSetDefaultBufferSize","(II)V",set_size),
    MAKE_JNI_NATIVE_METHOD("nativeUpdateTexImage","()V",update_tex_image),
    MAKE_JNI_NATIVE_METHOD("nativeReleaseTexImage","()V",release_tex_image),
    MAKE_JNI_NATIVE_METHOD("nativeDetachFromGLContext","()I",detach),
    MAKE_JNI_NATIVE_METHOD("nativeAttachToGLContext","(I)I",attach),
    MAKE_JNI_NATIVE_METHOD("nativeGetTransformMatrix","([F)V",transform),
    MAKE_JNI_NATIVE_METHOD("nativeGetTimestamp","()J",timestamp),
    MAKE_JNI_NATIVE_METHOD("nativeGetDataSpace","()I",data_space),
    MAKE_JNI_NATIVE_METHOD("nativeRelease","()V",release),
    MAKE_JNI_NATIVE_METHOD("nativeIsReleased","()Z",is_released),
};
}  // namespace

extern "C" ASurfaceTexture* ASurfaceTexture_fromSurfaceTexture(JNIEnv* env,jobject surface_texture) {
    ASurfaceTexture* st=native_of(env,surface_texture);if(st)st->refs.fetch_add(1);return st;
}
extern "C" void ASurfaceTexture_release(ASurfaceTexture* st){drop(st);}

// ---- android/surface_texture.h and ANativeWindow_toSurface for apps' ELF
// libraries (ndk_graphics.h). The app's JNIEnv is the loader's: this thread's own is used.
namespace {
SYSV ASurfaceTexture* ndk_from_surface_texture(JNIEnv*,jobject object) {
    JNIEnv* env=android::AndroidRuntime::getJNIEnv();
    static jclass type=[env]()->jclass{jclass found=env?env->FindClass("android/graphics/SurfaceTexture"):nullptr;return found?static_cast<jclass>(env->NewGlobalRef(found)):nullptr;}();
    return env && object && type && env->IsInstanceOf(object,type)?ASurfaceTexture_fromSurfaceTexture(env,object):nullptr;
}
SYSV void ndk_release_texture(ASurfaceTexture* st){drop(st);}
SYSV ANativeWindow* ndk_acquire_window(ASurfaceTexture* st) {
    void* queue=st && !st->bridge->texture_abandoned(st->queue)?st->bridge->retain(st->queue):nullptr;
    return queue?AndroDosWindowOfQueue(queue):nullptr;
}
SYSV int ndk_attach(ASurfaceTexture* st,uint32_t name){return attach_texture(st,static_cast<jint>(name));}
SYSV int ndk_detach(ASurfaceTexture* st){return detach_texture(st);}
SYSV int ndk_update(ASurfaceTexture* st){return st?update_texture(*st):kInvalidOperation;}
SYSV void ndk_matrix(ASurfaceTexture* st,float* out){if(st && out)std::memcpy(out,matrix(*st),16*sizeof(float));}
SYSV int64_t ndk_timestamp(ASurfaceTexture* st){if(!st)return 0;std::lock_guard<std::mutex> hold(st->lock);return st->time_ns;}
SYSV jobject ndk_to_surface(JNIEnv*,ANativeWindow* window) {
    JNIEnv* env=android::AndroidRuntime::getJNIEnv();return env && window?AndroDosSurfaceOfWindow(env,window):nullptr;
}
}  // namespace
void* AndroDosNdkSurfaceSymbol(const char* name) {
#define ENTRY(name,function) {name,reinterpret_cast<void*>(&function)}
    static const struct {const char* name;void* address;} entries[]={
        ENTRY("ASurfaceTexture_fromSurfaceTexture",ndk_from_surface_texture),ENTRY("ASurfaceTexture_release",ndk_release_texture),
        ENTRY("ASurfaceTexture_acquireANativeWindow",ndk_acquire_window),ENTRY("ASurfaceTexture_attachToGLContext",ndk_attach),
        ENTRY("ASurfaceTexture_detachFromGLContext",ndk_detach),ENTRY("ASurfaceTexture_updateTexImage",ndk_update),
        ENTRY("ASurfaceTexture_getTransformMatrix",ndk_matrix),ENTRY("ASurfaceTexture_getTimestamp",ndk_timestamp),
        ENTRY("ANativeWindow_toSurface",ndk_to_surface),
    };
#undef ENTRY
    for(const auto& entry:entries)if(std::strcmp(entry.name,name)==0)return entry.address;
    return nullptr;
}

void* AndroDosSurfaceTextureQueue(JNIEnv* env,jobject surface_texture) {
    ASurfaceTexture* st=native_of(env,surface_texture);
    return st && !st->bridge->texture_abandoned(st->queue)?st->bridge->retain(st->queue):nullptr;
}
bool AndroDosRegisterSurfaceTexture(JNIEnv* env) {
    jclass type=env->FindClass("android/graphics/SurfaceTexture");if(!type)return false;
    texture_field=env->GetFieldID(type,"mSurfaceTexture","J");
    if(texture_field)producer_field=env->GetFieldID(type,"mProducer","J");
    const bool bound=producer_field && env->RegisterNatives(type,methods,sizeof(methods)/sizeof(methods[0]))==JNI_OK;
    env->DeleteLocalRef(type);return bound && !env->ExceptionCheck();
}
