// SPDX-License-Identifier: Apache-2.0
// android.graphics.SurfaceTexture (art/framework/GPU-HOST.md, "TextureView and
// SurfaceTexture"): the natives of android_graphics_SurfaceTexture.cpp over the
// compositor's buffer queue. Whatever draws into a Surface (OpenGL ES,
// Canvas, a video decoder) queues frames to it; updateTexImage puts the
// newest one into the app's GL_TEXTURE_EXTERNAL_OES texture through an
// EGLImage of a 2D texture, on ANGLE as on a device. TextureView takes the
// frames in HWUI instead (hwui_texture_layer.cpp).
#include "app_gl.h"
#include "texture_queue.h"
#include <android/surface_texture_jni.h>
#include <nativehelper/jni_macros.h>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

namespace {
jfieldID texture_field=nullptr,producer_field=nullptr;
constexpr jint kInvalidOperation=-38;  // utils/Errors.h INVALID_OPERATION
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
void update_tex_image(JNIEnv* env,jobject self) {
    ASurfaceTexture* st=native_of(env,self);if(!st)return;
    std::lock_guard<std::mutex> hold(st->lock);
    if(!st->attached || st->bridge->texture_abandoned(st->queue) || !own_context(*st)) {
        throw_new(env,"java/lang/IllegalStateException","Unable to update texture contents (see logcat for details)");return;
    }
    uint64_t number=0;const uint32_t* pixels=nullptr;int width=0,height=0;int64_t time_ns=0;
    void* frame=st->bridge->texture_frame(st->queue,st->number,&number,&pixels,&width,&height,&time_ns);
    if(!frame){androdos_app_gl.glBindTexture(GL_TEXTURE_EXTERNAL_OES,st->texture);return;}  // bound even without a new frame
    const bool done=upload(*st,pixels,width,height);
    st->bridge->texture_frame_release(frame);
    if(!done){throw_new(env,"java/lang/RuntimeException","Error during updateTexImage (see logcat for details)");return;}
    st->number=number;st->time_ns=time_ns;
}
void release_tex_image(JNIEnv* env,jobject self) {
    ASurfaceTexture* st=native_of(env,self);if(!st)return;
    std::lock_guard<std::mutex> hold(st->lock);
    if(st->attached && !own_context(*st))throw_new(env,"java/lang/IllegalStateException","Unable to release texture contents (see logcat for details)");
}
jint detach(JNIEnv* env,jobject self) {
    ASurfaceTexture* st=native_of(env,self);if(!st)return kInvalidOperation;
    std::lock_guard<std::mutex> hold(st->lock);
    if(!st->attached || st->bridge->texture_abandoned(st->queue) || !own_context(*st))return kInvalidOperation;
    forget_source(*st,true);
    if(st->texture)androdos_app_gl.glDeleteTextures(1,&st->texture);  // GLConsumer::detachFromContext deletes it
    st->texture=0;st->context=nullptr;st->attached=false;st->number=0;return 0;
}
jint attach(JNIEnv* env,jobject self,jint name) {
    ASurfaceTexture* st=native_of(env,self);if(!st)return kInvalidOperation;
    std::lock_guard<std::mutex> hold(st->lock);
    if(st->attached || st->bridge->texture_abandoned(st->queue) || !own_context(*st))return kInvalidOperation;
    st->attached=true;st->texture=static_cast<unsigned>(name);st->number=0;  // the last frame shows again
    androdos_app_gl.glBindTexture(GL_TEXTURE_EXTERNAL_OES,st->texture);return 0;
}
void transform(JNIEnv* env,jobject self,jfloatArray out) {
    // Frames are stored top row first: flipped, as GLConsumer's matrix for a
    // buffer with no transform; the identity before the first frame.
    static const jfloat flipped[16]={1,0,0,0, 0,-1,0,0, 0,0,1,0, 0,1,0,1},identity[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    ASurfaceTexture* st=native_of(env,self);if(!st)return;
    std::lock_guard<std::mutex> hold(st->lock);env->SetFloatArrayRegion(out,0,16,st->number?flipped:identity);
}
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
