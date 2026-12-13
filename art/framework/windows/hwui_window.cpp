// SPDX-License-Identifier: Apache-2.0
// A5 milestone 2 (art/framework/GPU-HOST.md): HWUI's GPU renderer for the
// Framework's windows. ANativeWindow_fromSurface (the libandroid_runtime
// function HardwareRenderer's JNI calls for setSurface) gives an
// ANativeWindow over the compositor's buffer queue behind the
// android.view.Surface (framework_surface.cpp, through the bridge the
// activity host installs). HWUI's EglManager makes its EGL surface from it
// (hwui_egl.cpp); finished frames are queued to the queue as the
// BLASTBufferQueue producer queues buffers, so the compositor's commit,
// sync and presentation rules are the ones software frames follow.
//
// AndroDosHwuiGpuInstall (called when the process draws on the GPU, after the
// window presenter is installed) checks EGL and registers the original
// HardwareRenderer and HardwareRendererObserver JNI; the activity host then
// enables ThreadedRenderer. Without it nothing here runs.
#include <jni.h>
#include <windows.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <system/window.h>
#include <ui/ANativeObjectBase.h>
#include <utils/Errors.h>
#include <utils/RefBase.h>
#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <set>
#include <string>
#include "framework_gpu.h"
#include "hwui_gpu.h"
#include "gpu_select.h"
#include "gpu_frame.h"
#include "renderthread/RenderProxy.h"
#include "renderthread/RenderThread.h"

namespace android {
int register_android_view_ThreadedRenderer(JNIEnv*);
int register_android_graphics_HardwareRendererObserver(JNIEnv*);
}
namespace {
const AndroDosNativeWindowBridge* bridge=nullptr;
JavaVM* java_vm=nullptr;  // for the device-loss notice from the RenderThread
std::atomic<DWORD> render_thread_id{0};
android::uirenderer::renderthread::JVMAttachHook render_thread_hook=nullptr;
// HWUI's start hook, run first on the RenderThread and on its CommonPool
// workers (it attaches them to the VM): the RenderThread's id identifies
// the RenderThread's frames.
void render_thread_started(const char* name) {
    if(name && std::string(name)=="RenderThread")render_thread_id.store(GetCurrentThreadId());
    std::fprintf(stderr,"ANDRODOS_GPU_HWUI_RENDER_THREAD=%s tid=%lu\n",name?name:"",GetCurrentThreadId());std::fflush(stderr);
    if(render_thread_hook)render_thread_hook(name);
}
class HostWindow;
std::mutex windows_lock;std::set<const ANativeWindow*> windows;
// An ANativeWindow over one Surface's queue. Its buffers are drawn by EGL
// (hwui_egl.cpp), which queues each finished frame; it never hands out CPU
// buffers (dequeueBuffer fails, as for a Surface connected to EGL).
class HostWindow : public android::ANativeObjectBase<ANativeWindow,HostWindow,android::RefBase> {
public:
    explicit HostWindow(void* queue):mQueue(queue) {
        ANativeWindow::setSwapInterval=hook_setSwapInterval;
        ANativeWindow::query=hook_query;
        ANativeWindow::perform=hook_perform;
        ANativeWindow::dequeueBuffer=hook_dequeueBuffer;
        ANativeWindow::queueBuffer=hook_queueBuffer;
        ANativeWindow::cancelBuffer=hook_cancelBuffer;
        ANativeWindow::dequeueBuffer_DEPRECATED=nullptr;ANativeWindow::lockBuffer_DEPRECATED=nullptr;
        ANativeWindow::queueBuffer_DEPRECATED=nullptr;ANativeWindow::cancelBuffer_DEPRECATED=nullptr;
        std::lock_guard<std::mutex> hold(windows_lock);windows.insert(static_cast<ANativeWindow*>(this));
    }
    void* queue() const {return mQueue;}
protected:
    ~HostWindow() override {
        {std::lock_guard<std::mutex> hold(windows_lock);windows.erase(static_cast<ANativeWindow*>(this));}
        bridge->release(mQueue);
    }
private:
    static int hook_setSwapInterval(ANativeWindow*,int){return android::OK;}
    static int hook_query(const ANativeWindow* window,int what,int* value) {
        const HostWindow* self=getSelf(window);int width=0,height=0;
        switch(what) {
        case NATIVE_WINDOW_WIDTH:case NATIVE_WINDOW_DEFAULT_WIDTH:
            bridge->size(self->mQueue,&width,&height);*value=width;return android::OK;
        case NATIVE_WINDOW_HEIGHT:case NATIVE_WINDOW_DEFAULT_HEIGHT:
            bridge->size(self->mQueue,&width,&height);*value=height;return android::OK;
        case NATIVE_WINDOW_FORMAT:*value=WINDOW_FORMAT_RGBA_8888;return android::OK;
        case NATIVE_WINDOW_IS_VALID:*value=bridge->size(self->mQueue,&width,&height);return android::OK;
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
        HostWindow* self=getSelf(window);
        va_list args;va_start(args,operation);int result=android::OK;
        switch(operation) {
        case NATIVE_WINDOW_GET_NEXT_FRAME_ID:*va_arg(args,uint64_t*)=bridge->next_frame(self->mQueue);break;
        case NATIVE_WINDOW_GET_LAST_DEQUEUE_START:case NATIVE_WINDOW_GET_LAST_DEQUEUE_DURATION:case NATIVE_WINDOW_GET_LAST_QUEUE_DURATION:
            *va_arg(args,int64_t*)=0;break;
        // Producer hints and settings the compositor's queue accepts.
        case NATIVE_WINDOW_SET_BUFFER_COUNT:case NATIVE_WINDOW_SET_SCALING_MODE:case NATIVE_WINDOW_ENABLE_FRAME_TIMESTAMPS:
        case NATIVE_WINDOW_SET_DEQUEUE_TIMEOUT:case NATIVE_WINDOW_ALLOCATE_BUFFERS:case NATIVE_WINDOW_SET_FRAME_TIMELINE_INFO:
        case NATIVE_WINDOW_SET_BUFFERS_DATASPACE:case NATIVE_WINDOW_SET_BUFFERS_FORMAT:case NATIVE_WINDOW_SET_USAGE:
        case NATIVE_WINDOW_SET_USAGE64:case NATIVE_WINDOW_API_CONNECT:case NATIVE_WINDOW_API_DISCONNECT:
        case NATIVE_WINDOW_SET_BUFFERS_TRANSFORM:case NATIVE_WINDOW_SET_BUFFERS_DIMENSIONS:case NATIVE_WINDOW_SET_FRAME_RATE:
        case NATIVE_WINDOW_SET_SURFACE_DAMAGE:case NATIVE_WINDOW_SET_BUFFERS_TIMESTAMP:case NATIVE_WINDOW_SET_AUTO_PREROTATION:
            break;
        default:
            result=-ENOENT;  // NAME_NOT_FOUND, as Surface::perform answers an unknown operation
            std::fprintf(stderr,"ANDRODOS_GPU_HWUI_WINDOW_PERFORM=unknown %d\n",operation);std::fflush(stderr);
            break;
        }
        va_end(args);return result;
    }
    static int hook_dequeueBuffer(ANativeWindow*,ANativeWindowBuffer**,int*){return android::INVALID_OPERATION;}
    static int hook_queueBuffer(ANativeWindow*,ANativeWindowBuffer*,int){return android::INVALID_OPERATION;}
    static int hook_cancelBuffer(ANativeWindow*,ANativeWindowBuffer*,int){return android::INVALID_OPERATION;}
    void* mQueue;
};
const HostWindow* host_window(ANativeWindow* window) {
    std::lock_guard<std::mutex> hold(windows_lock);
    return window && windows.count(window)?static_cast<const HostWindow*>(window):nullptr;
}
}

namespace androdos_hwui {
bool is_window(ANativeWindow* window){return host_window(window)!=nullptr;}
bool window_size(ANativeWindow* window,int* width,int* height) {
    auto* w=host_window(window);return w && bridge->size(w->queue(),width,height)!=0;
}
bool window_post(ANativeWindow* window,const uint32_t* pixels,int width,int height,int64_t render_us,int64_t start_ns) {
    auto* w=host_window(window);return w && bridge->post_frame(w->queue(),pixels,width,height,render_us,start_ns)!=0;
}
void record_stage(int stage,int64_t ns){if(bridge && bridge->stage)bridge->stage(stage,ns);}
bool window_post_gpu(ANativeWindow* window,AndroDosGpuFrame* frame,int width,int height,int64_t render_us,int64_t start_ns) {
    auto* w=host_window(window);
    if(!w){androdos_gpu::frame_release(frame);return false;}
    return bridge->post_gpu(w->queue(),frame,width,height,render_us,start_ns)!=0;
}
// The RenderThread is attached to the VM (HWUI's start hook); the activity
// host only flips its switches and posts to the main thread, so this never
// waits for the UI thread (which may be waiting for this frame).
void notify_lost(const char* signal) {
    JNIEnv* env=nullptr;
    if(!java_vm || java_vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)!=JNI_OK || !env) {
        androdos_gpu::emit("ANDRODOS_GPU_LOST_FALLBACK=no-java-thread\n");return;
    }
    jclass host=env->FindClass("com/androdos/host/HostActivityLauncher");
    jmethodID lost=host?env->GetStaticMethodID(host,"gpuLost","(Ljava/lang/String;)V"):nullptr;
    jstring reason=lost?env->NewStringUTF(signal?signal:"unknown"):nullptr;
    if(reason)env->CallStaticVoidMethod(host,lost,reason);
    const bool failed=env->ExceptionCheck() || !reason;
    if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}
    if(reason)env->DeleteLocalRef(reason);
    if(host)env->DeleteLocalRef(host);
    androdos_gpu::emit("ANDRODOS_GPU_LOST_FALLBACK=%s\n",failed?"java-call-failed":"software-requested");
}
bool on_render_thread(){return render_thread_id.load()==GetCurrentThreadId();}
HANDLE display_released=nullptr;  // set by AndroDosHwuiGpuShutdown
void display_terminated(){if(display_released)SetEvent(display_released);}
}

// libandroid_runtime's ANativeWindow_fromSurface: an acquired window, or null.
extern "C" ANativeWindow* ANativeWindow_fromSurface(JNIEnv* env,jobject surface) {
    if(!bridge)return nullptr;
    void* queue=bridge->acquire(env,surface);if(!queue)return nullptr;
    auto* window=new HostWindow(queue);
    window->incStrong(reinterpret_cast<void*>(ANativeWindow_acquire));  // the caller's reference
    return window;
}
// libnativewindow's ANativeWindow_setBuffersDataSpace (not in host graphics).
extern "C" int32_t ANativeWindow_setBuffersDataSpace(ANativeWindow* window,int32_t dataSpace) {
    if(!window || dataSpace<0)return -EINVAL;
    return native_window_set_buffers_data_space(window,static_cast<android_dataspace_t>(dataSpace));
}

// At process end (after DestroyJavaVM, before the window presenter stops):
// HWUI's RenderThread releases its GL as for TRIM_MEMORY_COMPLETE
// (CacheManager::trimMemory -> RenderThread::destroyRenderingContext ->
// EglManager::destroy), so no ANGLE context or device is left current on it
// while the process unloads ANGLE. Waits up to five seconds.
extern "C" __declspec(dllexport) void AndroDosHwuiGpuShutdown() {
    if(!bridge)return;
    androdos_hwui::display_released=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if(!androdos_hwui::display_released)return;
    android::uirenderer::renderthread::RenderProxy::trimMemory(static_cast<int>(android::uirenderer::TrimLevel::COMPLETE));
    const bool released=WaitForSingleObject(androdos_hwui::display_released,5000)==WAIT_OBJECT_0;
    std::fprintf(stderr,"ANDRODOS_GPU_HWUI_SHUTDOWN=%s\n",released?"rendering-context-released":"rendering-context-kept");std::fflush(stderr);
}
extern "C" __declspec(dllexport) int AndroDosHwuiGpuInstall(JNIEnv* env,const AndroDosNativeWindowBridge* windows_bridge) {
    if(!env || !windows_bridge || bridge || !windows_bridge->post_frame || !windows_bridge->stage || !windows_bridge->post_gpu)return 0;
    std::string identity;
    if(!androdos_hwui::egl_check(identity)){std::fputs("ANDRODOS_GPU_HWUI_EGL=unavailable\n",stderr);std::fflush(stderr);return 0;}
    bridge=windows_bridge;
    if(env->GetJavaVM(&java_vm)!=JNI_OK)java_vm=nullptr;
    if(android::register_android_view_ThreadedRenderer(env)<0 || env->ExceptionCheck())return 0;
    if(android::register_android_graphics_HardwareRendererObserver(env)<0 || env->ExceptionCheck())return 0;
    using android::uirenderer::renderthread::RenderThread;
    render_thread_hook=RenderThread::getOnStartHook();RenderThread::setOnStartHook(&render_thread_started);
    std::fprintf(stderr,"ANDRODOS_GPU_HWUI_EGL=%s\n",identity.c_str());std::fflush(stderr);
    return 1;
}
