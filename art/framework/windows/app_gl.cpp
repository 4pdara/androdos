// SPDX-License-Identifier: Apache-2.0
// App GL (art/windows/NDK-HOST.md, "EGL and OpenGL ES for apps"): the EGL and
// OpenGL ES an app's own code draws with, over ANGLE on Direct3D 11 (the A5
// path HWUI draws through), for the original GL JNI (android.opengl.EGL14 to
// GLES32, EGL10's EGLImpl and GLImpl) and for apps' ELF libraries (libEGL.so,
// libGLESv1_CM/v2/v3.so: app_native.cpp binds their imports to the System V
// entry points below).
//
// - Every GLES function and most EGL functions are ANGLE's own entry points
//   (app_gl.h's table, filled when the first one is called).
// - The display: eglGetDisplay(EGL_DEFAULT_DISPLAY) is an ANGLE display of
//   its own (EGL_ANGLE_platform_angle_display_key), apart from HWUI's and the
//   presenter's, on the adapter the process selected for its GPU path
//   (gpu_select.h), or on WARP (Direct3D's software rasterizer) when the
//   process draws its windows in software. Initialize and terminate are
//   counted per display, as Android's libEGL counts them (egl_display_t).
// - A window: ANativeWindow_fromSurface (NDK) and
//   android_view_Surface_getNativeWindow (the JNI) give an ANativeWindow over
//   the buffer queue behind the android.view.Surface (the compositor's
//   bridge, framework_surface.cpp), as media codecs render into it. Its CPU
//   path (ANativeWindow_setBuffersGeometry, _lock, _unlockAndPost) queues the
//   locked buffer; its GPU path is an EGL window surface.
// - An EGL window surface is an ANGLE pbuffer of the window's buffer size.
//   eglSwapBuffers reads the frame back (the default framebuffer of the
//   current context, the app's GL state saved and restored) and queues it to
//   the window as a producer's frame (counted apart from the app's View
//   frames, as a video's pictures are), at most one per display refresh
//   (16.6 ms), as Android's queue paces a producer. A window resized by its
//   app or its view gets a new pbuffer at the next frame.
// - An EGL image of a hardware buffer (eglCreateImageKHR of an
//   EGL_NATIVE_BUFFER_ANDROID) keeps the buffer; a texture it is bound to
//   gets the buffer's pixels then. That is what a device shows as long as
//   nobody writes into the buffer afterwards, so only a buffer whose pixels
//   are complete, which the engine made for the GPU (a picture of an image
//   reader, a bitmap's), has an image, and none can be drawn into.
// - Diagnostics are ANDRODOS_APP_GL lines.
#include "app_gl.h"
#include <windows.h>
#include <android/native_window.h>
#include <system/window.h>
#include <ui/ANativeObjectBase.h>
#include <utils/Errors.h>
#include <utils/RefBase.h>
#include <android_runtime/android_view_Surface.h>
#include <android_runtime/android_graphics_SurfaceTexture.h>
#include <private/EGL/display.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>
#include "egl_fences.h"
#include "framework_gpu.h"
#include "gpu_select.h"
#include "hardware_buffers.h"
#include "image_reader.h"
#include "texture_queue.h"

#define SYSV __attribute__((sysv_abi))

// The original GL JNI (compiled with app_gl_rename.h).
int register_android_opengl_jni_EGL14(JNIEnv*);
int register_android_opengl_jni_EGL15(JNIEnv*);
int register_android_opengl_jni_EGLExt(JNIEnv*);
int register_android_opengl_jni_GLES10(JNIEnv*);
int register_android_opengl_jni_GLES10Ext(JNIEnv*);
int register_android_opengl_jni_GLES11(JNIEnv*);
int register_android_opengl_jni_GLES11Ext(JNIEnv*);
int register_android_opengl_jni_GLES20(JNIEnv*);
int register_android_opengl_jni_GLES30(JNIEnv*);
int register_android_opengl_jni_GLES31(JNIEnv*);
int register_android_opengl_jni_GLES31Ext(JNIEnv*);
int register_android_opengl_jni_GLES32(JNIEnv*);
int register_com_google_android_gles_jni_EGLImpl(JNIEnv*);
int register_com_google_android_gles_jni_GLImpl(JNIEnv*);
namespace android {int register_android_opengl_classes(JNIEnv*);}  // GLUtils, ETC1, Visibility

namespace {
void line(const char* format,...) {
    char text[1024];va_list args;va_start(args,format);std::vsnprintf(text,sizeof text,format,args);va_end(args);
    std::string out=text;out+='\n';
    HANDLE error=GetStdHandle(STD_ERROR_HANDLE);DWORD written=0;
    _lock_file(stderr);std::fflush(stderr);  // the line whole, as every other standard-error writer's (os_bootstrap.cpp)
    if(error && error!=INVALID_HANDLE_VALUE)WriteFile(error,out.data(),static_cast<DWORD>(out.size()),&written,nullptr);
    _unlock_file(stderr);
}
JavaVM* java_vm=nullptr;

// ------------------------------------------------------------- the table ---
enum Index : size_t {
#define ANDRODOS_APP_GL(name) k_##name,
#include "app_gl_names.inc"
#undef ANDRODOS_APP_GL
    kCount};
const char* const kNames[]={
#define ANDRODOS_APP_GL(name) #name,
#include "app_gl_names.inc"
#undef ANDRODOS_APP_GL
};
bool available[kCount];  // ANGLE has it, or this layer implements it (set by load())
void load();
[[noreturn]] void missing_called(size_t index) {
    line("ANDRODOS_APP_NATIVE unimplemented function called: %s",kNames[index]);  // as the loader's loud stub says it (app_native.cpp)
    TerminateProcess(GetCurrentProcess(),134);
    for(;;)Sleep(INFINITE);
}
template<auto M,size_t I> struct Entry;
template<typename R,typename... A,R (*AndroDosAppGlTable::*M)(A...),size_t I>
struct Entry<M,I> {
    using Fn=R (*)(A...);
    // The first call of any slot loads ANGLE and fills the table.
    static R lazy(A... a){load();return (androdos_app_gl.*M)(a...);}
    // A function ANGLE does not have: the loud stub.
    static R missing(A...){missing_called(I);}
    // apps' ELF code calls in the System V convention.
    static SYSV R sysv(A... a){return (androdos_app_gl.*M)(a...);}
    static void fill(void* real){androdos_app_gl.*M=real?reinterpret_cast<Fn>(real):&missing;available[I]=real!=nullptr;}
};
constexpr void (*kFill[])(void*)={
#define ANDRODOS_APP_GL(name) &Entry<&AndroDosAppGlTable::name,k_##name>::fill,
#include "app_gl_names.inc"
#undef ANDRODOS_APP_GL
};
void* const kSysv[]={
#define ANDRODOS_APP_GL(name) reinterpret_cast<void*>(&Entry<&AndroDosAppGlTable::name,k_##name>::sysv),
#include "app_gl_names.inc"
#undef ANDRODOS_APP_GL
};
size_t index_of(const char* name) {
    static const std::unordered_map<std::string,size_t> map=[]{std::unordered_map<std::string,size_t> m;for(size_t i=0;i<kCount;++i)m.emplace(kNames[i],i);return m;}();
    if(!name)return kCount;
    const auto found=map.find(name);return found==map.end()?kCount:found->second;
}
}  // namespace

AndroDosAppGlTable androdos_app_gl={
#define ANDRODOS_APP_GL(name) &Entry<&AndroDosAppGlTable::name,k_##name>::lazy,
#include "app_gl_names.inc"
#undef ANDRODOS_APP_GL
};

namespace {
// -------------------------------------------------------------- ANGLE ---
struct Angle {
    HMODULE egl=nullptr,gles=nullptr;bool loaded=false;
    PFNEGLGETPROCADDRESSPROC getProcAddress=nullptr;
    // The real entry points this layer wraps.
    decltype(&::eglGetPlatformDisplay) getPlatformDisplay=nullptr;
    decltype(&::eglInitialize) initialize=nullptr;decltype(&::eglTerminate) terminate=nullptr;
    decltype(&::eglQueryString) queryString=nullptr;decltype(&::eglGetError) getError=nullptr;
    decltype(&::eglChooseConfig) chooseConfig=nullptr;decltype(&::eglGetConfigAttrib) getConfigAttrib=nullptr;
    decltype(&::eglCreatePbufferSurface) createPbufferSurface=nullptr;decltype(&::eglDestroySurface) destroySurface=nullptr;
    decltype(&::eglMakeCurrent) makeCurrent=nullptr;decltype(&::eglGetCurrentSurface) getCurrentSurface=nullptr;
    decltype(&::eglGetCurrentContext) getCurrentContext=nullptr;decltype(&::eglGetCurrentDisplay) getCurrentDisplay=nullptr;
    decltype(&::eglQuerySurface) querySurface=nullptr;decltype(&::eglSurfaceAttrib) surfaceAttrib=nullptr;
    decltype(&::eglSwapBuffers) swapBuffers=nullptr;decltype(&::eglBindTexImage) bindTexImage=nullptr;
    decltype(&::eglReleaseTexImage) releaseTexImage=nullptr;decltype(&::eglSwapInterval) swapInterval=nullptr;
    decltype(&::eglCreateContext) createContext=nullptr;
    // GLES for the readback.
    decltype(&::glGetString) getString=nullptr;decltype(&::glGetIntegerv) getIntegerv=nullptr;
    decltype(&::glBindFramebuffer) bindFramebuffer=nullptr;decltype(&::glBindBuffer) bindBuffer=nullptr;
    decltype(&::glPixelStorei) pixelStorei=nullptr;decltype(&::glReadPixels) readPixels=nullptr;
};
Angle angle;
std::once_flag load_once;
std::wstring beside_this_module(const wchar_t* name) {
    HMODULE self=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&beside_this_module),&self))return {};
    wchar_t path[32768]{};const DWORD length=GetModuleFileNameW(self,path,32768);
    if(!length || length>=32768)return {};
    std::wstring directory(path,length);directory.resize(directory.find_last_of(L'\\')+1);
    return directory+name;
}
template<typename T> void real(const char* name,T& slot) {
    void* address=angle.egl?reinterpret_cast<void*>(GetProcAddress(angle.egl,name)):nullptr;
    if(!address && angle.gles)address=reinterpret_cast<void*>(GetProcAddress(angle.gles,name));
    if(!address && angle.getProcAddress)address=reinterpret_cast<void*>(angle.getProcAddress(name));
    slot=reinterpret_cast<T>(address);
}
androdos_fences::Fences fences;  // egl_fences.h: ANGLE's Direct3D 11 back end has none of its own
void install_overrides();
// ANGLE (the copies staged beside this module, as HWUI loads them) and the
// table: each slot gets ANGLE's entry point (libGLESv2's or libEGL's export,
// else eglGetProcAddress), or the loud stub; then this layer's EGL functions.
void load() {
    std::call_once(load_once,[]{
        const auto egl_path=beside_this_module(L"libEGL.dll"),gles_path=beside_this_module(L"libGLESv2.dll");
        if(!egl_path.empty() && !gles_path.empty()) {
            angle.gles=LoadLibraryExW(gles_path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
            if(angle.gles)angle.egl=LoadLibraryExW(egl_path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
            // ANGLE's D3D11 backend compiles shaders with System32's HLSL compiler (loaded on first use).
            if(angle.egl)LoadLibraryExW(L"d3dcompiler_47.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        }
        if(angle.egl)angle.getProcAddress=reinterpret_cast<PFNEGLGETPROCADDRESSPROC>(GetProcAddress(angle.egl,"eglGetProcAddress"));
        angle.loaded=angle.egl && angle.gles && angle.getProcAddress;
        if(!angle.loaded)line("ANDRODOS_APP_GL=unavailable error=%lu libEGL=%d libGLESv2=%d",GetLastError(),angle.egl?1:0,angle.gles?1:0);
        size_t found=0;
        for(size_t i=0;i<kCount;++i) {
            void* address=nullptr;
            if(angle.loaded) {
                address=reinterpret_cast<void*>(GetProcAddress(angle.gles,kNames[i]));
                if(!address)address=reinterpret_cast<void*>(GetProcAddress(angle.egl,kNames[i]));
                if(!address)address=reinterpret_cast<void*>(angle.getProcAddress(kNames[i]));
            }
            kFill[i](address);found+=address!=nullptr;
        }
        if(angle.loaded) {
            real("eglGetPlatformDisplay",angle.getPlatformDisplay);real("eglInitialize",angle.initialize);real("eglTerminate",angle.terminate);
            real("eglQueryString",angle.queryString);real("eglGetError",angle.getError);real("eglChooseConfig",angle.chooseConfig);
            real("eglGetConfigAttrib",angle.getConfigAttrib);real("eglCreatePbufferSurface",angle.createPbufferSurface);
            real("eglDestroySurface",angle.destroySurface);real("eglMakeCurrent",angle.makeCurrent);real("eglGetCurrentSurface",angle.getCurrentSurface);
            real("eglGetCurrentContext",angle.getCurrentContext);real("eglGetCurrentDisplay",angle.getCurrentDisplay);
            real("eglQuerySurface",angle.querySurface);real("eglSurfaceAttrib",angle.surfaceAttrib);real("eglSwapBuffers",angle.swapBuffers);
            real("eglBindTexImage",angle.bindTexImage);real("eglReleaseTexImage",angle.releaseTexImage);real("eglSwapInterval",angle.swapInterval);
            real("eglCreateContext",angle.createContext);
            real("glGetString",angle.getString);real("glGetIntegerv",angle.getIntegerv);real("glBindFramebuffer",angle.bindFramebuffer);
            real("glBindBuffer",angle.bindBuffer);real("glPixelStorei",angle.pixelStorei);real("glReadPixels",angle.readPixels);
            const bool complete=angle.getPlatformDisplay && angle.initialize && angle.terminate && angle.queryString && angle.getError && angle.chooseConfig &&
                angle.getConfigAttrib && angle.createPbufferSurface && angle.destroySurface && angle.makeCurrent && angle.getCurrentSurface &&
                angle.getCurrentContext && angle.getCurrentDisplay && angle.querySurface && angle.surfaceAttrib && angle.swapBuffers &&
                angle.bindTexImage && angle.releaseTexImage && angle.swapInterval && angle.createContext && angle.getString && angle.getIntegerv && angle.bindFramebuffer &&
                angle.bindBuffer && angle.pixelStorei && angle.readPixels;
            if(!complete){angle.loaded=false;line("ANDRODOS_APP_GL=unavailable error=entry-points");}
            androdos_fences::Functions f;
            f.getCurrentContext=angle.getCurrentContext;f.getCurrentDisplay=angle.getCurrentDisplay;f.getCurrentSurface=angle.getCurrentSurface;
            f.makeCurrent=angle.makeCurrent;f.createContext=angle.createContext;f.getString=angle.getString;
            real("eglDestroyContext",f.destroyContext);real("glFenceSync",f.fenceSync);real("glClientWaitSync",f.clientWaitSync);
            real("glDeleteSync",f.deleteSync);real("glFinish",f.finish);
            fences.use(f);
            if(!fences.usable())line("ANDRODOS_APP_GL_FENCES=unavailable");
        }
        install_overrides();
        line("ANDRODOS_APP_GL=loaded angle=%d functions=%zu of=%zu",angle.loaded?1:0,found,static_cast<size_t>(kCount));
    });
}

// Errors this layer reports itself (eglGetError returns and clears them).
thread_local EGLint own_error=EGL_SUCCESS;thread_local bool own_error_set=false;
void clear_error(){own_error=EGL_SUCCESS;own_error_set=false;if(angle.loaded)angle.getError();}  // what ANGLE says next counts
void set_error(EGLint error){if(error==EGL_SUCCESS)clear_error();else{own_error=error;own_error_set=true;}}

// ------------------------------------------------------------ the display ---
// EGL_ANGLE_platform_angle_display_key: a display of its own; EGL 1.5's
// feature list (EGL_FEATURE_OVERRIDES_ENABLED_ANGLE) as HWUI's display has it
// (hwui_egl.cpp: ANGLE's D3D11 index data kept in system memory).
constexpr EGLAttrib kDisplayKey=0x34DC,kAppDisplayKey=0x41505047;  // 'APPG'
constexpr EGLAttrib kFeatureOverridesEnabled=0x3466;
const char* const kAngleFeatures[]={"useSystemMemoryForConstantBuffers",nullptr};
std::mutex display_lock;
EGLDisplay app_display=EGL_NO_DISPLAY;int initialized=0;bool display_warp=false;
EGLDisplay default_display() {
    std::lock_guard<std::mutex> hold(display_lock);
    if(app_display!=EGL_NO_DISPLAY || !angle.loaded)return app_display;
    using namespace androdos_gpu;
    Choice software;software.device=Device::Warp;
    const Choice& choice=gpu_selected()?selected():software;
    const bool warp=choice.device==Device::Warp;
    std::vector<intptr_t> list;platform_attributes(choice,warp,list);
    std::vector<EGLAttrib> attributes(list.begin(),list.end());
    attributes.insert(attributes.end(),{kDisplayKey,kAppDisplayKey,kFeatureOverridesEnabled,reinterpret_cast<EGLAttrib>(kAngleFeatures),EGL_NONE});
    app_display=angle.getPlatformDisplay(static_cast<EGLenum>(kAnglePlatform),EGL_DEFAULT_DISPLAY,attributes.data());display_warp=warp;
    line("ANDRODOS_APP_GL_DISPLAY=%s adapter=%s egl_error=0x%x",app_display==EGL_NO_DISPLAY?"failed":warp?"warp":"selected",
        warp?"warp":selected().adapter.c_str(),app_display==EGL_NO_DISPLAY?static_cast<unsigned>(angle.getError()):0u);
    return app_display;
}

// ------------------------------------------------------------- windows ---
const AndroDosNativeWindowBridge* window_bridge() {
    static const AndroDosNativeWindowBridge* bridge=[]()->const AndroDosNativeWindowBridge* {
        HMODULE vm=GetModuleHandleW(L"AndroDosArtVm.dll");
        using Get=const AndroDosNativeWindowBridge* (*)();
        auto get=vm?reinterpret_cast<Get>(GetProcAddress(vm,"AndroDosArtVmNativeWindowBridge")):nullptr;
        return get?get():nullptr;
    }();
    return bridge;
}
}  // namespace
const AndroDosNativeWindowBridge* AndroDosWindowBridge(){return window_bridge();}
namespace {
// A thread that is not attached to the VM (an app's native thread) is
// attached while it queues a frame, as the compositor's queue is Java's.
struct AttachedThread {
    JNIEnv* env=nullptr;bool attached=false;
    AttachedThread() {
        if(!java_vm)return;
        if(java_vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)==JNI_OK)return;
        JavaVMAttachArgs args{JNI_VERSION_1_6,const_cast<char*>("AndroDosAppGl"),nullptr};
        attached=java_vm->AttachCurrentThreadAsDaemon(&env,&args)==JNI_OK;
        if(!attached)env=nullptr;
    }
    ~AttachedThread(){if(attached)java_vm->DetachCurrentThread();}
};
int post_frame(void* queue,const uint32_t* bgra,int width,int height) {
    const auto* bridge=window_bridge();if(!bridge || !queue)return 0;
    AttachedThread thread;if(!thread.env)return 0;
    return bridge->post(queue,bgra,width,height,-2);  // -2: a producer's frame, counted apart from the app's View frames
}
bool taker_waits(void* queue) {
    const auto* bridge=window_bridge();auto* taker=bridge && queue?static_cast<AndroDosPictureTaker*>(bridge->image_context(queue)):nullptr;
    return taker && taker->waits();
}

class AppWindow;
std::mutex windows_lock;std::set<const ANativeWindow*> windows;
std::atomic<int> next_window{1};
// An ANativeWindow over one Surface's queue: its CPU buffer (lock and
// unlockAndPost), the buffer geometry its producer set, and whether EGL is
// connected (then the CPU cannot lock it, as Surface::lock refuses).
class AppWindow : public android::ANativeObjectBase<ANativeWindow,AppWindow,android::RefBase> {
public:
    AppWindow(const AndroDosNativeWindowBridge* bridge,void* queue,uint64_t surface=0):mBridge(bridge),mQueue(queue),mSurface(surface),mId(next_window.fetch_add(1)) {
        ANativeWindow::setSwapInterval=hook_setSwapInterval;ANativeWindow::query=hook_query;ANativeWindow::perform=hook_perform;
        ANativeWindow::dequeueBuffer=hook_dequeueBuffer;ANativeWindow::queueBuffer=hook_queueBuffer;ANativeWindow::cancelBuffer=hook_cancelBuffer;
        ANativeWindow::dequeueBuffer_DEPRECATED=nullptr;ANativeWindow::lockBuffer_DEPRECATED=nullptr;
        ANativeWindow::queueBuffer_DEPRECATED=nullptr;ANativeWindow::cancelBuffer_DEPRECATED=nullptr;
        std::lock_guard<std::mutex> hold(windows_lock);windows.insert(static_cast<ANativeWindow*>(this));
    }
    void* queue() const {return mQueue;}
    uint64_t surface() const {return mSurface;}
    int id() const {return mId;}
    // The queue's size (the view's), 0x0 when abandoned.
    bool queue_size(int* width,int* height) const {*width=0;*height=0;return mBridge->size(mQueue,width,height)!=0;}
    // The size of the buffers the producer draws: the geometry it set, else the queue's.
    bool buffer_size(int* width,int* height) {
        std::lock_guard<std::mutex> hold(mLock);
        if(mWidth>0 && mHeight>0){*width=mWidth;*height=mHeight;int w=0,h=0;return queue_size(&w,&h);}
        return queue_size(width,height);
    }
    int32_t format() {std::lock_guard<std::mutex> hold(mLock);return mFormat?mFormat:WINDOW_FORMAT_RGBA_8888;}
    int32_t set_geometry(int32_t width,int32_t height,int32_t format) {
        if(width<0 || height<0 || (width==0)!=(height==0))return -EINVAL;
        if(format && format!=WINDOW_FORMAT_RGBA_8888 && format!=WINDOW_FORMAT_RGBX_8888 && format!=WINDOW_FORMAT_RGB_565)return -EINVAL;
        std::lock_guard<std::mutex> hold(mLock);mWidth=width;mHeight=height;mFormat=format;return 0;
    }
    // Each EGL surface over it. With the last one goes the geometry its
    // producer set, as Surface::disconnect drops it.
    void set_egl(bool connected){std::lock_guard<std::mutex> hold(mLock);mEgl+=connected?1:-1;if(!mEgl)mWidth=mHeight=mFormat=0;}
    int32_t lock(ANativeWindow_Buffer* out,ARect* dirty) {
        int width=0,height=0;
        if(!out || !buffer_size(&width,&height) || width<=0 || height<=0 || width>16384 || height>16384)return -EINVAL;
        std::lock_guard<std::mutex> hold(mLock);
        if(mEgl || mLocked)return -EINVAL;  // connected to EGL, or already locked (Surface::lock)
        const int32_t fmt=mFormat?mFormat:WINDOW_FORMAT_RGBA_8888;const size_t bytes=fmt==WINDOW_FORMAT_RGB_565?2:4;
        // The buffer keeps its contents between frames (Android copies the
        // previous frame back into the region outside the dirty rectangle).
        if(mBufferWidth!=width || mBufferHeight!=height || mBufferFormat!=fmt) {
            mBuffer.assign(static_cast<size_t>(width)*height*bytes,0);mBufferWidth=width;mBufferHeight=height;mBufferFormat=fmt;
        }
        std::memset(out,0,sizeof(*out));
        out->width=width;out->height=height;out->stride=width;out->format=fmt;out->bits=mBuffer.data();
        if(dirty){dirty->left=0;dirty->top=0;dirty->right=width;dirty->bottom=height;}
        mLocked=true;return 0;
    }
    int32_t unlock_and_post() {
        std::vector<uint32_t> bgra;int width=0,height=0;
        {
            std::lock_guard<std::mutex> hold(mLock);
            if(!mLocked)return -EINVAL;
            mLocked=false;width=mBufferWidth;height=mBufferHeight;bgra.resize(static_cast<size_t>(width)*height);
            const uint8_t* p=mBuffer.data();
            for(size_t i=0;i<bgra.size();++i) {
                if(mBufferFormat==WINDOW_FORMAT_RGB_565) {
                    const uint16_t v=static_cast<uint16_t>(p[2*i]|(p[2*i+1]<<8));
                    const uint32_t r=(v>>11)&31,g=(v>>5)&63,b=v&31;
                    bgra[i]=0xFF000000u|(((r<<3)|(r>>2))<<16)|(((g<<2)|(g>>4))<<8)|((b<<3)|(b>>2));
                } else {
                    const uint32_t a=mBufferFormat==WINDOW_FORMAT_RGBX_8888?255u:p[4*i+3];
                    bgra[i]=(a<<24)|(static_cast<uint32_t>(p[4*i])<<16)|(static_cast<uint32_t>(p[4*i+1])<<8)|p[4*i+2];
                }
            }
        }
        const int posted=post_frame(mQueue,bgra.data(),width,height);
        const uint64_t count=++mPosted;
        if(count==1 || count%100==0)line("ANDRODOS_APP_GL_WINDOW_POST=%d frame=%llu size=%dx%d posted=%d",mId,static_cast<unsigned long long>(count),width,height,posted);
        return posted?0:-EINVAL;
    }
protected:
    ~AppWindow() override {
        {std::lock_guard<std::mutex> hold(windows_lock);windows.erase(static_cast<ANativeWindow*>(this));}
        mBridge->release(mQueue);
    }
private:
    static int hook_setSwapInterval(ANativeWindow*,int){return android::OK;}
    static int hook_query(const ANativeWindow* window,int what,int* value) {
        auto* self=const_cast<AppWindow*>(getSelf(window));int width=0,height=0;
        switch(what) {
        case NATIVE_WINDOW_WIDTH:case NATIVE_WINDOW_DEFAULT_WIDTH:self->buffer_size(&width,&height);*value=width;return android::OK;
        case NATIVE_WINDOW_HEIGHT:case NATIVE_WINDOW_DEFAULT_HEIGHT:self->buffer_size(&width,&height);*value=height;return android::OK;
        case NATIVE_WINDOW_FORMAT:*value=self->format();return android::OK;
        case NATIVE_WINDOW_IS_VALID:*value=self->queue_size(&width,&height);return android::OK;
        case NATIVE_WINDOW_MIN_UNDEQUEUED_BUFFERS:*value=1;return android::OK;
        case NATIVE_WINDOW_MAX_BUFFER_COUNT:*value=3;return android::OK;
        case NATIVE_WINDOW_QUEUES_TO_WINDOW_COMPOSER:*value=1;return android::OK;
        case NATIVE_WINDOW_CONCRETE_TYPE:*value=NATIVE_WINDOW_SURFACE;return android::OK;
        case NATIVE_WINDOW_TRANSFORM_HINT:case NATIVE_WINDOW_CONSUMER_RUNNING_BEHIND:case NATIVE_WINDOW_DATASPACE:
        case NATIVE_WINDOW_BUFFER_AGE:case NATIVE_WINDOW_LAST_DEQUEUE_DURATION:case NATIVE_WINDOW_LAST_QUEUE_DURATION:
            *value=0;return android::OK;
        default:return android::BAD_VALUE;
        }
    }
    static int hook_perform(ANativeWindow* window,int operation,...) {
        AppWindow* self=getSelf(window);va_list args;va_start(args,operation);int result=android::OK;
        switch(operation) {
        case NATIVE_WINDOW_SET_BUFFERS_GEOMETRY:{const int w=va_arg(args,int),h=va_arg(args,int),f=va_arg(args,int);result=self->set_geometry(w,h,f);break;}
        case NATIVE_WINDOW_SET_BUFFERS_DIMENSIONS:{const int w=va_arg(args,int),h=va_arg(args,int);result=self->set_geometry(w,h,self->format());break;}
        case NATIVE_WINDOW_SET_BUFFERS_FORMAT:{const int f=va_arg(args,int);int w=0,h=0;{std::lock_guard<std::mutex> hold(self->mLock);w=self->mWidth;h=self->mHeight;}result=self->set_geometry(w,h,f);break;}
        case NATIVE_WINDOW_GET_NEXT_FRAME_ID:*va_arg(args,uint64_t*)=self->mBridge->next_frame(self->mQueue);break;
        case NATIVE_WINDOW_GET_LAST_DEQUEUE_START:case NATIVE_WINDOW_GET_LAST_DEQUEUE_DURATION:case NATIVE_WINDOW_GET_LAST_QUEUE_DURATION:
            *va_arg(args,int64_t*)=0;break;
        // Producer hints and settings the compositor's queue accepts.
        case NATIVE_WINDOW_SET_BUFFER_COUNT:case NATIVE_WINDOW_SET_SCALING_MODE:case NATIVE_WINDOW_ENABLE_FRAME_TIMESTAMPS:
        case NATIVE_WINDOW_SET_DEQUEUE_TIMEOUT:case NATIVE_WINDOW_ALLOCATE_BUFFERS:case NATIVE_WINDOW_SET_FRAME_TIMELINE_INFO:
        case NATIVE_WINDOW_SET_BUFFERS_DATASPACE:case NATIVE_WINDOW_SET_USAGE:case NATIVE_WINDOW_SET_USAGE64:
        case NATIVE_WINDOW_API_CONNECT:case NATIVE_WINDOW_API_DISCONNECT:case NATIVE_WINDOW_SET_BUFFERS_TRANSFORM:
        case NATIVE_WINDOW_SET_FRAME_RATE:case NATIVE_WINDOW_SET_SURFACE_DAMAGE:case NATIVE_WINDOW_SET_BUFFERS_TIMESTAMP:
        case NATIVE_WINDOW_SET_AUTO_PREROTATION:
            break;
        default:
            result=-ENOENT;  // NAME_NOT_FOUND, as Surface::perform answers an unknown operation
            line("ANDRODOS_APP_GL_WINDOW_PERFORM=unknown %d",operation);
            break;
        }
        va_end(args);return result;
    }
    static int hook_dequeueBuffer(ANativeWindow*,ANativeWindowBuffer**,int*){return android::INVALID_OPERATION;}
    static int hook_queueBuffer(ANativeWindow*,ANativeWindowBuffer*,int){return android::INVALID_OPERATION;}
    static int hook_cancelBuffer(ANativeWindow*,ANativeWindowBuffer*,int){return android::INVALID_OPERATION;}
    const AndroDosNativeWindowBridge* mBridge;void* mQueue;const uint64_t mSurface;int mId;
    std::mutex mLock;int32_t mWidth=0,mHeight=0,mFormat=0;int mEgl=0;bool mLocked=false;
    std::vector<uint8_t> mBuffer;int32_t mBufferWidth=0,mBufferHeight=0,mBufferFormat=0;std::atomic<uint64_t> mPosted{0};
};
// The windows of the JNI's Surface stand-ins (eglCreateWindowSurface of a SurfaceTexture).
std::unordered_map<const ANativeWindow*,AppWindow*> texture_surfaces;
AppWindow* app_window(const ANativeWindow* window) {
    std::lock_guard<std::mutex> hold(windows_lock);
    if(!window)return nullptr;
    if(windows.count(window))return static_cast<AppWindow*>(const_cast<ANativeWindow*>(window));
    const auto found=texture_surfaces.find(window);return found==texture_surfaces.end()?nullptr:found->second;
}
// An acquired window (the caller's reference), or null when the Surface has no queue.
// One Surface has one window while anyone holds it, as on Android, where it is
// the Surface's native object: a game told of a new size for the window it has
// keeps its EGL surface, and takes another window for a lost one.
AppWindow* window_from_surface(JNIEnv* env,jobject surface) {
    const auto* bridge=window_bridge();
    void* queue=bridge && env && surface?bridge->acquire(env,surface):nullptr;
    if(!queue)return nullptr;
    const uint64_t id=bridge->surface_id(queue);
    static std::mutex making;std::lock_guard<std::mutex> one(making);
    if(id) {
        std::lock_guard<std::mutex> hold(windows_lock);
        for(const auto* native:windows) {
            auto* window=static_cast<AppWindow*>(const_cast<ANativeWindow*>(native));
            // A window whose last reference just went is not brought back.
            if(window->surface()==id && window->getWeakRefs()->attemptIncStrong(nullptr)){bridge->release(queue);return window;}
        }
    }
    auto* window=new AppWindow(bridge,queue,id);window->incStrong(nullptr);
    line("ANDRODOS_APP_GL_WINDOW=%d from-surface",window->id());
    return window;
}

// ------------------------------------------------------- window surfaces ---
constexpr uint32_t kSurfaceMagic=0x41575346;  // 'AWSF'
struct WindowSurface {
    uint32_t magic=kSurfaceMagic;EGLDisplay display=EGL_NO_DISPLAY;EGLConfig config=nullptr;EGLSurface pbuffer=EGL_NO_SURFACE;
    AppWindow* window=nullptr;int width=0,height=0,id=0;bool opaque=true;uint64_t swaps=0;int64_t last_post_ns=0,presentation_ns=-1;
    std::vector<uint32_t> rgba,bgra;
};
std::mutex surfaces_lock;std::set<WindowSurface*> surfaces;std::atomic<int> next_surface{1};
WindowSurface* window_surface(EGLSurface surface) {
    auto* w=static_cast<WindowSurface*>(surface);
    std::lock_guard<std::mutex> hold(surfaces_lock);return surfaces.count(w)?w:nullptr;
}
EGLSurface angle_surface(EGLSurface surface){auto* w=window_surface(surface);return w?w->pbuffer:surface;}
WindowSurface* surface_of_pbuffer(EGLSurface pbuffer) {
    std::lock_guard<std::mutex> hold(surfaces_lock);
    for(auto* w:surfaces)if(w->pbuffer==pbuffer)return w;
    return nullptr;
}
EGLSurface make_pbuffer(EGLDisplay display,EGLConfig config,int width,int height) {
    const EGLint attributes[]={EGL_WIDTH,width,EGL_HEIGHT,height,EGL_NONE};
    return angle.createPbufferSurface(display,config,attributes);
}
int64_t now_ns(){LARGE_INTEGER now{},frequency{};QueryPerformanceCounter(&now);QueryPerformanceFrequency(&frequency);
    return frequency.QuadPart?static_cast<int64_t>(static_cast<double>(now.QuadPart)*1e9/static_cast<double>(frequency.QuadPart)):0;}
EGLSurface create_window_surface(EGLDisplay dpy,EGLConfig config,void* native) {
    load();
    AppWindow* window=app_window(static_cast<ANativeWindow*>(native));int width=0,height=0;
    if(!window || !window->buffer_size(&width,&height) || width<=0 || height<=0){set_error(EGL_BAD_NATIVE_WINDOW);return EGL_NO_SURFACE;}
    EGLint alpha=0;angle.getConfigAttrib(dpy,config,EGL_ALPHA_SIZE,&alpha);
    auto* w=new WindowSurface;w->display=dpy;w->config=config;w->window=window;w->width=width;w->height=height;w->opaque=alpha==0;w->id=next_surface.fetch_add(1);
    w->pbuffer=make_pbuffer(dpy,config,width,height);
    if(w->pbuffer==EGL_NO_SURFACE){delete w;return EGL_NO_SURFACE;}  // ANGLE's error stays for eglGetError
    window->incStrong(nullptr);window->set_egl(true);
    {std::lock_guard<std::mutex> hold(surfaces_lock);surfaces.insert(w);}
    line("ANDRODOS_APP_GL_SURFACE=%d window=%d size=%dx%d alpha=%d",w->id,window->id(),width,height,alpha);
    set_error(EGL_SUCCESS);return w;
}
void destroy_window_surface(WindowSurface* w,bool release_pbuffer) {
    {std::lock_guard<std::mutex> hold(surfaces_lock);surfaces.erase(w);}
    if(release_pbuffer)angle.destroySurface(w->display,w->pbuffer);
    w->window->set_egl(false);w->window->decStrong(nullptr);w->magic=0;delete w;
}
// The frame: the current context's default framebuffer read back, the app's
// read state saved and restored (ES 2: the framebuffer and pack alignment;
// ES 3: also the read framebuffer, pixel pack buffer and pack rows).
bool read_frame(WindowSurface& w) {
    const char* version=reinterpret_cast<const char*>(angle.getString(GL_VERSION));
    const bool es1=version && std::strstr(version,"OpenGL ES-C");
    const bool es3=version && !es1 && std::strncmp(version,"OpenGL ES ",10)==0 && version[10]>='3';
    const size_t count=static_cast<size_t>(w.width)*w.height;w.rgba.assign(count,0);
    GLint framebuffer=0,read_framebuffer=0,pack_buffer=0,alignment=4,row_length=0,skip_rows=0,skip_pixels=0;
    angle.getIntegerv(GL_PACK_ALIGNMENT,&alignment);
    if(!es1)angle.getIntegerv(GL_FRAMEBUFFER_BINDING,&framebuffer);
    if(es3) {
        angle.getIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read_framebuffer);angle.getIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pack_buffer);
        angle.getIntegerv(GL_PACK_ROW_LENGTH,&row_length);angle.getIntegerv(GL_PACK_SKIP_ROWS,&skip_rows);angle.getIntegerv(GL_PACK_SKIP_PIXELS,&skip_pixels);
        angle.bindFramebuffer(GL_READ_FRAMEBUFFER,0);angle.bindBuffer(GL_PIXEL_PACK_BUFFER,0);
        angle.pixelStorei(GL_PACK_ROW_LENGTH,0);angle.pixelStorei(GL_PACK_SKIP_ROWS,0);angle.pixelStorei(GL_PACK_SKIP_PIXELS,0);
    } else if(!es1)angle.bindFramebuffer(GL_FRAMEBUFFER,0);
    angle.pixelStorei(GL_PACK_ALIGNMENT,4);
    angle.readPixels(0,0,w.width,w.height,GL_RGBA,GL_UNSIGNED_BYTE,w.rgba.data());
    angle.pixelStorei(GL_PACK_ALIGNMENT,alignment);
    if(es3) {
        angle.pixelStorei(GL_PACK_ROW_LENGTH,row_length);angle.pixelStorei(GL_PACK_SKIP_ROWS,skip_rows);angle.pixelStorei(GL_PACK_SKIP_PIXELS,skip_pixels);
        angle.bindBuffer(GL_PIXEL_PACK_BUFFER,static_cast<GLuint>(pack_buffer));angle.bindFramebuffer(GL_READ_FRAMEBUFFER,static_cast<GLuint>(read_framebuffer));
    } else if(!es1)angle.bindFramebuffer(GL_FRAMEBUFFER,static_cast<GLuint>(framebuffer));
    w.bgra.resize(count);
    for(int row=0;row<w.height;++row) {
        const uint32_t* from=w.rgba.data()+static_cast<size_t>(w.height-1-row)*w.width;uint32_t* to=w.bgra.data()+static_cast<size_t>(row)*w.width;
        for(int col=0;col<w.width;++col) {
            const uint32_t c=from[col];
            to[col]=(c&0xFF00FF00u)|((c&0xFF)<<16)|((c>>16)&0xFF)|(w.opaque?0xFF000000u:0u);
        }
    }
    return true;
}
// A window its producer or its view resized: the next frame is drawn into a
// pbuffer of the new size (contents are new, as in a dequeued buffer).
void sync_size(WindowSurface& w) {
    int width=0,height=0;
    if(!w.window->buffer_size(&width,&height) || width<=0 || height<=0 || (width==w.width && height==w.height))return;
    EGLSurface replacement=make_pbuffer(w.display,w.config,width,height);
    if(replacement==EGL_NO_SURFACE){line("ANDRODOS_APP_GL_RESIZE_ERROR=%d 0x%x",w.id,static_cast<unsigned>(angle.getError()));return;}
    if(angle.getCurrentSurface(EGL_DRAW)==w.pbuffer || angle.getCurrentSurface(EGL_READ)==w.pbuffer) {
        EGLSurface draw=angle.getCurrentSurface(EGL_DRAW),read=angle.getCurrentSurface(EGL_READ);
        if(draw==w.pbuffer)draw=replacement;
        if(read==w.pbuffer)read=replacement;
        if(!angle.makeCurrent(w.display,draw,read,angle.getCurrentContext())){angle.destroySurface(w.display,replacement);return;}
    }
    angle.destroySurface(w.display,w.pbuffer);
    w.pbuffer=replacement;w.width=width;w.height=height;
    line("ANDRODOS_APP_GL_RESIZE=%d size=%dx%d",w.id,width,height);
}
EGLBoolean swap(WindowSurface& w) {
    if(angle.getCurrentSurface(EGL_DRAW)!=w.pbuffer){set_error(EGL_BAD_SURFACE);return EGL_FALSE;}
    read_frame(w);
    // Pacing: one frame per refresh (16.6 ms), as the queue paces a producer;
    // a video encoder's input makes its producer wait itself.
    constexpr int64_t kInterval=16666667;
    const int64_t now=now_ns();
    if(w.last_post_ns && now-w.last_post_ns<kInterval && !taker_waits(w.window->queue()))Sleep(static_cast<DWORD>((kInterval-(now-w.last_post_ns))/1000000));
    AndroDosSetPictureTime(w.presentation_ns);
    const int posted=post_frame(w.window->queue(),w.bgra.data(),w.width,w.height);
    AndroDosSetPictureTime(-1);
    w.last_post_ns=now_ns();
    const uint64_t swaps=++w.swaps;
    if(swaps==1 || swaps%100==0)line("ANDRODOS_APP_GL_SWAP=%d frame=%llu size=%dx%d posted=%d",w.id,static_cast<unsigned long long>(swaps),w.width,w.height,posted);
    if(!posted) {
        int width=0,height=0;
        if(!w.window->queue_size(&width,&height)){set_error(EGL_BAD_NATIVE_WINDOW);return EGL_FALSE;}  // the window is gone
    }
    sync_size(w);
    set_error(EGL_SUCCESS);return EGL_TRUE;
}

// ------------------------------------- EGL images of hardware buffers ---
constexpr EGLenum kNativeBuffer=0x3140;  // EGL_NATIVE_BUFFER_ANDROID
struct BufferImage {
    AHardwareBuffer* buffer;
    explicit BufferImage(AHardwareBuffer* held):buffer(held) {}
    BufferImage(const BufferImage&)=delete;
    ~BufferImage(){AndroDosBuffers()->release(buffer);}
};
std::mutex images_lock;std::unordered_map<const void*,std::shared_ptr<BufferImage>> buffer_images;  // by the EGLImage the app has
// ANGLE's functions, which this layer's stand before.
PFNEGLCREATEIMAGEKHRPROC real_eglCreateImageKHR=nullptr;PFNEGLDESTROYIMAGEKHRPROC real_eglDestroyImageKHR=nullptr;
decltype(&::eglCreateImage) real_eglCreateImage=nullptr;decltype(&::eglDestroyImage) real_eglDestroyImage=nullptr;
PFNGLEGLIMAGETARGETTEXTURE2DOESPROC real_image_texture=nullptr;PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC real_image_renderbuffer=nullptr;
PFNGLEGLIMAGETARGETTEXSTORAGEEXTPROC real_image_storage=nullptr;PFNGLEGLIMAGETARGETTEXTURESTORAGEEXTPROC real_image_texture_storage=nullptr;
bool buffer_images_work(){return real_eglCreateImageKHR && real_eglDestroyImageKHR && real_image_texture && AndroDosBuffers();}
std::shared_ptr<BufferImage> buffer_image(const void* image) {
    std::lock_guard<std::mutex> hold(images_lock);const auto found=buffer_images.find(image);return found==buffer_images.end()?nullptr:found->second;
}
EGLClientBuffer EGLAPIENTRY app_eglGetNativeClientBufferANDROID(const AHardwareBuffer* buffer) {
    const auto* buffers=AndroDosBuffers();AHardwareBuffer* held=buffers?buffers->hold(buffer):nullptr;
    if(!held){set_error(EGL_BAD_PARAMETER);return nullptr;}
    buffers->release(held);clear_error();return reinterpret_cast<EGLClientBuffer>(held);  // the app keeps the buffer until the image is made
}
template<typename Attribute> void* create_buffer_image(EGLDisplay dpy,EGLContext context,EGLClientBuffer client,const Attribute* attributes) {
    const auto fail=[](EGLint error)->void*{set_error(error);return nullptr;};
    if(dpy==EGL_NO_DISPLAY || dpy!=app_display)return fail(EGL_BAD_DISPLAY);
    if(context!=EGL_NO_CONTEXT)return fail(EGL_BAD_CONTEXT);
    for(const Attribute* p=attributes;p && *p!=EGL_NONE;p+=2)if(p[0]!=EGL_IMAGE_PRESERVED_KHR)return fail(EGL_BAD_ATTRIBUTE);
    const auto* buffers=AndroDosBuffers();AHardwareBuffer* held=buffers?buffers->hold(client):nullptr;
    if(!held)return fail(EGL_BAD_PARAMETER);
    auto image=std::make_shared<BufferImage>(held);
    AndroDosBufferView v;buffers->view(held,&v);
    const bool colours=v.format>=1 && v.format<=4;  // RGBA_8888, RGBX_8888, RGB_888, RGB_565
    if(!(v.usage&kAndroDosGpuSampled) || v.layers!=1 || (!colours && (v.planes!=3 || v.plane[0].pixel!=1)))return fail(EGL_BAD_PARAMETER);
    void* name=image.get();
    {std::lock_guard<std::mutex> hold(images_lock);buffer_images.emplace(name,std::move(image));}
    static std::atomic<int> logged{0};
    if(logged.fetch_add(1)<4)line("ANDRODOS_APP_GL_BUFFER_IMAGE=made size=%ux%u format=0x%x",v.width,v.height,v.format);
    clear_error();return name;
}
bool forget_buffer_image(const void* image) {
    std::shared_ptr<BufferImage> last;  // released outside the lock
    std::lock_guard<std::mutex> hold(images_lock);const auto found=buffer_images.find(image);
    if(found==buffer_images.end())return false;
    last=std::move(found->second);buffer_images.erase(found);clear_error();return true;
}
EGLImageKHR EGLAPIENTRY app_eglCreateImageKHR(EGLDisplay dpy,EGLContext context,EGLenum target,EGLClientBuffer buffer,const EGLint* attributes) {
    if(target==kNativeBuffer)return create_buffer_image(dpy,context,buffer,attributes);
    own_error_set=false;return real_eglCreateImageKHR(dpy,context,target,buffer,attributes);
}
EGLImage EGLAPIENTRY app_eglCreateImage(EGLDisplay dpy,EGLContext context,EGLenum target,EGLClientBuffer buffer,const EGLAttrib* attributes) {
    if(target==kNativeBuffer)return create_buffer_image(dpy,context,buffer,attributes);
    own_error_set=false;return real_eglCreateImage(dpy,context,target,buffer,attributes);
}
EGLBoolean EGLAPIENTRY app_eglDestroyImageKHR(EGLDisplay dpy,EGLImageKHR image){
    if(forget_buffer_image(image))return EGL_TRUE;
    own_error_set=false;return real_eglDestroyImageKHR(dpy,image);
}
EGLBoolean EGLAPIENTRY app_eglDestroyImage(EGLDisplay dpy,EGLImage image){
    if(forget_buffer_image(image))return EGL_TRUE;
    own_error_set=false;return real_eglDestroyImage(dpy,image);
}

// The pixels into the 2D texture that is bound (the app's unpack state kept).
void upload_pixels(const uint32_t* pixels,uint32_t width,uint32_t height,uint32_t row) {
    auto& gl=androdos_app_gl;
    const char* version=reinterpret_cast<const char*>(angle.getString(GL_VERSION));
    const bool es3=version && std::strncmp(version,"OpenGL ES 3",11)==0;
    std::vector<uint32_t> tight;
    if(!es3 && row!=width) {
        tight.resize(static_cast<size_t>(width)*height);
        for(uint32_t y=0;y<height;++y)std::memcpy(&tight[static_cast<size_t>(y)*width],pixels+static_cast<size_t>(y)*row,static_cast<size_t>(width)*4);
        pixels=tight.data();
    }
    struct Unpack{GLenum name;GLint wanted,kept;} unpack[]={{GL_UNPACK_ALIGNMENT,4,4},{GL_UNPACK_ROW_LENGTH,static_cast<GLint>(row),0},{GL_UNPACK_SKIP_ROWS,0,0},{GL_UNPACK_SKIP_PIXELS,0,0}};
    const size_t count=es3?4:1;GLint buffer=0;
    if(es3){angle.getIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&buffer);if(buffer)angle.bindBuffer(GL_PIXEL_UNPACK_BUFFER,0);}
    for(size_t i=0;i<count;++i){angle.getIntegerv(unpack[i].name,&unpack[i].kept);angle.pixelStorei(unpack[i].name,unpack[i].wanted);}
    gl.glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,static_cast<GLsizei>(width),static_cast<GLsizei>(height),0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    for(size_t i=0;i<count;++i)angle.pixelStorei(unpack[i].name,unpack[i].kept);
    if(buffer)angle.bindBuffer(GL_PIXEL_UNPACK_BUFFER,static_cast<GLuint>(buffer));
}
// A buffer's image to the app's texture. A 2D texture takes the pixels itself;
// an external one can only be another image's, so it gets one of a 2D texture
// made for it, whose contents ANGLE keeps for the external texture when the
// 2D one is deleted (EGLImage siblings).
bool texture_from_buffer(const BufferImage& image,GLenum target) {
    AndroDosBufferView v;AndroDosBuffers()->view(image.buffer,&v);
    std::vector<uint32_t> converted;uint32_t row=0;const uint32_t* pixels=AndroDosBufferPixels(v,converted,&row);
    if(!pixels)return false;
    if(target==GL_TEXTURE_2D){upload_pixels(pixels,v.width,v.height,row);return true;}
    if(target!=GL_TEXTURE_EXTERNAL_OES)return false;
    auto& gl=androdos_app_gl;GLint bound=0;GLuint source=0;
    angle.getIntegerv(GL_TEXTURE_BINDING_2D,&bound);gl.glGenTextures(1,&source);gl.glBindTexture(GL_TEXTURE_2D,source);
    gl.glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);gl.glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    gl.glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);gl.glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    upload_pixels(pixels,v.width,v.height,row);
    gl.glBindTexture(GL_TEXTURE_2D,static_cast<GLuint>(bound));
    const EGLint none[]={EGL_NONE};const EGLDisplay display=angle.getCurrentDisplay();
    const EGLImageKHR made=real_eglCreateImageKHR(display,angle.getCurrentContext(),EGL_GL_TEXTURE_2D_KHR,reinterpret_cast<EGLClientBuffer>(static_cast<uintptr_t>(source)),none);
    if(made)real_image_texture(target,made);
    else line("ANDRODOS_APP_GL_BUFFER_IMAGE=failed size=%ux%u egl=0x%x",v.width,v.height,static_cast<unsigned>(angle.getError()));
    gl.glDeleteTextures(1,&source);
    if(made)real_eglDestroyImageKHR(display,made);
    return made!=EGL_NO_IMAGE_KHR;
}
// An image this layer made means nothing to ANGLE: where it cannot be used, no
// image goes there, and GL reports GL_INVALID_VALUE itself.
void GL_APIENTRY app_glEGLImageTargetTexture2DOES(GLenum target,GLeglImageOES image) {
    const auto held=buffer_image(image);
    if(!held)real_image_texture(target,image);
    else if(angle.getCurrentContext()!=EGL_NO_CONTEXT && !texture_from_buffer(*held,target))real_image_texture(target,nullptr);
}
void GL_APIENTRY app_glEGLImageTargetRenderbufferStorageOES(GLenum target,GLeglImageOES image){real_image_renderbuffer(target,buffer_image(image)?nullptr:image);}
void GL_APIENTRY app_glEGLImageTargetTexStorageEXT(GLenum target,GLeglImageOES image,const GLint* attributes){real_image_storage(target,buffer_image(image)?nullptr:image,attributes);}
void GL_APIENTRY app_glEGLImageTargetTextureStorageEXT(GLuint texture,GLeglImageOES image,const GLint* attributes){real_image_texture_storage(texture,buffer_image(image)?nullptr:image,attributes);}

// ANGLE's own, where this layer stands before them (fences below).
decltype(&::eglDestroyContext) real_eglDestroyContext=nullptr;
PFNEGLCREATESYNCKHRPROC real_eglCreateSyncKHR=nullptr;PFNEGLDESTROYSYNCKHRPROC real_eglDestroySyncKHR=nullptr;
PFNEGLCLIENTWAITSYNCKHRPROC real_eglClientWaitSyncKHR=nullptr;PFNEGLWAITSYNCKHRPROC real_eglWaitSyncKHR=nullptr;
PFNEGLGETSYNCATTRIBKHRPROC real_eglGetSyncAttribKHR=nullptr;
decltype(&::eglCreateSync) real_eglCreateSync=nullptr;decltype(&::eglDestroySync) real_eglDestroySync=nullptr;
decltype(&::eglClientWaitSync) real_eglClientWaitSync=nullptr;decltype(&::eglWaitSync) real_eglWaitSync=nullptr;
decltype(&::eglGetSyncAttrib) real_eglGetSyncAttrib=nullptr;

// ------------------------------------------------- this layer's EGL ---
std::string filtered_extensions(const char* list) {
    // Window surfaces are pbuffers read back at the swap: the extensions that
    // reach into a window's buffers (partial update, buffer age, sub-buffer
    // posts, D3D share handles) are not offered; swap with damage is (the
    // damage is a hint: the whole frame is queued).
    static const char* const kHidden[]={"EGL_KHR_partial_update","EGL_EXT_buffer_age","EGL_NV_post_sub_buffer","EGL_ANGLE_query_surface_pointer",
        "EGL_ANGLE_surface_d3d_texture_2d_share_handle","EGL_ANGLE_d3d_share_handle_client_buffer","EGL_ANGLE_window_fixed_size",
        "EGL_ANGLE_direct_composition","EGL_ANGLE_windows_ui_composition","EGL_KHR_mutable_render_buffer","EGL_ANDROID_front_buffer_auto_refresh"};
    std::string out;const char* p=list?list:"";
    while(*p) {
        while(*p==' ')++p;
        const char* end=p;while(*end && *end!=' ')++end;
        const std::string name(p,end);p=end;
        if(name.empty())continue;
        bool hidden=false;for(const char* h:kHidden)hidden|=name==h;
        if(!hidden){if(!out.empty())out+=' ';out+=name;}
    }
    if(fences.usable())for(const char* fence:{"EGL_KHR_fence_sync","EGL_KHR_wait_sync"})
        if((" "+out+" ").find(std::string(" ")+fence+" ")==std::string::npos){if(!out.empty())out+=' ';out+=fence;}
    for(const char* extra:{"EGL_ANDROID_presentation_time","EGL_KHR_swap_buffers_with_damage","EGL_EXT_swap_buffers_with_damage",
            "EGL_ANDROID_get_native_client_buffer","EGL_ANDROID_image_native_buffer"})
        if((buffer_images_work() || std::strstr(extra,"native")==nullptr) && (" "+out+" ").find(std::string(" ")+extra+" ")==std::string::npos){if(!out.empty())out+=' ';out+=extra;}
    return out;
}
// ------------------------------------------------------ the GL extensions ---
// Apps see only the GL extensions whose functions this table offers: an
// extension the original GLES extension headers declare when ANGLE has every
// function of its block (scripts/app-gl-names.py), as a driver advertises
// what its eglGetProcAddress answers. An extension those headers do not
// declare (ANGLE's and Chromium's own: GL_ANGLE_base_vertex_base_instance,
// GL_CHROMIUM_bind_uniform_location, ...) has no slot here, so
// eglGetProcAddress answers null for its functions, and it is not offered:
// Skia's GrGLInterface::validate refuses an interface that advertises an
// extension without its functions (Flutter: "Failed to set up Skia Gr context").
struct ExtensionFunctions{const char* name;std::vector<size_t> functions;};
const ExtensionFunctions kExtensions[]={
#define ANDRODOS_APP_GL_EXTENSION(name,...) {name,{__VA_ARGS__}},
#include "app_gl_extensions.inc"
#undef ANDRODOS_APP_GL_EXTENSION
};
bool extension_offered(const std::string& name) {
    static const std::unordered_map<std::string,bool> offered=[]{
        std::unordered_map<std::string,bool> m;
        for(const auto& e:kExtensions) {
            bool all=true;for(size_t f:e.functions)all=all && (f==kCount || available[f]);
            m.emplace(e.name,all);
        }
        return m;}();
    const auto found=offered.find(name);return found!=offered.end() && found->second;
}
struct ExtensionList{std::string joined;std::vector<std::string> names;};
// The offered part of a context's GL_EXTENSIONS (one list per distinct string; never freed).
const ExtensionList& offered_extensions(const char* raw) {
    static std::mutex lock;static std::unordered_map<std::string,ExtensionList> lists;
    std::lock_guard<std::mutex> hold(lock);
    const auto known=lists.find(raw);if(known!=lists.end())return known->second;
    ExtensionList out;size_t hidden=0;
    for(const char* p=raw;*p;) {
        while(*p==' ')++p;
        const char* end=p;while(*end && *end!=' ')++end;
        std::string name(p,end);p=end;
        if(name.empty())continue;
        if(!extension_offered(name)){++hidden;continue;}
        if(!out.joined.empty())out.joined+=' ';
        out.joined+=name;out.names.push_back(std::move(name));
    }
    line("ANDRODOS_APP_GL_EXTENSIONS=offered %zu hidden %zu",out.names.size(),hidden);
    return lists.emplace(raw,std::move(out)).first->second;
}
decltype(&::glGetStringi) real_glGetStringi=nullptr;decltype(&::glGetIntegerv) real_glGetIntegerv=nullptr;
const GLubyte* GL_APIENTRY app_glGetString(GLenum name) {
    const GLubyte* value=angle.getString(name);
    if(name!=GL_EXTENSIONS || !value)return value;
    return reinterpret_cast<const GLubyte*>(offered_extensions(reinterpret_cast<const char*>(value)).joined.c_str());
}
const GLubyte* GL_APIENTRY app_glGetStringi(GLenum name,GLuint index) {
    const GLubyte* raw=name==GL_EXTENSIONS?angle.getString(GL_EXTENSIONS):nullptr;
    if(!raw)return real_glGetStringi(name,index);   // other names, or no context: GL's own answer
    const auto& list=offered_extensions(reinterpret_cast<const char*>(raw));
    if(index>=list.names.size())return real_glGetStringi(name,0xFFFFFFFFu);  // GL_INVALID_VALUE, from GL itself
    return reinterpret_cast<const GLubyte*>(list.names[index].c_str());
}
void GL_APIENTRY app_glGetIntegerv(GLenum name,GLint* data) {
    real_glGetIntegerv(name,data);
    if(name!=GL_NUM_EXTENSIONS || !data)return;
    // GL_NUM_EXTENSIONS is an OpenGL ES 3 query (an ES 2 context reports GL_INVALID_ENUM and writes nothing).
    const GLubyte* version=angle.getString(GL_VERSION);const GLubyte* raw=angle.getString(GL_EXTENSIONS);
    if(version && raw && std::strncmp(reinterpret_cast<const char*>(version),"OpenGL ES 3",11)==0)
        *data=static_cast<GLint>(offered_extensions(reinterpret_cast<const char*>(raw)).names.size());
}
EGLint EGLAPIENTRY app_eglGetError(void) {
    if(own_error_set){own_error_set=false;const EGLint error=own_error;own_error=EGL_SUCCESS;if(angle.loaded)angle.getError();return error;}
    return angle.loaded?angle.getError():EGL_NOT_INITIALIZED;
}
EGLDisplay EGLAPIENTRY app_eglGetDisplay(EGLNativeDisplayType id) {
    if(id!=EGL_DEFAULT_DISPLAY){set_error(EGL_BAD_PARAMETER);return EGL_NO_DISPLAY;}
    EGLDisplay display=default_display();
    set_error(display==EGL_NO_DISPLAY?EGL_NOT_INITIALIZED:EGL_SUCCESS);return display;
}
constexpr EGLenum kPlatformAndroid=0x3141;  // EGL_PLATFORM_ANDROID_KHR
EGLDisplay EGLAPIENTRY app_eglGetPlatformDisplay(EGLenum platform,void* native,const EGLAttrib* attributes) {
    if(platform==kPlatformAndroid && native==EGL_DEFAULT_DISPLAY && (!attributes || attributes[0]==EGL_NONE))return app_eglGetDisplay(EGL_DEFAULT_DISPLAY);
    set_error(platform==kPlatformAndroid?EGL_BAD_ATTRIBUTE:EGL_BAD_PARAMETER);return EGL_NO_DISPLAY;
}
EGLDisplay EGLAPIENTRY app_eglGetPlatformDisplayEXT(EGLenum platform,void* native,const EGLint* attributes) {
    if(platform==kPlatformAndroid && native==EGL_DEFAULT_DISPLAY && (!attributes || attributes[0]==EGL_NONE))return app_eglGetDisplay(EGL_DEFAULT_DISPLAY);
    set_error(platform==kPlatformAndroid?EGL_BAD_ATTRIBUTE:EGL_BAD_PARAMETER);return EGL_NO_DISPLAY;
}
EGLBoolean EGLAPIENTRY app_eglInitialize(EGLDisplay dpy,EGLint* major,EGLint* minor) {
    const EGLBoolean result=angle.initialize(dpy,major,minor);
    if(result && dpy==app_display){std::lock_guard<std::mutex> hold(display_lock);++initialized;}
    return result;
}
EGLBoolean EGLAPIENTRY app_eglTerminate(EGLDisplay dpy) {
    if(dpy!=app_display)return angle.terminate(dpy);
    {
        std::lock_guard<std::mutex> hold(display_lock);
        if(initialized>1){--initialized;set_error(EGL_SUCCESS);return EGL_TRUE;}  // others still use it (Android's count)
        initialized=0;
    }
    // The last terminate: the display's window surfaces go with it.
    std::vector<WindowSurface*> owned;
    {std::lock_guard<std::mutex> hold(surfaces_lock);for(auto* w:surfaces)if(w->display==dpy)owned.push_back(w);}
    for(auto* w:owned)destroy_window_surface(w,true);
    if(fences.made() || fences.finished())line("ANDRODOS_APP_GL_FENCES=%d finished=%d",fences.made(),fences.finished());
    fences.display_ends();
    return angle.terminate(dpy);
}
const char* EGLAPIENTRY app_eglQueryString(EGLDisplay dpy,EGLint name) {
    const char* value=angle.queryString(dpy,name);
    if(name!=EGL_EXTENSIONS || dpy==EGL_NO_DISPLAY || !value)return value;
    static std::mutex lock;static std::unordered_map<std::string,std::string> lists;
    std::lock_guard<std::mutex> hold(lock);
    auto& out=lists[value];if(out.empty())out=filtered_extensions(value);
    return out.c_str();
}
// EGL_RECORDABLE_ANDROID and EGL_FRAMEBUFFER_TARGET_ANDROID ask for configs a
// video encoder or the composer can take; frames here are read back, which
// any config allows: the attributes are dropped from the request and every
// config answers EGL_TRUE for them.
constexpr EGLint kRecordable=0x3142,kFramebufferTarget=0x3147;
EGLBoolean EGLAPIENTRY app_eglChooseConfig(EGLDisplay dpy,const EGLint* attrib_list,EGLConfig* configs,EGLint size,EGLint* count) {
    std::vector<EGLint> attributes;bool surface_type=false;
    for(const EGLint* p=attrib_list;p && *p!=EGL_NONE;p+=2) {
        if(p[0]==kRecordable || p[0]==kFramebufferTarget)continue;
        // Window surfaces are pbuffers: a config for windows must make them.
        EGLint value=p[1];
        if(p[0]==EGL_SURFACE_TYPE){surface_type=true;if(value!=EGL_DONT_CARE && (value&EGL_WINDOW_BIT))value|=EGL_PBUFFER_BIT;}
        attributes.push_back(p[0]);attributes.push_back(value);
    }
    if(!surface_type){attributes.push_back(EGL_SURFACE_TYPE);attributes.push_back(EGL_WINDOW_BIT|EGL_PBUFFER_BIT);}
    attributes.push_back(EGL_NONE);
    return angle.chooseConfig(dpy,attributes.data(),configs,size,count);
}
EGLBoolean EGLAPIENTRY app_eglGetConfigAttrib(EGLDisplay dpy,EGLConfig config,EGLint attribute,EGLint* value) {
    if(attribute==kRecordable || attribute==kFramebufferTarget) {
        EGLint id=0;if(!angle.getConfigAttrib(dpy,config,EGL_CONFIG_ID,&id))return EGL_FALSE;
        if(value)*value=EGL_TRUE;set_error(EGL_SUCCESS);return EGL_TRUE;
    }
    if(attribute==EGL_NATIVE_VISUAL_ID) {
        // The window format the config draws (Android's EGL answers the
        // ANativeWindow format to give setBuffersGeometry).
        EGLint alpha=0,red=0;
        if(!angle.getConfigAttrib(dpy,config,EGL_ALPHA_SIZE,&alpha) || !angle.getConfigAttrib(dpy,config,EGL_RED_SIZE,&red))return EGL_FALSE;
        if(value)*value=red==5?WINDOW_FORMAT_RGB_565:alpha?WINDOW_FORMAT_RGBA_8888:WINDOW_FORMAT_RGBX_8888;
        set_error(EGL_SUCCESS);return EGL_TRUE;
    }
    return angle.getConfigAttrib(dpy,config,attribute,value);
}
EGLSurface EGLAPIENTRY app_eglCreateWindowSurface(EGLDisplay dpy,EGLConfig config,EGLNativeWindowType win,const EGLint*) {
    return create_window_surface(dpy,config,reinterpret_cast<void*>(win));
}
EGLSurface EGLAPIENTRY app_eglCreatePlatformWindowSurface(EGLDisplay dpy,EGLConfig config,void* win,const EGLAttrib*) {
    return create_window_surface(dpy,config,win);
}
EGLSurface EGLAPIENTRY app_eglCreatePlatformWindowSurfaceEXT(EGLDisplay dpy,EGLConfig config,void* win,const EGLint*) {
    return create_window_surface(dpy,config,win);
}
// No native pixmaps on Android's EGL either (eglCreatePixmapSurface fails).
EGLSurface EGLAPIENTRY app_eglCreatePixmapSurface(EGLDisplay,EGLConfig,EGLNativePixmapType,const EGLint*){set_error(EGL_BAD_NATIVE_PIXMAP);return EGL_NO_SURFACE;}
EGLSurface EGLAPIENTRY app_eglCreatePlatformPixmapSurface(EGLDisplay,EGLConfig,void*,const EGLAttrib*){set_error(EGL_BAD_NATIVE_PIXMAP);return EGL_NO_SURFACE;}
EGLSurface EGLAPIENTRY app_eglCreatePlatformPixmapSurfaceEXT(EGLDisplay,EGLConfig,void*,const EGLint*){set_error(EGL_BAD_NATIVE_PIXMAP);return EGL_NO_SURFACE;}
EGLBoolean EGLAPIENTRY app_eglCopyBuffers(EGLDisplay,EGLSurface,EGLNativePixmapType){set_error(EGL_BAD_NATIVE_PIXMAP);return EGL_FALSE;}
EGLBoolean EGLAPIENTRY app_eglDestroySurface(EGLDisplay dpy,EGLSurface surface) {
    if(auto* w=window_surface(surface)) {
        const EGLBoolean result=angle.destroySurface(dpy,w->pbuffer);
        destroy_window_surface(w,false);return result;
    }
    return angle.destroySurface(dpy,surface);
}
EGLBoolean EGLAPIENTRY app_eglMakeCurrent(EGLDisplay dpy,EGLSurface draw,EGLSurface read,EGLContext context) {
    return angle.makeCurrent(dpy,angle_surface(draw),angle_surface(read),context);
}
EGLSurface EGLAPIENTRY app_eglGetCurrentSurface(EGLint which) {
    EGLSurface surface=angle.getCurrentSurface(which);
    if(auto* w=surface!=EGL_NO_SURFACE?surface_of_pbuffer(surface):nullptr)return w;
    return surface;
}
EGLBoolean EGLAPIENTRY app_eglQuerySurface(EGLDisplay dpy,EGLSurface surface,EGLint attribute,EGLint* value) {
    if(auto* w=window_surface(surface)) {
        if(attribute==EGL_WIDTH || attribute==EGL_HEIGHT)sync_size(*w);  // a resized window's size before the next frame
        return angle.querySurface(dpy,w->pbuffer,attribute,value);
    }
    return angle.querySurface(dpy,surface,attribute,value);
}
EGLBoolean EGLAPIENTRY app_eglSurfaceAttrib(EGLDisplay dpy,EGLSurface surface,EGLint attribute,EGLint value) {
    // A window surface keeps its contents between frames (one pbuffer), which
    // meets both swap behaviours.
    if(window_surface(surface) && attribute==EGL_SWAP_BEHAVIOR && (value==EGL_BUFFER_PRESERVED || value==EGL_BUFFER_DESTROYED)){set_error(EGL_SUCCESS);return EGL_TRUE;}
    return angle.surfaceAttrib(dpy,angle_surface(surface),attribute,value);
}
EGLBoolean EGLAPIENTRY app_eglBindTexImage(EGLDisplay dpy,EGLSurface surface,EGLint buffer){return angle.bindTexImage(dpy,angle_surface(surface),buffer);}
EGLBoolean EGLAPIENTRY app_eglReleaseTexImage(EGLDisplay dpy,EGLSurface surface,EGLint buffer){return angle.releaseTexImage(dpy,angle_surface(surface),buffer);}
EGLBoolean EGLAPIENTRY app_eglSwapBuffers(EGLDisplay dpy,EGLSurface surface) {
    if(auto* w=window_surface(surface))return swap(*w);
    return angle.swapBuffers(dpy,surface);
}
EGLBoolean EGLAPIENTRY app_eglSwapBuffersWithDamage(EGLDisplay dpy,EGLSurface surface,const EGLint*,EGLint) {
    return app_eglSwapBuffers(dpy,surface);  // the whole frame is queued; the damage is a hint
}
// EGL_ANDROID_presentation_time: the time of the frames from the next swap on
// (Android sets it as the window's buffer timestamp). A window shows a frame as
// it is swapped; an ImageReader and a video encoder give the frame this time.
EGLBoolean EGLAPIENTRY app_eglPresentationTimeANDROID(EGLDisplay,EGLSurface surface,EGLnsecsANDROID time) {
    auto* w=window_surface(surface);
    if(!w){set_error(EGL_BAD_SURFACE);return EGL_FALSE;}
    w->presentation_ns=time;
    set_error(EGL_SUCCESS);return EGL_TRUE;
}
EGLBoolean EGLAPIENTRY app_eglSwapInterval(EGLDisplay dpy,EGLint interval){return angle.swapInterval(dpy,interval);}
// A request for OpenGL ES 2 gets ES 3, which is backward compatible with it
// (EGL_KHR_create_context allows it, and Android's drivers do it), as HWUI's
// contexts do (hwui_egl.cpp: an ES 2 context of ANGLE's D3D11 back end faulted
// in indexed draws); the request as made if ES 3 cannot be had.
EGLContext EGLAPIENTRY app_eglCreateContext(EGLDisplay dpy,EGLConfig config,EGLContext share,const EGLint* attrib_list) {
    std::vector<EGLint> attributes;bool upgraded=false;
    for(const EGLint* p=attrib_list;p && *p!=EGL_NONE;p+=2) {
        const bool version=p[0]==EGL_CONTEXT_CLIENT_VERSION && p[1]==2;
        attributes.push_back(p[0]);attributes.push_back(version?3:p[1]);upgraded|=version;
    }
    attributes.push_back(EGL_NONE);
    EGLContext context=upgraded?angle.createContext(dpy,config,share,attributes.data()):EGL_NO_CONTEXT;
    if(context!=EGL_NO_CONTEXT)fences.context_made(dpy,config,context,share,attributes.data());
    else {context=angle.createContext(dpy,config,share,attrib_list);fences.context_made(dpy,config,context,share,attrib_list);}
    // The first contexts, and apart from them the first refusals with what was
    // asked: an app that tries ES 3.2 and then less has several.
    static std::atomic<int> made{0},refused{0};
    if(context!=EGL_NO_CONTEXT) {
        if(made.fetch_add(1)<4)line("ANDRODOS_APP_GL_CONTEXT=%s",upgraded?"es3-for-es2":"as-requested");
    } else if(refused.fetch_add(1)<8) {
        std::string asked;char pair[40];
        for(const EGLint* p=attrib_list;p && *p!=EGL_NONE && asked.size()<400;p+=2){std::snprintf(pair,sizeof(pair)," %x=%x",static_cast<unsigned>(p[0]),static_cast<unsigned>(p[1]));asked+=pair;}
        line("ANDRODOS_APP_GL_CONTEXT=failed share=%d asked=%s",share!=EGL_NO_CONTEXT,asked.empty()?" -":asked.c_str());
    }
    return context;
}
EGLBoolean EGLAPIENTRY app_eglDestroyContext(EGLDisplay dpy,EGLContext context) {
    fences.context_ends(context);return real_eglDestroyContext(dpy,context);
}

// ------------------------------------------------------------- fences ---
// EGL_KHR_fence_sync and EGL 1.5's functions (egl_fences.h). ANGLE keeps its
// other kinds of sync objects (EGL_KHR_reusable_sync).
template<typename T> T own_fence(EGLint error,T result){set_error(error);return result;}
EGLSyncKHR EGLAPIENTRY app_eglCreateSyncKHR(EGLDisplay dpy,EGLenum type,const EGLint* attributes) {
    if(type!=EGL_SYNC_FENCE_KHR){own_error_set=false;return real_eglCreateSyncKHR(dpy,type,attributes);}
    EGLint error=EGL_SUCCESS;const EGLSync made=fences.create(dpy,attributes && *attributes!=EGL_NONE,&error);return own_fence(error,made);
}
EGLSync EGLAPIENTRY app_eglCreateSync(EGLDisplay dpy,EGLenum type,const EGLAttrib* attributes) {
    if(type!=EGL_SYNC_FENCE){own_error_set=false;return real_eglCreateSync(dpy,type,attributes);}
    EGLint error=EGL_SUCCESS;const EGLSync made=fences.create(dpy,attributes && *attributes!=EGL_NONE,&error);return own_fence(error,made);
}
#define FENCE_FUNCTION(result,name,parameters,arguments,call) \
    result EGLAPIENTRY app_##name parameters { \
        if(!fences.known(sync)){own_error_set=false;return real_##name arguments;} \
        EGLint error=EGL_SUCCESS;const result answer=fences.call;return own_fence(error,answer); \
    }
FENCE_FUNCTION(EGLBoolean,eglDestroySyncKHR,(EGLDisplay dpy,EGLSyncKHR sync),(dpy,sync),destroy(dpy,sync,&error))
FENCE_FUNCTION(EGLBoolean,eglDestroySync,(EGLDisplay dpy,EGLSync sync),(dpy,sync),destroy(dpy,sync,&error))
FENCE_FUNCTION(EGLint,eglClientWaitSyncKHR,(EGLDisplay dpy,EGLSyncKHR sync,EGLint flags,EGLTimeKHR timeout),(dpy,sync,flags,timeout),client_wait(dpy,sync,timeout,&error))
FENCE_FUNCTION(EGLint,eglClientWaitSync,(EGLDisplay dpy,EGLSync sync,EGLint flags,EGLTime timeout),(dpy,sync,flags,timeout),client_wait(dpy,sync,timeout,&error))
FENCE_FUNCTION(EGLint,eglWaitSyncKHR,(EGLDisplay dpy,EGLSyncKHR sync,EGLint flags),(dpy,sync,flags),server_wait(dpy,sync,flags,&error))
FENCE_FUNCTION(EGLBoolean,eglWaitSync,(EGLDisplay dpy,EGLSync sync,EGLint flags),(dpy,sync,flags),server_wait(dpy,sync,flags,&error))
FENCE_FUNCTION(EGLBoolean,eglGetSyncAttribKHR,(EGLDisplay dpy,EGLSyncKHR sync,EGLint attribute,EGLint* value),(dpy,sync,attribute,value),attribute(dpy,sync,attribute,value,&error))
FENCE_FUNCTION(EGLBoolean,eglGetSyncAttrib,(EGLDisplay dpy,EGLSync sync,EGLint attribute,EGLAttrib* value),(dpy,sync,attribute,value),attribute(dpy,sync,attribute,value,&error))
#undef FENCE_FUNCTION

void install_overrides() {
#define OVERRIDE(name,function) (androdos_app_gl.name=&function,available[k_##name]=true)
    // Without ANGLE every display request fails (EGL_NOT_INITIALIZED) and
    // eglGetError says so; the rest stays the loud stub.
    OVERRIDE(eglGetError,app_eglGetError);
    OVERRIDE(eglGetDisplay,app_eglGetDisplay);OVERRIDE(eglGetPlatformDisplay,app_eglGetPlatformDisplay);OVERRIDE(eglGetPlatformDisplayEXT,app_eglGetPlatformDisplayEXT);
    if(!angle.loaded)return;
    OVERRIDE(eglInitialize,app_eglInitialize);OVERRIDE(eglTerminate,app_eglTerminate);OVERRIDE(eglQueryString,app_eglQueryString);
    OVERRIDE(eglChooseConfig,app_eglChooseConfig);OVERRIDE(eglGetConfigAttrib,app_eglGetConfigAttrib);
    OVERRIDE(eglCreateWindowSurface,app_eglCreateWindowSurface);OVERRIDE(eglCreatePlatformWindowSurface,app_eglCreatePlatformWindowSurface);
    OVERRIDE(eglCreatePlatformWindowSurfaceEXT,app_eglCreatePlatformWindowSurfaceEXT);
    OVERRIDE(eglCreatePixmapSurface,app_eglCreatePixmapSurface);OVERRIDE(eglCreatePlatformPixmapSurface,app_eglCreatePlatformPixmapSurface);
    OVERRIDE(eglCreatePlatformPixmapSurfaceEXT,app_eglCreatePlatformPixmapSurfaceEXT);OVERRIDE(eglCopyBuffers,app_eglCopyBuffers);
    OVERRIDE(eglDestroySurface,app_eglDestroySurface);OVERRIDE(eglMakeCurrent,app_eglMakeCurrent);OVERRIDE(eglGetCurrentSurface,app_eglGetCurrentSurface);
    OVERRIDE(eglQuerySurface,app_eglQuerySurface);OVERRIDE(eglSurfaceAttrib,app_eglSurfaceAttrib);
    OVERRIDE(eglBindTexImage,app_eglBindTexImage);OVERRIDE(eglReleaseTexImage,app_eglReleaseTexImage);
    OVERRIDE(eglSwapBuffers,app_eglSwapBuffers);OVERRIDE(eglSwapBuffersWithDamageKHR,app_eglSwapBuffersWithDamage);
    OVERRIDE(eglSwapBuffersWithDamageEXT,app_eglSwapBuffersWithDamage);OVERRIDE(eglPresentationTimeANDROID,app_eglPresentationTimeANDROID);
    OVERRIDE(eglSwapInterval,app_eglSwapInterval);OVERRIDE(eglCreateContext,app_eglCreateContext);
    // The GL extensions apps see (offered_extensions); ANGLE has these three.
    if(available[k_glGetString] && available[k_glGetStringi] && available[k_glGetIntegerv]) {
        real_glGetStringi=androdos_app_gl.glGetStringi;real_glGetIntegerv=androdos_app_gl.glGetIntegerv;
        OVERRIDE(glGetString,app_glGetString);OVERRIDE(glGetStringi,app_glGetStringi);OVERRIDE(glGetIntegerv,app_glGetIntegerv);
    }
    // EGL images of hardware buffers, with ANGLE's own images.
#define STAND_BEFORE(slot,name,function) if(available[k_##name]){slot=androdos_app_gl.name;OVERRIDE(name,function);}
    STAND_BEFORE(real_eglCreateImageKHR,eglCreateImageKHR,app_eglCreateImageKHR)STAND_BEFORE(real_eglDestroyImageKHR,eglDestroyImageKHR,app_eglDestroyImageKHR)
    STAND_BEFORE(real_eglCreateImage,eglCreateImage,app_eglCreateImage)STAND_BEFORE(real_eglDestroyImage,eglDestroyImage,app_eglDestroyImage)
    STAND_BEFORE(real_image_texture,glEGLImageTargetTexture2DOES,app_glEGLImageTargetTexture2DOES)
    STAND_BEFORE(real_image_renderbuffer,glEGLImageTargetRenderbufferStorageOES,app_glEGLImageTargetRenderbufferStorageOES)
    STAND_BEFORE(real_image_storage,glEGLImageTargetTexStorageEXT,app_glEGLImageTargetTexStorageEXT)
    STAND_BEFORE(real_image_texture_storage,glEGLImageTargetTextureStorageEXT,app_glEGLImageTargetTextureStorageEXT)
    if(fences.usable()) {
#define FENCE_BEFORE(name) STAND_BEFORE(real_##name,name,app_##name)
        FENCE_BEFORE(eglDestroyContext)
        FENCE_BEFORE(eglCreateSyncKHR)FENCE_BEFORE(eglDestroySyncKHR)FENCE_BEFORE(eglClientWaitSyncKHR)FENCE_BEFORE(eglWaitSyncKHR)FENCE_BEFORE(eglGetSyncAttribKHR)
        FENCE_BEFORE(eglCreateSync)FENCE_BEFORE(eglDestroySync)FENCE_BEFORE(eglClientWaitSync)FENCE_BEFORE(eglWaitSync)FENCE_BEFORE(eglGetSyncAttrib)
#undef FENCE_BEFORE
    }
#undef STAND_BEFORE
    if(buffer_images_work())OVERRIDE(eglGetNativeClientBufferANDROID,app_eglGetNativeClientBufferANDROID);
#undef OVERRIDE
}

// ------------------------------------------- System V callbacks of apps ---
// Functions that take a callback get the app's System V function through a
// trampoline in the Windows convention ANGLE calls.
using SysvDebug=void (SYSV*)(GLenum,GLenum,GLuint,GLenum,GLsizei,const GLchar*,const void*);
struct DebugCallback{SysvDebug callback;const void* user;};
void GL_APIENTRY debug_trampoline(GLenum source,GLenum type,GLuint id,GLenum severity,GLsizei length,const GLchar* message,const void* user) {
    const auto* c=static_cast<const DebugCallback*>(user);if(c && c->callback)c->callback(source,type,id,severity,length,message,c->user);
}
DebugCallback* keep_callback(SysvDebug callback,const void* user) {
    static std::mutex lock;static std::vector<DebugCallback*> kept;  // live as long as a context may call them
    if(!callback)return nullptr;
    std::lock_guard<std::mutex> hold(lock);kept.push_back(new DebugCallback{callback,user});return kept.back();
}
SYSV void sysv_glDebugMessageCallback(SysvDebug callback,const void* user) {
    DebugCallback* c=keep_callback(callback,user);
    androdos_app_gl.glDebugMessageCallback(c?debug_trampoline:nullptr,c);
}
SYSV void sysv_glDebugMessageCallbackKHR(SysvDebug callback,const void* user) {
    DebugCallback* c=keep_callback(callback,user);
    androdos_app_gl.glDebugMessageCallbackKHR(c?debug_trampoline:nullptr,c);
}
// EGL_KHR_debug and the blob cache take System V callbacks ANGLE cannot
// call; neither is offered to apps' ELF code (eglGetProcAddress answers null),
// and a library that imports them gets the answer of an EGL without them.
SYSV EGLint sysv_eglDebugMessageControlKHR(void*,const EGLAttrib*) {
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))line("ANDRODOS_APP_GL eglDebugMessageControlKHR=not-offered");
    return EGL_BAD_ATTRIBUTE;
}
SYSV void sysv_eglSetBlobCacheFuncsANDROID(EGLDisplay,void*,void*) {
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))line("ANDRODOS_APP_GL eglSetBlobCacheFuncsANDROID=not-offered");
}
void* sysv_symbol(const char* name);
SYSV void* sysv_eglGetProcAddress(const char* name) {
    load();
    const size_t index=index_of(name);
    if(index==k_eglDebugMessageControlKHR || index==k_eglSetBlobCacheFuncsANDROID)return nullptr;
    if(index>=kCount || !available[index])return nullptr;
    return sysv_symbol(name);
}
void* sysv_symbol(const char* name) {
    const size_t index=index_of(name);
    if(index>=kCount)return nullptr;
    switch(index) {
    case k_eglGetProcAddress:return reinterpret_cast<void*>(&sysv_eglGetProcAddress);
    case k_glDebugMessageCallback:return reinterpret_cast<void*>(&sysv_glDebugMessageCallback);
    case k_glDebugMessageCallbackKHR:return reinterpret_cast<void*>(&sysv_glDebugMessageCallbackKHR);
    case k_eglDebugMessageControlKHR:return reinterpret_cast<void*>(&sysv_eglDebugMessageControlKHR);
    case k_eglSetBlobCacheFuncsANDROID:return reinterpret_cast<void*>(&sysv_eglSetBlobCacheFuncsANDROID);
    default:return kSysv[index];
    }
}

// ------------------------------------------------- NDK window functions ---
ANativeWindow* ndk_from_surface(JNIEnv* env,jobject surface){return window_from_surface(env,surface);}
void ndk_acquire(ANativeWindow* window){if(auto* w=app_window(window))w->incStrong(nullptr);}
void ndk_release(ANativeWindow* window){if(auto* w=app_window(window))w->decStrong(nullptr);}
int32_t ndk_width(ANativeWindow* window){auto* w=app_window(window);int width=0,height=0;return w && w->buffer_size(&width,&height)?width:-EINVAL;}
int32_t ndk_height(ANativeWindow* window){auto* w=app_window(window);int width=0,height=0;return w && w->buffer_size(&width,&height)?height:-EINVAL;}
int32_t ndk_format(ANativeWindow* window){auto* w=app_window(window);return w?w->format():-EINVAL;}
int32_t ndk_geometry(ANativeWindow* window,int32_t width,int32_t height,int32_t format){auto* w=app_window(window);return w?w->set_geometry(width,height,format):-EINVAL;}
int32_t ndk_lock(ANativeWindow* window,ANativeWindow_Buffer* out,ARect* dirty){auto* w=app_window(window);return w?w->lock(out,dirty):-EINVAL;}
int32_t ndk_unlock_post(ANativeWindow* window){auto* w=app_window(window);return w?w->unlock_and_post():-EINVAL;}
bool ndk_is_surface(JNIEnv* env,ANativeWindow* window,jobject surface) {
    const auto* bridge=window_bridge();auto* w=app_window(window);
    void* queue=bridge && w && env && surface?bridge->acquire(env,surface):nullptr;
    if(!queue)return false;
    const bool same=bridge->same_queue(queue,w->queue())!=0;bridge->release(queue);return same;
}
const AndroDosNdkWindows kNdkWindows{sizeof(AndroDosNdkWindows),ndk_from_surface,ndk_acquire,ndk_release,ndk_width,ndk_height,ndk_format,
    ndk_geometry,ndk_lock,ndk_unlock_post,ndk_is_surface};
}  // namespace

ANativeWindow* AndroDosWindowOfQueue(void* queue) {
    auto* window=new AppWindow(window_bridge(),queue);window->incStrong(nullptr);
    line("ANDRODOS_APP_GL_WINDOW=%d from-queue",window->id());return window;
}
void* AndroDosQueueOfWindow(ANativeWindow* window) {
    const auto* bridge=window_bridge();auto* w=app_window(window);return bridge && w?bridge->retain(w->queue()):nullptr;
}
void AndroDosAcquireWindow(ANativeWindow* window){ndk_acquire(window);}
void AndroDosReleaseWindow(ANativeWindow* window){ndk_release(window);}
jobject AndroDosSurfaceOfWindow(JNIEnv* env,ANativeWindow* window) {
    const auto* bridge=window_bridge();auto* w=app_window(window);return bridge && w?bridge->queue_surface(env,w->queue()):nullptr;
}

// libGLESv1_CM's array functions with a bounds argument, which the GLES10,
// GLES11 and GLImpl JNI calls for its Buffer arguments: as Android's
// libGLESv1_CM gives them (frameworks/native opengl/libs/GLES_CM/gl.cpp), the
// array function itself; the count is not checked there either.
extern "C" {
void GL_APIENTRY glColorPointerBounds(GLint size,GLenum type,GLsizei stride,const GLvoid* pointer,GLsizei){androdos_app_gl.glColorPointer(size,type,stride,pointer);}
void GL_APIENTRY glNormalPointerBounds(GLenum type,GLsizei stride,const GLvoid* pointer,GLsizei){androdos_app_gl.glNormalPointer(type,stride,pointer);}
void GL_APIENTRY glTexCoordPointerBounds(GLint size,GLenum type,GLsizei stride,const GLvoid* pointer,GLsizei){androdos_app_gl.glTexCoordPointer(size,type,stride,pointer);}
void GL_APIENTRY glVertexPointerBounds(GLint size,GLenum type,GLsizei stride,const GLvoid* pointer,GLsizei){androdos_app_gl.glVertexPointer(size,type,stride,pointer);}
void GL_APIENTRY glPointSizePointerOESBounds(GLenum type,GLsizei stride,const GLvoid* pointer,GLsizei){androdos_app_gl.glPointSizePointerOES(type,stride,pointer);}
void GL_APIENTRY glMatrixIndexPointerOESBounds(GLint size,GLenum type,GLsizei stride,const GLvoid* pointer,GLsizei){androdos_app_gl.glMatrixIndexPointerOES(size,type,stride,pointer);}
void GL_APIENTRY glWeightPointerOESBounds(GLint size,GLenum type,GLsizei stride,const GLvoid* pointer,GLsizei){androdos_app_gl.glWeightPointerOES(size,type,stride,pointer);}
}

// The JNI's windows (EGL14, EGL15, EGLImpl: eglCreateWindowSurface of a Surface).
namespace android {
sp<ANativeWindow> android_view_Surface_getNativeWindow(JNIEnv* env,jobject surface) {
    AppWindow* window=window_from_surface(env,surface);
    sp<ANativeWindow> held(window);
    if(window)window->decStrong(nullptr);  // the sp holds it now
    return held;
}
inline namespace androdos_app_gl_standin {
sp<IGraphicBufferProducer> SurfaceTexture_getProducer(JNIEnv* env,jobject surface_texture) {
    const auto* bridge=window_bridge();
    void* queue=bridge?AndroDosSurfaceTextureQueue(env,surface_texture):nullptr;
    if(!queue)return nullptr;
    auto* window=new AppWindow(bridge,queue);window->incStrong(nullptr);
    line("ANDRODOS_APP_GL_WINDOW=%d from-surface-texture",window->id());
    return sp<IGraphicBufferProducer>::make(static_cast<ANativeWindow*>(window));
}
IGraphicBufferProducer::~IGraphicBufferProducer(){static_cast<AppWindow*>(mWindow)->decStrong(nullptr);}
Surface::Surface(const sp<IGraphicBufferProducer>& producer,bool) {
    if(producer==nullptr)return;
    auto* window=static_cast<AppWindow*>(producer->window());window->incStrong(nullptr);
    std::lock_guard<std::mutex> hold(windows_lock);texture_surfaces.emplace(static_cast<ANativeWindow*>(this),window);
}
Surface::~Surface() {
    AppWindow* window=nullptr;
    {std::lock_guard<std::mutex> hold(windows_lock);const auto found=texture_surfaces.find(static_cast<ANativeWindow*>(this));
        if(found!=texture_surfaces.end()){window=found->second;texture_surfaces.erase(found);}}
    if(window)window->decStrong(nullptr);  // outside the lock: the window's own end takes it
}
}
// EGLImpl.getInitCount: the display's initialize count (Android's egl_display_t).
EGLint egl_get_init_count(EGLDisplay dpy) {
    std::lock_guard<std::mutex> hold(display_lock);
    return dpy!=EGL_NO_DISPLAY && dpy==app_display?initialized:0;
}
}

extern "C" __declspec(dllexport) const AndroDosNdkWindows* AndroDosNdkWindowFunctions(){return &kNdkWindows;}
extern "C" __declspec(dllexport) void* AndroDosAppGlSysvSymbol(const char* name){return sysv_symbol(name);}
extern "C" __declspec(dllexport) int AndroDosAppGlAvailable(){return 1;}

bool AndroDosRegisterSurfaceTexture(JNIEnv*);  // surface_texture.cpp
bool AndroDosRegisterTextureLayer(JNIEnv*);    // hwui_texture_layer.cpp
// The original GL JNI's natives (resource_runtime.cpp, with the module's other JNI).
bool AndroDosRegisterAppGl(JNIEnv* env) {
    if(env->GetJavaVM(&java_vm)!=JNI_OK || !java_vm)return false;
    if(!AndroDosRegisterSurfaceTexture(env) || !AndroDosRegisterTextureLayer(env)) {
        if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}
        line("ANDRODOS_APP_GL_REGISTER=failed SurfaceTexture");return false;
    }
    using Register=int (*)(JNIEnv*);
    static const struct {const char* name;Register function;} kRegistrations[]={
        {"EGL14",register_android_opengl_jni_EGL14},{"EGL15",register_android_opengl_jni_EGL15},{"EGLExt",register_android_opengl_jni_EGLExt},
        {"GLES10",register_android_opengl_jni_GLES10},{"GLES10Ext",register_android_opengl_jni_GLES10Ext},{"GLES11",register_android_opengl_jni_GLES11},
        {"GLES11Ext",register_android_opengl_jni_GLES11Ext},{"GLES20",register_android_opengl_jni_GLES20},{"GLES30",register_android_opengl_jni_GLES30},
        {"GLES31",register_android_opengl_jni_GLES31},{"GLES31Ext",register_android_opengl_jni_GLES31Ext},{"GLES32",register_android_opengl_jni_GLES32},
        {"EGLImpl",register_com_google_android_gles_jni_EGLImpl},{"GLImpl",register_com_google_android_gles_jni_GLImpl},
        {"GLUtils",android::register_android_opengl_classes}};
    for(const auto& r:kRegistrations) {
        if(r.function(env)<0 || env->ExceptionCheck()) {
            if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}
            line("ANDRODOS_APP_GL_REGISTER=failed %s",r.name);return false;
        }
    }
    return true;
}
