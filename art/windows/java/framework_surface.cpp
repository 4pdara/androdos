// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.view.SurfaceControl, android.graphics.BLASTBufferQueue and
// android.view.Surface natives: the AndroDos compositor model, the part of
// SurfaceFlinger and of the app-side buffer queue an app process talks to.
// Layers, transactions, queues and surfaces are real objects owned by the
// original NativeAllocationRegistry finalizers or Java release calls.
//
// A transaction collects per-layer changes (visibility and opacity flags,
// window crop, parent, buffer, frame-rate hints, blur regions) and commits
// them atomically on apply, as SurfaceFlinger does. Software drawing (the A2
// path, ThreadedRenderer disabled until A5) locks a 32-bit RGBA buffer owned by
// the queue: Surface.lockCanvas binds it to the original Canvas through the
// HWUI resource module, and unlockCanvasAndPost queues the frame to the layer
// in a transaction, through BLASTBufferQueue's sync and pending-transaction
// rules. What stays unregistered, and why, is in art/framework/natives-allowed.json.
// The engine builds with NOUSER/NOGDI (ART's names collide with them); this
// unit presents windows, so it alone takes the user and GDI declarations.
#undef NOUSER
#undef NOGDI
#include <windows.h>
#include <jni.h>
#include "app_uid.h"
#include "framework_gpu.h"
#include "framework_parcel.h"
#include "framework_buffer.h"
#include "frame_clock.h"
#include "back_button.h"
#include "full_screen_bar.h"
#include "picture_fit.h"
#include <nativehelper/jni_macros.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <deque>
#include <limits>
#include <map>
#include <mutex>
#include <new>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>
#include <zlib.h>
#include <propsys.h>

using AndroDosCanvasBind=int (*)(JNIEnv*,jobject,void*,int,int,int,int,int,int,int);
struct AndroDosInputTarget;
AndroDosInputTarget* AndroDosInputTargetFromChannel(JNIEnv*,jobject);
void AndroDosInputTargetRelease(AndroDosInputTarget*);
bool AndroDosInputSendPointer(AndroDosInputTarget*,uint32_t,int32_t,int32_t,int32_t,int32_t,int64_t,int64_t,float,float);
void AndroDosInputCounts(AndroDosInputTarget*,uint64_t[3]);
bool AndroDosInputSendFocus(AndroDosInputTarget*,bool);
bool AndroDosInputSendMouse(AndroDosInputTarget*,int32_t,int32_t,int64_t,int64_t,float,float,float,float);
bool AndroDosInputSendKey(AndroDosInputTarget*,int32_t,int32_t,int32_t,int32_t,int32_t,int32_t,int64_t,int64_t,char16_t typed=0);
bool AndroDosInputSetKeypad(JNIEnv*);
int64_t AndroDosUptimeNanos();
bool AndroDosWindowThreadPost(void (*fn)(void*),void* arg);
// A5 GPU presentation (art/framework/GPU-HOST.md), provided by the resource
// module (gpu_present.cpp) when ANDRODOS_GPU is set: each window's frames go
// through an EGLSurface over its HWND (ANGLE, Direct3D 11) instead of GDI.
namespace {
std::atomic<const AndroDosGpuBridge*> gpu_bridge{nullptr};
constexpr uint32_t kLayer=0x4c415952;        // 'LAYR'
constexpr uint32_t kTransaction=0x54584e53;  // 'TXNS'
constexpr uint32_t kQueue=0x42425120;        // 'BBQ '
constexpr uint32_t kSurface=0x53524643;      // 'SRFC'
std::atomic<uint64_t> next_transaction_id{1};
std::atomic<uint64_t> applied_transactions{0};
std::atomic<jint> next_layer_id{1};
std::atomic<AndroDosCanvasBind> canvas_bind{nullptr};
JavaVM* vm=nullptr;
// Serializes commits into layer state (SurfaceFlinger's main thread).
std::mutex compositor;
JNIEnv* current_env() {
    JNIEnv* env=nullptr;
    return vm && vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)==JNI_OK ? env : nullptr;
}
void delete_global(jobject& ref){if(ref){if(auto* env=current_env())env->DeleteGlobalRef(ref);ref=nullptr;}}

// One posted buffer: 32-bit BGRA, premultiplied, stride == width. hwui: drawn
// by HWUI's RenderThread on the GPU (A5 milestone 2), else by a software Canvas.
// A6 shared frames: releases a shared frame's reference (the presenter's module).
std::atomic<void (*)(AndroDosGpuFrame*)> gpu_frame_release{nullptr};
struct Frame{jint width=0,height=0;uint64_t number=0;mutable std::vector<uint32_t> pixels;bool hwui=false;
    // A6 frame stages: when the UI thread began the frame (frame_clock.h, 0
    // unknown), and whether a paint presented it already (window thread).
    int64_t start_ns=0;mutable bool presented=false;
    // A6 shared frames: HWUI's frame as a texture shared with the presenter;
    // its pixels are read the first time a CPU reader asks (cpu_pixels).
    AndroDosGpuFrame* gpu=nullptr;mutable std::mutex read_lock;
    ~Frame(){if(gpu)if(auto release=gpu_frame_release.load())release(gpu);}};
// Frames queued by Surface.unlockCanvasAndPost (ViewRootImpl.drawSoftware) and
// by HWUI's RenderThread (GPU, AndroDosNativeWindowBridge.post).
std::atomic<uint64_t> software_frames{0},hwui_frames{0};
// Software frames by layer (the window's title, HostWindowSession), for the
// ANDRODOS_SOFTWARE_WINDOW_FRAMES lines: which windows drew in software.
std::mutex software_layers_lock;std::map<std::string,uint64_t> software_layers;
// Frames a media producer queued (a video decoder's output Surface, media
// milestone 3): neither the view hierarchy's software nor HWUI frames.
std::atomic<uint64_t> producer_frames{0};
std::atomic<bool> hardware_renderer{false};
// A5 milestone 3: render time per frame, in microseconds. Software: from
// Surface.lockCanvas to unlockCanvasAndPost (ViewRootImpl.drawSoftware's
// drawing on the UI thread); HWUI: from the RenderThread's start of the frame
// to its swap (GPU drawing, the wait for it and the readback). Kept for the
// first 20000 frames of each.
std::mutex frame_times_lock;std::vector<uint32_t> software_frame_us,hwui_frame_us;
void record_frame_time(std::vector<uint32_t>& times,int64_t us) {
    if(us<0)return;
    std::lock_guard<std::mutex> hold(frame_times_lock);
    if(times.size()<20000)times.push_back(static_cast<uint32_t>(std::min<int64_t>(us,0xFFFFFFFFll)));
}
// A6 frame stages (art/framework/GPU-HOST.md "Frame stages"): each stage's
// duration per frame, in microseconds, the same stages for both renderers
// (framework_gpu.h); the first 20000 of each, printed as ANDRODOS_FRAME_STAGES.
const char* const kStageNames[AndroDosStageCount]={"ui","sync","draw","flush","swap","readback","post","compose",
    "present_wait","present","present_readback","display","total","to_screen"};
std::mutex stage_lock;std::vector<uint32_t> stage_us[AndroDosStageCount];
void record_stage(int stage,int64_t ns) {
    if(stage<0 || stage>=AndroDosStageCount || ns<0 || ns>INT64_C(600000000000))return;
    std::lock_guard<std::mutex> hold(stage_lock);
    if(stage_us[stage].size()<20000)stage_us[stage].push_back(static_cast<uint32_t>(ns/1000));
}
// The start of the frame being posted on this thread (number_frame takes it).
thread_local int64_t posting_start_ns=0;
// A6 shared frames: the resource module's presenter (set with the GPU bridge).
const AndroDosGpuBridge* gpu_module=nullptr;
// A shared frame's pixels, read once, for a CPU reader (the window manager's
// capture and readWindow, GDI painting, a composition the presenter does not
// do). False if they cannot be read. Software frames have them already.
bool cpu_pixels(const Frame& frame,int reason) {
    if(!frame.gpu)return true;
    std::lock_guard<std::mutex> hold(frame.read_lock);
    if(!frame.pixels.empty())return true;
    if(!gpu_module || !gpu_module->frame_read || frame.width<=0 || frame.height<=0)return false;
    std::vector<uint32_t> pixels;
    try{pixels.resize(static_cast<size_t>(frame.width)*frame.height);}catch(const std::bad_alloc&){return false;}
    const int64_t started=androdos_frame::now_ns();
    if(!gpu_module->frame_read(frame.gpu,pixels.data(),frame.width,frame.height,reason)) {
        // A frame that cannot be read (the device is gone) is painted as a
        // transparent one, never left without pixels for the compositor.
        if(reason==AndroDosReadCompose)frame.pixels.assign(static_cast<size_t>(frame.width)*frame.height,0);
        return false;
    }
    // Only a read for the screen is on the present path (the stage).
    if(reason==AndroDosReadCompose)record_stage(AndroDosStageReadback,androdos_frame::now_ns()-started);
    frame.pixels=std::move(pixels);return true;
}
int64_t microseconds_since(const LARGE_INTEGER& start) {
    LARGE_INTEGER now{},frequency{};QueryPerformanceCounter(&now);QueryPerformanceFrequency(&frequency);
    return start.QuadPart && frequency.QuadPart?(now.QuadPart-start.QuadPart)*1000000/frequency.QuadPart:-1;
}
struct Crop{bool set=false;jint left=0,top=0,right=0,bottom=0;};
// SurfaceFlinger's layer_state_t flags (SurfaceControl.Transaction.setFlags).
constexpr jint kHidden=0x01,kOpaque=0x02;
// One layer (SurfaceFlinger's Layer); every Java SurfaceControl holds a handle,
// and copies share the layer, which lives until its last handle is released.
struct LayerState{jint id=0;std::string name;jint width=0,height=0,format=0,flags=0;
    std::shared_ptr<LayerState> parent;std::atomic<bool> connected{true};std::atomic<jint> transform_hint{0};
    // Committed state; guarded by compositor.
    jint state_flags=0;Crop crop;std::shared_ptr<const Frame> buffer;uint64_t frames=0;
    float frame_rate=0;jint frame_rate_compatibility=0,frame_rate_strategy=0,frame_rate_category=0,
        frame_rate_selection_strategy=0,default_frame_rate_compatibility=0;
    float current_headroom=1,desired_headroom=1;bool color_space_agnostic=false;jint blur_regions=0;
    std::atomic<HWND> window{nullptr};  // the Win32 window presenting this layer, if any
    std::atomic<HWND> host{nullptr};  // a child window's layer: the window it is composited into
    std::atomic<bool> shows_wallpaper{false};  // a window with FLAG_SHOW_WALLPAPER (HostCompositor.showWallpaper)
    // Geometry of a layer composed into its window (media milestone 3: a
    // SurfaceView's layers): position and 2x2 matrix in the parent's space,
    // z-order (relative to another layer if set), alpha, a colour layer's
    // colour, a buffer crop and the destination frame its buffer is scaled to.
    float x=0,y=0,alpha=1,matrix[4]={1,0,0,1},color[3]={0,0,0},buffer_crop[4]={0,0,0,0},corner_radius=0;jint z=0;
    std::weak_ptr<LayerState> relative;bool relative_set=false,color_set=false,destination_set=false,buffer_crop_set=false;
    jint destination[4]={0,0,0,0},buffer_transform=0,dataspace=0;
    // The size its queue asks its producer for (queue_update), and how its
    // frames follow it (guarded by compositor).
    std::atomic<uint64_t> wanted{0};androdos_fit::Follower follower;};
androdos_fit::Size wanted_size(const LayerState& layer) {
    const uint64_t size=layer.wanted.load();return {static_cast<int>(size>>32),static_cast<int>(size&0xFFFFFFFFu)};
}
int64_t milliseconds(){return androdos_frame::now_ns()/1000000;}
struct Layer{uint32_t magic=kLayer;std::shared_ptr<LayerState> state;};
// The pending change to one layer in a transaction (layer_state_t's what mask).
enum : uint32_t {kFlags=1u<<0,kCrop=1u<<1,kParent=1u<<2,kBuffer=1u<<3,kFrameRate=1u<<4,kFrameRateCategory=1u<<5,
    kFrameRateSelection=1u<<6,kDefaultFrameRate=1u<<7,kBrightness=1u<<8,kColorSpace=1u<<9,kBlur=1u<<10,kTransparent=1u<<11,
    kPosition=1u<<12,kZ=1u<<13,kAlpha=1u<<14,kMatrix=1u<<15,kColor=1u<<16,kDestination=1u<<17,kBufferCrop=1u<<18,
    kBufferTransform=1u<<19,kDataspace=1u<<20,kCorner=1u<<21,kHint=1u<<22};
struct Change{std::shared_ptr<LayerState> layer;uint32_t what=0;jint flags=0,mask=0;Crop crop;std::shared_ptr<LayerState> parent;
    std::shared_ptr<const Frame> buffer;float frame_rate=0;jint compatibility=0,strategy=0,category=0,selection=0,default_compatibility=0;
    float current_headroom=1,desired_headroom=1;bool agnostic=false;jint blur_regions=0;
    float x=0,y=0,alpha=1,matrix[4]={1,0,0,1},color[3]={0,0,0},buffer_crop[4]={0,0,0,0},corner_radius=0;jint z=0;
    std::shared_ptr<LayerState> relative;jint destination[4]={0,0,0,0},buffer_transform=0,dataspace=0;};
struct Transaction{uint32_t magic=kTransaction;uint64_t id=0;uint64_t merged=0;jlong frame_vsync_id=-1;
    std::vector<Change> changes;std::vector<jobject> committed;  // TransactionCommittedListener global refs
    std::vector<jobject> completed;  // Consumer<TransactionStats> global refs
    std::vector<jobject> released;  // setBuffer's Consumer<SyncFence> global refs
    ~Transaction(){for(auto& ref:committed)delete_global(ref);for(auto& ref:completed)delete_global(ref);for(auto& ref:released)delete_global(ref);}};
template<typename T> T* as(jlong value,uint32_t magic) {
    auto* object=reinterpret_cast<T*>(static_cast<uintptr_t>(value));
    return object && object->magic==magic ? object : nullptr;
}
template<typename T> jlong handle(T* object){return static_cast<jlong>(reinterpret_cast<uintptr_t>(object));}
void throw_new(JNIEnv* env,const char* type,const char* message) {
    auto klass=env->FindClass(type);if(klass){env->ThrowNew(klass,message);env->DeleteLocalRef(klass);}
}
void release_layer(void* value){auto* layer=static_cast<Layer*>(value);if(layer){layer->magic=0;delete layer;}}
void release_transaction(void* value){auto* transaction=static_cast<Transaction*>(value);if(transaction){transaction->magic=0;delete transaction;}}
// No jank listeners or trusted-presentation callbacks exist yet; their
// finalizers only ever see null.
void release_nothing(void*){}
jlong function(void (*free_function)(void*)){return static_cast<jlong>(reinterpret_cast<uintptr_t>(free_function));}

Change& change_for(Transaction& transaction,const std::shared_ptr<LayerState>& layer) {
    for(auto& change:transaction.changes)if(change.layer==layer)return change;
    transaction.changes.push_back(Change{});transaction.changes.back().layer=layer;return transaction.changes.back();
}
// A later change to the same layer overrides the earlier one field by field.
void merge_change(Change& into,const Change& from) {
    if(from.what&kFlags){into.flags=(into.flags&~from.mask)|(from.flags&from.mask);into.mask|=from.mask;}
    if(from.what&kCrop)into.crop=from.crop;
    if(from.what&kParent)into.parent=from.parent;
    if(from.what&kBuffer)into.buffer=from.buffer;
    if(from.what&kFrameRate){into.frame_rate=from.frame_rate;into.compatibility=from.compatibility;into.strategy=from.strategy;}
    if(from.what&kFrameRateCategory)into.category=from.category;
    if(from.what&kFrameRateSelection)into.selection=from.selection;
    if(from.what&kDefaultFrameRate)into.default_compatibility=from.default_compatibility;
    if(from.what&kBrightness){into.current_headroom=from.current_headroom;into.desired_headroom=from.desired_headroom;}
    if(from.what&kColorSpace)into.agnostic=from.agnostic;
    if(from.what&kBlur)into.blur_regions=from.blur_regions;
    if(from.what&kPosition){into.x=from.x;into.y=from.y;}
    if(from.what&kZ){into.z=from.z;into.relative=from.relative;}
    if(from.what&kAlpha)into.alpha=from.alpha;
    if(from.what&kMatrix)std::copy_n(from.matrix,4,into.matrix);
    if(from.what&kColor)std::copy_n(from.color,3,into.color);
    if(from.what&kDestination)std::copy_n(from.destination,4,into.destination);
    if(from.what&kBufferCrop)std::copy_n(from.buffer_crop,4,into.buffer_crop);
    if(from.what&kBufferTransform)into.buffer_transform=from.buffer_transform;
    if(from.what&kDataspace)into.dataspace=from.dataspace;
    if(from.what&kCorner)into.corner_radius=from.corner_radius;
    into.what|=from.what;
}
void merge_into(Transaction& target,Transaction& source) {
    for(auto& change:source.changes)merge_change(change_for(target,change.layer),change);
    source.changes.clear();
    target.committed.insert(target.committed.end(),source.committed.begin(),source.committed.end());source.committed.clear();
    target.completed.insert(target.completed.end(),source.completed.begin(),source.completed.end());source.completed.clear();
    target.released.insert(target.released.end(),source.released.begin(),source.released.end());source.released.clear();
    target.merged+=source.merged+1;source.merged=0;source.frame_vsync_id=-1;
}
void reset(Transaction& transaction) {
    transaction.changes.clear();
    for(auto& ref:transaction.committed)delete_global(ref);
    transaction.committed.clear();
    for(auto& ref:transaction.completed)delete_global(ref);
    transaction.completed.clear();
    for(auto& ref:transaction.released)delete_global(ref);
    transaction.released.clear();
    transaction.merged=0;transaction.frame_vsync_id=-1;
}
// Commit every change atomically, then tell the committed listeners (the
// Java wrappers post to the executor the app chose).
// android.hardware.SyncFence over a compositor fence: reference counted,
// signaled once with its signal time (CLOCK_MONOTONIC, System.nanoTime).
constexpr uint32_t kFence=0x464e4345;  // 'FNCE'
constexpr jlong kSignalTimePending=INT64_MAX;
struct Fence{uint32_t magic=kFence;std::atomic<int> references{1};HANDLE event=nullptr;std::atomic<jlong> signal_time{kSignalTimePending};
    ~Fence(){if(event)CloseHandle(event);}};
Fence* fence(jlong value){return as<Fence>(value,kFence);}
void release_fence(void* value) {
    auto* f=static_cast<Fence*>(value);
    if(f && f->magic==kFence && f->references.fetch_sub(1)==1){f->magic=0;delete f;}
}
Fence* signaled_fence(jlong time) {
    auto* f=new(std::nothrow) Fence;if(!f)return nullptr;
    f->event=CreateEventW(nullptr,TRUE,TRUE,nullptr);if(!f->event){delete f;return nullptr;}
    f->signal_time=time;return f;
}
jclass stats_class=nullptr;jmethodID stats_ctor=nullptr;jclass system_class=nullptr;jmethodID nano_time=nullptr;
constexpr UINT kFrameMessage=WM_APP+1;
// The window a layer is composed into (compositor held): its own, its
// host's, or its nearest ancestor's, through parents and relative z-order.
HWND composing_window(const LayerState& start) {
    const LayerState* layer=&start;
    for(int depth=0;layer && depth<64;++depth) {
        if(HWND w=layer->window.load())return w;
        if(HWND h=layer->host.load())return h;
        layer=layer->parent.get();
    }
    return nullptr;
}
void commit(JNIEnv* env,Transaction& transaction) {
    std::vector<HWND> repaint;
    {
        std::lock_guard<std::mutex> hold(compositor);
        for(auto& change:transaction.changes) {
            auto& layer=*change.layer;
            // Media milestone 3: geometry of layers composed into a window.
            if(change.what&kPosition){layer.x=change.x;layer.y=change.y;}
            if(change.what&kZ){layer.z=change.z;layer.relative=change.relative;layer.relative_set=change.relative!=nullptr;}
            if(change.what&kAlpha)layer.alpha=change.alpha;
            if(change.what&kMatrix)std::copy_n(change.matrix,4,layer.matrix);
            if(change.what&kColor){std::copy_n(change.color,3,layer.color);layer.color_set=true;}
            if(change.what&kDestination){std::copy_n(change.destination,4,layer.destination);layer.destination_set=change.destination[2]>change.destination[0] && change.destination[3]>change.destination[1];}
            if(change.what&kBufferCrop){std::copy_n(change.buffer_crop,4,layer.buffer_crop);layer.buffer_crop_set=change.buffer_crop[2]>change.buffer_crop[0] && change.buffer_crop[3]>change.buffer_crop[1];}
            if(change.what&kBufferTransform)layer.buffer_transform=change.buffer_transform;
            if(change.what&kDataspace)layer.dataspace=change.dataspace;
            if(change.what&kCorner)layer.corner_radius=change.corner_radius;
            if(change.what&(kPosition|kZ|kAlpha|kMatrix|kColor|kDestination|kBufferCrop|kParent|kCrop|kFlags|kBuffer))
                if(!layer.window.load() && !layer.host.load())if(HWND w=composing_window(layer))repaint.push_back(w);
            if(change.what&kFlags){layer.state_flags=(layer.state_flags&~change.mask)|(change.flags&change.mask);if(HWND w=layer.window.load())repaint.push_back(w);if(HWND h=layer.host.load())repaint.push_back(h);}
            if(change.what&kCrop)layer.crop=change.crop;
            if(change.what&kParent)layer.parent=change.parent;
            if(change.what&kBuffer){layer.buffer=change.buffer;++layer.frames;
                if(layer.buffer)layer.follower.frame({layer.buffer->width,layer.buffer->height},wanted_size(layer),milliseconds());
                if(HWND w=layer.window.load())repaint.push_back(w);if(HWND h=layer.host.load())repaint.push_back(h);}
            if(change.what&kFrameRate){layer.frame_rate=change.frame_rate;layer.frame_rate_compatibility=change.compatibility;layer.frame_rate_strategy=change.strategy;}
            if(change.what&kFrameRateCategory)layer.frame_rate_category=change.category;
            if(change.what&kFrameRateSelection)layer.frame_rate_selection_strategy=change.selection;
            if(change.what&kDefaultFrameRate)layer.default_frame_rate_compatibility=change.default_compatibility;
            if(change.what&kBrightness){layer.current_headroom=change.current_headroom;layer.desired_headroom=change.desired_headroom;}
            if(change.what&kColorSpace)layer.color_space_agnostic=change.agnostic;
            if(change.what&kBlur)layer.blur_regions=change.blur_regions;
        }
        transaction.changes.clear();
    }
    // The window thread shows the window on its first frame and repaints.
    for(HWND window:repaint)PostMessageW(window,kFrameMessage,0,0);
    applied_transactions.fetch_add(1);transaction.merged=0;transaction.frame_vsync_id=-1;
    // The compositor latches and presents a transaction when it commits (the
    // window repaint is the scan-out), so completed listeners get the commit
    // time as latch time and an already signaled present fence.
    auto completed=std::move(transaction.completed);transaction.completed.clear();
    if(!completed.empty()) {
        const jlong now=env->CallStaticLongMethod(system_class,nano_time);
        for(auto& listener:completed) {
            if(!env->ExceptionCheck()) {
                auto* present=signaled_fence(now);
                auto stats=present?env->NewObject(stats_class,stats_ctor,now,handle(present)):nullptr;
                if(present && !stats)release_fence(present);
                auto type=stats?env->GetObjectClass(listener):nullptr;
                auto accept=type?env->GetMethodID(type,"accept","(Ljava/lang/Object;)V"):nullptr;
                if(accept)env->CallVoidMethod(listener,accept,stats);
                if(type)env->DeleteLocalRef(type);
                if(stats)env->DeleteLocalRef(stats);
            }
            env->DeleteGlobalRef(listener);
        }
    }
    auto listeners=std::move(transaction.committed);transaction.committed.clear();
    for(auto& listener:listeners) {
        if(!env->ExceptionCheck()) {
            auto type=env->GetObjectClass(listener);
            auto method=type?env->GetMethodID(type,"onTransactionCommitted","()V"):nullptr;
            if(method)env->CallVoidMethod(listener,method);
            if(type)env->DeleteLocalRef(type);
        }
        env->DeleteGlobalRef(listener);
    }
}

// setBuffer's release callbacks: the layer has its own copy of the pixels, so
// the buffer is free as soon as its transaction is applied (an empty fence).
void release_buffers(JNIEnv* env,Transaction& transaction) {
    auto listeners=std::move(transaction.released);transaction.released.clear();
    for(auto& listener:listeners) {
        auto fence_type=env->ExceptionCheck()?nullptr:env->FindClass("android/hardware/SyncFence");
        auto empty=fence_type?env->GetStaticMethodID(fence_type,"createEmpty","()Landroid/hardware/SyncFence;"):nullptr;
        auto object=empty?env->CallStaticObjectMethod(fence_type,empty):nullptr;
        auto type=object?env->GetObjectClass(listener):nullptr;
        auto accept=type?env->GetMethodID(type,"accept","(Ljava/lang/Object;)V"):nullptr;
        if(accept)env->CallVoidMethod(listener,accept,object);
        if(type)env->DeleteLocalRef(type);
        if(object)env->DeleteLocalRef(object);
        if(fence_type)env->DeleteLocalRef(fence_type);
        env->DeleteGlobalRef(listener);
    }
}

// Every layer made in this process, for the window paint to find the layers
// composed into a window (compositor held); expired entries are dropped.
std::vector<std::weak_ptr<LayerState>> layer_registry;
jlong layer_create(JNIEnv* env,jclass,jobject,jstring name,jint width,jint height,jint format,jint flags,jlong parent,jobject) {
    auto* parent_layer=parent?as<Layer>(parent,kLayer):nullptr;
    if(parent && !parent_layer){throw_new(env,"java/lang/IllegalArgumentException","Unknown parent SurfaceControl");return 0;}
    auto* layer=new(std::nothrow) Layer;
    if(layer)layer->state=std::make_shared<LayerState>();
    if(!layer || !layer->state){delete layer;throw_new(env,"android/view/Surface$OutOfResourcesException","Couldn't allocate SurfaceControl native object");return 0;}
    auto& state=*layer->state;state.id=next_layer_id.fetch_add(1);
    if(name){const char* text=env->GetStringUTFChars(name,nullptr);if(text){state.name=text;env->ReleaseStringUTFChars(name,text);}}
    state.width=width;state.height=height;state.format=format;state.flags=flags;
    // eHidden (0x4) at creation: the layer starts hidden until shown.
    if(flags&0x4)state.state_flags=kHidden;
    if(parent_layer)state.parent=parent_layer->state;
    {
        std::lock_guard<std::mutex> hold(compositor);
        layer_registry.erase(std::remove_if(layer_registry.begin(),layer_registry.end(),[](const std::weak_ptr<LayerState>& l){return l.expired();}),layer_registry.end());
        layer_registry.push_back(layer->state);
    }
    return handle(layer);
}
jlong layer_copy(JNIEnv* env,jclass,jlong value) {
    auto* layer=as<Layer>(value,kLayer);
    if(!layer){throw_new(env,"java/lang/IllegalArgumentException","Unknown SurfaceControl");return 0;}
    auto* copy=new(std::nothrow) Layer{kLayer,layer->state};
    if(!copy){throw_new(env,"java/lang/OutOfMemoryError","SurfaceControl");return 0;}
    return handle(copy);
}
// The layer handle (the IBinder SurfaceFlinger gives a layer) identifies the
// shared layer, so copies of one SurfaceControl have the same handle.
jlong layer_handle(JNIEnv*,jclass,jlong value){auto* layer=as<Layer>(value,kLayer);return layer?handle(layer->state.get()):0;}
jint layer_id(JNIEnv*,jclass,jlong value){auto* layer=as<Layer>(value,kLayer);return layer?layer->state->id:-1;}
jlong layer_finalizer(JNIEnv*,jclass){return function(&release_layer);}
void layer_disconnect(JNIEnv*,jclass,jlong value){if(auto* layer=as<Layer>(value,kLayer))layer->state->connected=false;}
jlong transaction_create(JNIEnv* env,jclass) {
    auto* transaction=new(std::nothrow) Transaction;
    if(!transaction){throw_new(env,"java/lang/OutOfMemoryError","SurfaceControl.Transaction");return 0;}
    transaction->id=next_transaction_id.fetch_add(1);
    return handle(transaction);
}
jlong transaction_finalizer(JNIEnv*,jclass){return function(&release_transaction);}
Transaction* transaction_or_throw(JNIEnv* env,jlong value) {
    auto* transaction=as<Transaction>(value,kTransaction);
    if(!transaction)throw_new(env,"java/lang/IllegalArgumentException","Unknown SurfaceControl.Transaction");
    return transaction;
}
// A null layer is ignored by the original setters (layer_state_t is not created).
Layer* layer_or_null(JNIEnv* env,jlong value) {
    if(!value)return nullptr;
    auto* layer=as<Layer>(value,kLayer);
    if(!layer)throw_new(env,"java/lang/IllegalArgumentException","Unknown SurfaceControl");
    return layer;
}
void transaction_apply(JNIEnv* env,jclass,jlong value,jboolean,jboolean) {
    auto* transaction=transaction_or_throw(env,value);if(!transaction)return;
    commit(env,*transaction);release_buffers(env,*transaction);
}
void transaction_merge(JNIEnv* env,jclass,jlong into,jlong from) {
    auto* target=transaction_or_throw(env,into);if(!target)return;
    auto* source=transaction_or_throw(env,from);if(!source)return;
    if(target!=source)merge_into(*target,*source);
}
void transaction_clear(JNIEnv* env,jclass,jlong value) {
    auto* transaction=transaction_or_throw(env,value);if(!transaction)return;
    reset(*transaction);
}
jlong transaction_id(JNIEnv* env,jclass,jlong value) {
    auto* transaction=transaction_or_throw(env,value);return transaction?static_cast<jlong>(transaction->id):0;
}
void transaction_frame_vsync(JNIEnv* env,jclass,jlong value,jlong vsync_id) {
    auto* transaction=transaction_or_throw(env,value);if(transaction)transaction->frame_vsync_id=vsync_id;
}
// Layer property setters: record the change in the transaction.
template<typename F> void set_property(JNIEnv* env,jlong transaction_value,jlong layer_value,uint32_t what,F&& fill) {
    auto* transaction=transaction_or_throw(env,transaction_value);if(!transaction)return;
    auto* layer=layer_or_null(env,layer_value);if(!layer)return;
    auto& change=change_for(*transaction,layer->state);change.what|=what;fill(change);
}
void set_flags(JNIEnv* env,jclass,jlong t,jlong l,jint flags,jint mask) {
    set_property(env,t,l,kFlags,[&](Change& c){c.flags=(c.flags&~mask)|(flags&mask);c.mask|=mask;});
}
void set_window_crop(JNIEnv* env,jclass,jlong t,jlong l,jint left,jint top,jint right,jint bottom) {
    set_property(env,t,l,kCrop,[&](Change& c){c.crop=Crop{true,left,top,right,bottom};});
}
void set_reparent(JNIEnv* env,jclass,jlong t,jlong l,jlong parent) {
    Layer* parent_layer=nullptr;
    if(parent){parent_layer=as<Layer>(parent,kLayer);if(!parent_layer){throw_new(env,"java/lang/IllegalArgumentException","Unknown parent SurfaceControl");return;}}
    set_property(env,t,l,kParent,[&](Change& c){c.parent=parent_layer?parent_layer->state:nullptr;});
}
// The opaque-region hint only lets SurfaceFlinger skip composition work; the
// software compositor composes every visible pixel, so the region is not kept.
void set_transparent_region(JNIEnv* env,jclass,jlong t,jlong l,jobject) {
    set_property(env,t,l,kTransparent,[](Change&){});
}
void set_frame_rate(JNIEnv* env,jclass,jlong t,jlong l,jfloat rate,jint compatibility,jint strategy) {
    set_property(env,t,l,kFrameRate,[&](Change& c){c.frame_rate=rate;c.compatibility=compatibility;c.strategy=strategy;});
}
void set_frame_rate_category(JNIEnv* env,jclass,jlong t,jlong l,jint category,jboolean) {
    set_property(env,t,l,kFrameRateCategory,[&](Change& c){c.category=category;});
}
void set_frame_rate_selection_strategy(JNIEnv* env,jclass,jlong t,jlong l,jint strategy) {
    set_property(env,t,l,kFrameRateSelection,[&](Change& c){c.selection=strategy;});
}
void set_default_frame_rate_compatibility(JNIEnv* env,jclass,jlong t,jlong l,jint compatibility) {
    set_property(env,t,l,kDefaultFrameRate,[&](Change& c){c.default_compatibility=compatibility;});
}
void set_extended_range_brightness(JNIEnv* env,jclass,jlong t,jlong l,jfloat current,jfloat desired) {
    set_property(env,t,l,kBrightness,[&](Change& c){c.current_headroom=current;c.desired_headroom=desired;});
}
void set_color_space_agnostic(JNIEnv* env,jclass,jlong t,jlong l,jboolean agnostic) {
    set_property(env,t,l,kColorSpace,[&](Change& c){c.agnostic=agnostic==JNI_TRUE;});
}
void set_blur_regions(JNIEnv* env,jclass,jlong t,jlong l,jobjectArray regions,jint count) {
    if(count<0 || (regions && count>env->GetArrayLength(regions))){throw_new(env,"java/lang/IllegalArgumentException","Blur region count");return;}
    set_property(env,t,l,kBlur,[&](Change& c){c.blur_regions=count;});
}
// Media milestone 3: the geometry SurfaceView gives its layers (position,
// matrix, z-order relative to the window, alpha, colour, crop, destination
// frame), composed by the window paint (paint_layer). The other properties a
// SurfaceView or a window sets (corner radii, stretch and edge effects, HDR
// headroom, dataspace, trusted overlay, input drop mode, priorities,
// metadata, shadows, blur, damage, transform hints, caching and dimming
// hints) are recorded as taken and not drawn: this compositor composes in
// sRGB without effects.
void set_position(JNIEnv* env,jclass,jlong t,jlong l,jfloat x,jfloat y){set_property(env,t,l,kPosition,[&](Change& c){c.x=x;c.y=y;});}
void set_layer(JNIEnv* env,jclass,jlong t,jlong l,jint z){set_property(env,t,l,kZ,[&](Change& c){c.z=z;c.relative=nullptr;});}
void set_relative_layer(JNIEnv* env,jclass,jlong t,jlong l,jlong relative,jint z) {
    auto* relative_layer=relative?as<Layer>(relative,kLayer):nullptr;
    if(relative && !relative_layer){throw_new(env,"java/lang/IllegalArgumentException","Unknown relative SurfaceControl");return;}
    set_property(env,t,l,kZ,[&](Change& c){c.z=z;c.relative=relative_layer?relative_layer->state:nullptr;});
}
void set_alpha(JNIEnv* env,jclass,jlong t,jlong l,jfloat alpha){set_property(env,t,l,kAlpha,[&](Change& c){c.alpha=std::clamp(alpha,0.0f,1.0f);});}
void set_matrix(JNIEnv* env,jclass,jlong t,jlong l,jfloat dsdx,jfloat dtdx,jfloat dtdy,jfloat dsdy) {
    set_property(env,t,l,kMatrix,[&](Change& c){c.matrix[0]=dsdx;c.matrix[1]=dtdx;c.matrix[2]=dtdy;c.matrix[3]=dsdy;});
}
void set_scale(JNIEnv* env,jclass,jlong t,jlong l,jfloat x,jfloat y) {
    set_property(env,t,l,kMatrix,[&](Change& c){c.matrix[0]=x;c.matrix[1]=0;c.matrix[2]=0;c.matrix[3]=y;});
}
void set_color(JNIEnv* env,jclass,jlong t,jlong l,jfloatArray color) {
    if(!color || env->GetArrayLength(color)<3){throw_new(env,"java/lang/IllegalArgumentException","Color");return;}
    jfloat rgb[3]{};env->GetFloatArrayRegion(color,0,3,rgb);
    set_property(env,t,l,kColor,[&](Change& c){std::copy_n(rgb,3,c.color);});
}
void set_crop(JNIEnv* env,jclass,jlong t,jlong l,jfloat left,jfloat top,jfloat right,jfloat bottom) {
    set_property(env,t,l,kBufferCrop,[&](Change& c){c.buffer_crop[0]=left;c.buffer_crop[1]=top;c.buffer_crop[2]=right;c.buffer_crop[3]=bottom;});
}
void set_destination_frame(JNIEnv* env,jclass,jlong t,jlong l,jint left,jint top,jint right,jint bottom) {
    set_property(env,t,l,kDestination,[&](Change& c){c.destination[0]=left;c.destination[1]=top;c.destination[2]=right;c.destination[3]=bottom;});
}
void set_buffer_transform(JNIEnv* env,jclass,jlong t,jlong l,jint transform){set_property(env,t,l,kBufferTransform,[&](Change& c){c.buffer_transform=transform;});}
void set_dataspace(JNIEnv* env,jclass,jlong t,jlong l,jint dataspace){set_property(env,t,l,kDataspace,[&](Change& c){c.dataspace=dataspace;});}
void set_corner_radius(JNIEnv* env,jclass,jlong t,jlong l,jfloat radius){set_property(env,t,l,kCorner,[&](Change& c){c.corner_radius=radius;});}
void set_hint_float(JNIEnv* env,jclass,jlong t,jlong l,jfloat){set_property(env,t,l,kHint,[](Change&){});}
void set_hint_int(JNIEnv* env,jclass,jlong t,jlong l,jint){set_property(env,t,l,kHint,[](Change&){});}
void set_hint_bool(JNIEnv* env,jclass,jlong t,jlong l,jboolean){set_property(env,t,l,kHint,[](Change&){});}
void set_hint_object(JNIEnv* env,jclass,jlong t,jlong l,jobject){set_property(env,t,l,kHint,[](Change&){});}
void set_hint_metadata(JNIEnv* env,jclass,jlong t,jlong l,jint,jobject){set_property(env,t,l,kHint,[](Change&){});}
void set_hint_edges(JNIEnv* env,jclass,jlong t,jlong l,jboolean,jboolean,jboolean,jboolean){set_property(env,t,l,kHint,[](Change&){});}
void set_stretch_effect(JNIEnv* env,jclass,jlong t,jlong l,jfloat,jfloat,jfloat,jfloat,jfloat,jfloat,jfloat,jfloat,jfloat,jfloat) {
    set_property(env,t,l,kHint,[](Change&){});
}
void set_luts(JNIEnv* env,jclass,jlong t,jlong l,jfloatArray,jintArray,jintArray,jintArray,jintArray){set_property(env,t,l,kHint,[](Change&){});}
jfieldID rect_left=nullptr,rect_top=nullptr,rect_right=nullptr,rect_bottom=nullptr;
// setGeometry(source crop, destination frame, rotation), as the three setters.
bool read_rect(JNIEnv* env,jobject rect,jint (&out)[4]) {
    if(!rect)return false;
    out[0]=env->GetIntField(rect,rect_left);out[1]=env->GetIntField(rect,rect_top);out[2]=env->GetIntField(rect,rect_right);out[3]=env->GetIntField(rect,rect_bottom);
    return true;
}
void set_geometry(JNIEnv* env,jclass,jlong t,jlong l,jobject source,jobject destination,jlong rotation) {
    static constexpr jint transforms[4]={0,4,3,7};  // Surface.ROTATION_* as a buffer transform (ANATIVEWINDOW_TRANSFORM_ROTATE_*)
    jint from[4]{},to[4]{};const bool crop=read_rect(env,source,from),frame=read_rect(env,destination,to);
    set_property(env,t,l,kBufferCrop|kDestination|kBufferTransform,[&](Change& c) {
        for(int i=0;i<4;++i){c.buffer_crop[i]=crop?static_cast<float>(from[i]):0;c.destination[i]=frame?to[i]:0;}
        c.buffer_transform=transforms[rotation&3];
    });
}
// setBuffer: a hardware buffer is memory here (ndk_buffer.cpp), copied into the
// frame. A null buffer, or one of a format with no colours, shows nothing.
std::shared_ptr<Frame> buffer_frame(JNIEnv* env,jobject object) {
    const auto* buffers=AndroDosBufferBridgeGet();auto* buffer=buffers->from_java(env,object);if(!buffer)return nullptr;
    AndroDosBufferView v;buffers->view(buffer,&v);std::shared_ptr<Frame> frame;
    if((v.format==1 || v.format==2) && v.layers==1 && v.width<=16384 && v.height<=16384)try {  // RGBA_8888, RGBX_8888
        frame=std::make_shared<Frame>();
        frame->pixels.resize(static_cast<size_t>(v.width)*v.height);
        frame->width=static_cast<jint>(v.width);frame->height=static_cast<jint>(v.height);
        const auto* row=v.plane[0].data;auto* to=frame->pixels.data();const uint32_t opaque=v.format==2?0xFF000000u:0;
        for(uint32_t y=0;y<v.height;++y,row+=v.plane[0].row) {
            const auto* from=reinterpret_cast<const uint32_t*>(row);
            for(uint32_t x=0;x<v.width;++x)*to++=(from[x]&0xFF00FF00u)|((from[x]&0xFF)<<16)|((from[x]>>16)&0xFF)|opaque;
        }
    } catch(const std::bad_alloc&){frame=nullptr;}
    buffers->release(buffer);return frame;
}
void set_buffer(JNIEnv* env,jclass,jlong t,jlong l,jobject buffer,jlong,jobject released) {
    auto frame=buffer?buffer_frame(env,buffer):nullptr;if(env->ExceptionCheck())return;
    set_property(env,t,l,kBuffer,[&](Change& c){c.buffer=frame;});
    if(!released || env->ExceptionCheck())return;
    auto ref=env->NewGlobalRef(released);if(!ref){throw_new(env,"java/lang/OutOfMemoryError","listener");return;}
    as<Transaction>(t,kTransaction)->released.push_back(ref);
}
void unset_buffer(JNIEnv* env,jclass,jlong t,jlong l) {
    auto* transaction=transaction_or_throw(env,t);if(!transaction)return;
    auto* layer=layer_or_null(env,l);if(!layer)return;
    auto& change=change_for(*transaction,layer->state);change.what&=~kBuffer;change.buffer=nullptr;
}
// Transaction.setBufferSize and SurfaceControl.resize, applied with the transaction.
void layer_buffer_size(JNIEnv*,jclass,jlong value,jint width,jint height) {
    if(auto* layer=as<Layer>(value,kLayer)){std::lock_guard<std::mutex> hold(compositor);layer->state->width=width;layer->state->height=height;}
}
// Trusted presentation and jank reports are accepted; this compositor makes
// none, so their callbacks are never called. The tokens are only not null.
jlong listener_token(JNIEnv*,jclass,jobject){return 1;}
jlong jank_token(JNIEnv*,jclass,jlong,jobject){return 1;}
void listener_ignore(JNIEnv*,jclass,jlong){}
void jank_remove(JNIEnv*,jclass,jlong,jlong){}
void presentation_set(JNIEnv* env,jclass,jlong t,jlong l,jlong,jobject){set_property(env,t,l,kHint,[](Change&){});}
void presentation_clear(JNIEnv* env,jclass,jlong t,jlong l){set_property(env,t,l,kHint,[](Change&){});}
void transaction_hint(JNIEnv* env,jclass,jlong t){transaction_or_throw(env,t);}
void transaction_present_time(JNIEnv* env,jclass,jlong t,jlong){transaction_or_throw(env,t);}
// Transactions from this process carry no privileged state to strip.
void transaction_sanitize(JNIEnv* env,jclass,jlong t,jint,jint){transaction_or_throw(env,t);}
void transaction_debug_call_points(JNIEnv* env,jclass,jlong t){transaction_or_throw(env,t);}
void add_committed_listener(JNIEnv* env,jclass,jlong t,jobject listener) {
    auto* transaction=transaction_or_throw(env,t);if(!transaction)return;
    if(!listener){throw_new(env,"java/lang/NullPointerException","listener");return;}
    auto ref=env->NewGlobalRef(listener);if(!ref){throw_new(env,"java/lang/OutOfMemoryError","listener");return;}
    transaction->committed.push_back(ref);
}
void add_completed_listener(JNIEnv* env,jclass,jlong t,jobject listener) {
    auto* transaction=transaction_or_throw(env,t);if(!transaction)return;
    if(!listener){throw_new(env,"java/lang/NullPointerException","listener");return;}
    auto ref=env->NewGlobalRef(listener);if(!ref){throw_new(env,"java/lang/OutOfMemoryError","listener");return;}
    transaction->completed.push_back(ref);
}
// SyncFence natives. Fences from file descriptors do not exist in this
// process (nCreate gives an invalid fence); compositor fences have no fd.
jlong fence_create(JNIEnv*,jclass,jint){return 0;}
jlong fence_destructor(JNIEnv*,jclass){return function(&release_fence);}
jint fence_fd(JNIEnv*,jclass,jlong){return -1;}
jlong fence_signal_time(JNIEnv*,jclass,jlong value){auto* f=fence(value);return f?f->signal_time.load():-1;}
void fence_inc_ref(JNIEnv*,jclass,jlong value){if(auto* f=fence(value))f->references.fetch_add(1);}
jboolean fence_valid(JNIEnv*,jclass,jlong value){return fence(value)?JNI_TRUE:JNI_FALSE;}
jboolean fence_wait(JNIEnv*,jclass,jlong value,jlong timeout_nanos) {
    auto* f=fence(value);if(!f)return JNI_FALSE;
    const DWORD wait=timeout_nanos<0?INFINITE:static_cast<DWORD>(std::min<jlong>(timeout_nanos/1000000,0xfffffffe));
    return WaitForSingleObject(f->event,wait)==WAIT_OBJECT_0?JNI_TRUE:JNI_FALSE;
}
JNINativeMethod fence_methods[]={
    MAKE_JNI_NATIVE_METHOD("nCreate","(I)J",fence_create),
    MAKE_JNI_NATIVE_METHOD("nGetDestructor","()J",fence_destructor),
    MAKE_JNI_NATIVE_METHOD("nGetFd","(J)I",fence_fd),
    MAKE_JNI_NATIVE_METHOD("nGetSignalTime","(J)J",fence_signal_time),
    MAKE_JNI_NATIVE_METHOD("nIncRef","(J)V",fence_inc_ref),
    MAKE_JNI_NATIVE_METHOD("nIsValid","(J)Z",fence_valid),
    MAKE_JNI_NATIVE_METHOD("nWait","(JJ)Z",fence_wait)
};
// The buffer transform hint for the layer's producer (rotation). A null layer
// (a window without a surface yet) is ignored, as in the original JNI.
void layer_set_transform_hint(JNIEnv*,jclass,jlong value,jint hint){if(auto* layer=as<Layer>(value,kLayer))layer->state->transform_hint=hint;}
jint layer_get_transform_hint(JNIEnv*,jclass,jlong value){auto* layer=as<Layer>(value,kLayer);return layer?layer->state->transform_hint.load():0;}
// A SurfaceControl, Surface or Transaction in a Parcel is a reference to it
// (framework_parcel.h).
using androdos_parcel::parceled;
void layer_write(JNIEnv* env,jclass,jlong value,jobject parcel) {
    auto* layer=as<Layer>(value,kLayer);parceled<LayerState>().write(env,parcel,layer?layer->state:nullptr);
}
jlong layer_read(JNIEnv* env,jclass,jobject parcel) {
    auto state=parceled<LayerState>().read(env,parcel);if(!state)return 0;
    return handle(new(std::nothrow) Layer{kLayer,std::move(state)});
}
void transaction_write(JNIEnv* env,jclass,jlong value,jobject parcel) {
    auto* transaction=as<Transaction>(value,kTransaction);std::shared_ptr<Transaction> copy;
    if(transaction) {  // its changes; the listeners stay with the writer
        copy=std::make_shared<Transaction>();copy->id=transaction->id;copy->changes=transaction->changes;
    }
    parceled<Transaction>().write(env,parcel,std::move(copy));
}
jlong transaction_read(JNIEnv* env,jclass,jobject parcel) {
    auto stored=parceled<Transaction>().read(env,parcel);if(env->ExceptionCheck())return 0;
    const jlong value=transaction_create(env,nullptr);auto* transaction=as<Transaction>(value,kTransaction);
    if(transaction && stored)transaction->changes=stored->changes;
    return value;
}
jlong jank_finalizer(JNIEnv*,jclass){return function(&release_nothing);}
jlong presentation_finalizer(JNIEnv*,jclass){return function(&release_nothing);}
// A SurfaceSession (Magnifier's) is the connection to the one compositor of this process.
jlong session_create(JNIEnv*,jclass){return 1;}
void session_destroy(JNIEnv*,jclass,jlong){}
JNINativeMethod session_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeCreate","()J",session_create),
    MAKE_JNI_NATIVE_METHOD("nativeDestroy","(J)V",session_destroy)
};
JNINativeMethod surface_control_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeCreate","(Landroid/view/SurfaceSession;Ljava/lang/String;IIIIJLandroid/os/Parcel;)J",layer_create),
    MAKE_JNI_NATIVE_METHOD("nativeGetNativeSurfaceControlFinalizer","()J",layer_finalizer),
    MAKE_JNI_NATIVE_METHOD("nativeDisconnect","(J)V",layer_disconnect),
    MAKE_JNI_NATIVE_METHOD("nativeCreateTransaction","()J",transaction_create),
    MAKE_JNI_NATIVE_METHOD("nativeGetNativeTransactionFinalizer","()J",transaction_finalizer),
    MAKE_JNI_NATIVE_METHOD("nativeApplyTransaction","(JZZ)V",transaction_apply),
    MAKE_JNI_NATIVE_METHOD("nativeMergeTransaction","(JJ)V",transaction_merge),
    MAKE_JNI_NATIVE_METHOD("nativeClearTransaction","(J)V",transaction_clear),
    MAKE_JNI_NATIVE_METHOD("nativeGetTransactionId","(J)J",transaction_id),
    MAKE_JNI_NATIVE_METHOD("nativeSetFrameTimelineVsync","(JJ)V",transaction_frame_vsync),
    MAKE_JNI_NATIVE_METHOD("nativeGetJankDataListenerWrapperFinalizer","()J",jank_finalizer),
    MAKE_JNI_NATIVE_METHOD("getNativeTrustedPresentationCallbackFinalizer","()J",presentation_finalizer),
    MAKE_JNI_NATIVE_METHOD("nativeSetTransformHint","(JI)V",layer_set_transform_hint),
    MAKE_JNI_NATIVE_METHOD("nativeGetTransformHint","(J)I",layer_get_transform_hint),
    MAKE_JNI_NATIVE_METHOD("nativeCopyFromSurfaceControl","(J)J",layer_copy),
    MAKE_JNI_NATIVE_METHOD("nativeGetHandle","(J)J",layer_handle),
    MAKE_JNI_NATIVE_METHOD("nativeGetLayerId","(J)I",layer_id),
    MAKE_JNI_NATIVE_METHOD("nativeSetFlags","(JJII)V",set_flags),
    MAKE_JNI_NATIVE_METHOD("nativeSetWindowCrop","(JJIIII)V",set_window_crop),
    MAKE_JNI_NATIVE_METHOD("nativeReparent","(JJJ)V",set_reparent),
    MAKE_JNI_NATIVE_METHOD("nativeSetTransparentRegionHint","(JJLandroid/graphics/Region;)V",set_transparent_region),
    MAKE_JNI_NATIVE_METHOD("nativeSetFrameRate","(JJFII)V",set_frame_rate),
    MAKE_JNI_NATIVE_METHOD("nativeSetFrameRateCategory","(JJIZ)V",set_frame_rate_category),
    MAKE_JNI_NATIVE_METHOD("nativeSetFrameRateSelectionStrategy","(JJI)V",set_frame_rate_selection_strategy),
    MAKE_JNI_NATIVE_METHOD("nativeSetDefaultFrameRateCompatibility","(JJI)V",set_default_frame_rate_compatibility),
    MAKE_JNI_NATIVE_METHOD("nativeSetExtendedRangeBrightness","(JJFF)V",set_extended_range_brightness),
    MAKE_JNI_NATIVE_METHOD("nativeSetColorSpaceAgnostic","(JJZ)V",set_color_space_agnostic),
    MAKE_JNI_NATIVE_METHOD("nativeSetBlurRegions","(JJ[[FI)V",set_blur_regions),
    MAKE_JNI_NATIVE_METHOD("nativeSanitize","(JII)V",transaction_sanitize),
    MAKE_JNI_NATIVE_METHOD("nativeEnableDebugLogCallPoints","(J)V",transaction_debug_call_points),
    MAKE_JNI_NATIVE_METHOD("nativeAddTransactionCommittedListener","(JLandroid/view/SurfaceControl$TransactionCommittedListener;)V",add_committed_listener),
    MAKE_JNI_NATIVE_METHOD("nativeAddTransactionCompletedListener","(JLjava/util/function/Consumer;)V",add_completed_listener),
    // Media milestone 3: SurfaceView's layers.
    MAKE_JNI_NATIVE_METHOD("nativeWriteToParcel","(JLandroid/os/Parcel;)V",layer_write),
    MAKE_JNI_NATIVE_METHOD("nativeReadFromParcel","(Landroid/os/Parcel;)J",layer_read),
    MAKE_JNI_NATIVE_METHOD("nativeWriteTransactionToParcel","(JLandroid/os/Parcel;)V",transaction_write),
    MAKE_JNI_NATIVE_METHOD("nativeReadTransactionFromParcel","(Landroid/os/Parcel;)J",transaction_read),
    MAKE_JNI_NATIVE_METHOD("nativeUpdateDefaultBufferSize","(JII)V",layer_buffer_size),
    MAKE_JNI_NATIVE_METHOD("nativeSetGeometry","(JJLandroid/graphics/Rect;Landroid/graphics/Rect;J)V",set_geometry),
    MAKE_JNI_NATIVE_METHOD("nativeSetBuffer","(JJLandroid/hardware/HardwareBuffer;JLjava/util/function/Consumer;)V",set_buffer),
    MAKE_JNI_NATIVE_METHOD("nativeUnsetBuffer","(JJ)V",unset_buffer),
    MAKE_JNI_NATIVE_METHOD("nativeSetLuts","(JJ[F[I[I[I[I)V",set_luts),
    MAKE_JNI_NATIVE_METHOD("nativeCreateTpc","(Landroid/view/SurfaceControl$TrustedPresentationCallback;)J",listener_token),
    MAKE_JNI_NATIVE_METHOD("nativeSetTrustedPresentationCallback","(JJJLandroid/view/SurfaceControl$TrustedPresentationThresholds;)V",presentation_set),
    MAKE_JNI_NATIVE_METHOD("nativeClearTrustedPresentationCallback","(JJ)V",presentation_clear),
    MAKE_JNI_NATIVE_METHOD("nativeCreateJankDataListenerWrapper","(JLandroid/view/SurfaceControl$OnJankDataListener;)J",jank_token),
    MAKE_JNI_NATIVE_METHOD("nativeAddJankDataListener","(J)V",listener_ignore),
    MAKE_JNI_NATIVE_METHOD("nativeFlushJankData","(J)V",listener_ignore),
    MAKE_JNI_NATIVE_METHOD("nativeRemoveJankDataListener","(JJ)V",jank_remove),
    MAKE_JNI_NATIVE_METHOD("nativeSurfaceFlushJankData","(J)V",listener_ignore),
    MAKE_JNI_NATIVE_METHOD("nativeSetPosition","(JJFF)V",set_position),
    MAKE_JNI_NATIVE_METHOD("nativeSetLayer","(JJI)V",set_layer),
    MAKE_JNI_NATIVE_METHOD("nativeSetRelativeLayer","(JJJI)V",set_relative_layer),
    MAKE_JNI_NATIVE_METHOD("nativeSetAlpha","(JJF)V",set_alpha),
    MAKE_JNI_NATIVE_METHOD("nativeSetMatrix","(JJFFFF)V",set_matrix),
    MAKE_JNI_NATIVE_METHOD("nativeSetScale","(JJFF)V",set_scale),
    MAKE_JNI_NATIVE_METHOD("nativeSetColor","(JJ[F)V",set_color),
    MAKE_JNI_NATIVE_METHOD("nativeSetCrop","(JJFFFF)V",set_crop),
    MAKE_JNI_NATIVE_METHOD("nativeSetDestinationFrame","(JJIIII)V",set_destination_frame),
    MAKE_JNI_NATIVE_METHOD("nativeSetBufferTransform","(JJI)V",set_buffer_transform),
    MAKE_JNI_NATIVE_METHOD("nativeSetDataSpace","(JJI)V",set_dataspace),
    MAKE_JNI_NATIVE_METHOD("nativeSetCornerRadius","(JJF)V",set_corner_radius),
    MAKE_JNI_NATIVE_METHOD("nativeSetClientDrawnCornerRadius","(JJF)V",set_hint_float),
    MAKE_JNI_NATIVE_METHOD("nativeSetShadowRadius","(JJF)V",set_hint_float),
    MAKE_JNI_NATIVE_METHOD("nativeSetDesiredHdrHeadroom","(JJF)V",set_hint_float),
    MAKE_JNI_NATIVE_METHOD("nativeSetBackgroundBlurRadius","(JJI)V",set_hint_int),
    MAKE_JNI_NATIVE_METHOD("nativeSetTrustedOverlay","(JJI)V",set_hint_int),
    MAKE_JNI_NATIVE_METHOD("nativeSetDropInputMode","(JJI)V",set_hint_int),
    MAKE_JNI_NATIVE_METHOD("nativeSetFrameRateSelectionPriority","(JJI)V",set_hint_int),
    MAKE_JNI_NATIVE_METHOD("nativeSetFixedTransformHint","(JJI)V",set_hint_int),
    MAKE_JNI_NATIVE_METHOD("nativeSetCachingHint","(JJI)V",set_hint_int),
    MAKE_JNI_NATIVE_METHOD("nativeSetContentPriority","(JJI)V",set_hint_int),
    MAKE_JNI_NATIVE_METHOD("nativeSetCanOccludePresentation","(JJZ)V",set_hint_bool),
    MAKE_JNI_NATIVE_METHOD("nativeSetDimmingEnabled","(JJZ)V",set_hint_bool),
    MAKE_JNI_NATIVE_METHOD("nativeSetDamageRegion","(JJLandroid/graphics/Region;)V",set_hint_object),
    MAKE_JNI_NATIVE_METHOD("nativeSetBorderSettings","(JJLandroid/os/Parcel;)V",set_hint_object),
    MAKE_JNI_NATIVE_METHOD("nativeSetMetadata","(JJILandroid/os/Parcel;)V",set_hint_metadata),
    MAKE_JNI_NATIVE_METHOD("nativeSetEdgeExtensionEffect","(JJZZZZ)V",set_hint_edges),
    MAKE_JNI_NATIVE_METHOD("nativeSetStretchEffect","(JJFFFFFFFFFF)V",set_stretch_effect),
    MAKE_JNI_NATIVE_METHOD("nativeSetAnimationTransaction","(J)V",transaction_hint),
    MAKE_JNI_NATIVE_METHOD("nativeSetEarlyWakeupStart","(J)V",transaction_hint),
    MAKE_JNI_NATIVE_METHOD("nativeSetEarlyWakeupEnd","(J)V",transaction_hint),
    MAKE_JNI_NATIVE_METHOD("nativeSetDesiredPresentTimeNanos","(JJ)V",transaction_present_time)
};

// The consumer of a SurfaceTexture's queue (art/framework/GPU-HOST.md,
// "TextureView and SurfaceTexture"): the newest frame, kept for whoever takes
// it (HWUI's texture layer, updateTexImage), and the Java object to tell.
struct TextureSink {
    std::mutex lock;std::shared_ptr<Frame> frame;int64_t time_ns=0;jobject weak=nullptr;
    ~TextureSink(){delete_global(weak);}
};
// The consumer of an ImageReader's queue (art/framework/CAMERA-HOST.md): the
// resource module's image_reader.cpp takes the pixels of every frame.
struct ImageConsumer{AndroDosImageSink sink;void* context;~ImageConsumer(){sink.release(context);}};
std::atomic<uint64_t> next_queue_id{1};
jclass texture_class=nullptr;jmethodID texture_post_event=nullptr;jfieldID texture_producer=nullptr;
// BLASTBufferQueue: the app-side queue that turns each posted buffer into a
// transaction on its layer. One back buffer is kept between frames, so a
// partial redraw (the dirty rectangle ViewRootImpl asks for) keeps the rest.
struct Queue {
    std::mutex lock;std::string name;bool update_destination=false;
    std::shared_ptr<LayerState> layer;jint width=0,height=0,format=0;
    std::shared_ptr<TextureSink> texture;  // a SurfaceTexture's queue: its layer is no window's, frames go here
    std::shared_ptr<ImageConsumer> image;  // an ImageReader's queue: likewise
    const uint64_t id=next_queue_id.fetch_add(1);
    std::vector<uint32_t> back;/* R, G, B, A in memory: what the Canvas draws in */jint back_width=0,back_height=0;bool locked=false;bool abandoned=false;
    LARGE_INTEGER locked_at{};  // Surface.lockCanvas, for the frame's render time
    uint64_t next_frame=1,last_acquired=0;
    std::vector<std::pair<uint64_t,Transaction*>> pending;  // mergeWithNextTransaction
    jobject sync=nullptr;bool sync_single=true;
    jobject hang=nullptr,wait=nullptr,apply_token=nullptr;
    ~Queue(){for(auto& p:pending)delete p.second;delete_global(sync);delete_global(hang);delete_global(wait);delete_global(apply_token);}
};
struct QueueHandle{uint32_t magic=kQueue;std::shared_ptr<Queue> queue;};
std::atomic<uint64_t> next_surface_id{1};
struct SurfaceHandle{uint32_t magic=kSurface;std::shared_ptr<Queue> queue;const uint64_t id=next_surface_id.fetch_add(1);};
jclass transaction_class=nullptr;jmethodID transaction_ctor=nullptr;
jclass surface_class=nullptr;jmethodID surface_ctor=nullptr;
jfieldID surface_control_native=nullptr;
jfieldID surface_native_object=nullptr,surface_lock_object=nullptr;  // android.view.Surface mNativeObject, mLock

QueueHandle* queue_or_throw(JNIEnv* env,jlong value) {
    auto* queue=as<QueueHandle>(value,kQueue);
    if(!queue)throw_new(env,"java/lang/IllegalArgumentException","Unknown BLASTBufferQueue");
    return queue;
}
jobject java_transaction(JNIEnv* env,Transaction* transaction) {
    // The Java Transaction(long) registers the native object with its finalizer.
    auto object=env->NewObject(transaction_class,transaction_ctor,handle(transaction));
    if(!object)delete transaction;
    return object;
}
jlong queue_create(JNIEnv* env,jclass,jstring name,jboolean update_destination) {
    auto* queue=new(std::nothrow) QueueHandle;
    if(queue)queue->queue=std::make_shared<Queue>();
    if(!queue || !queue->queue){delete queue;throw_new(env,"java/lang/OutOfMemoryError","BLASTBufferQueue");return 0;}
    if(name){const char* text=env->GetStringUTFChars(name,nullptr);if(text){queue->queue->name=text;env->ReleaseStringUTFChars(name,text);}}
    queue->queue->update_destination=update_destination==JNI_TRUE;
    return handle(queue);
}
// The Java object is gone; surfaces taken from it keep the queue, abandoned.
void queue_destroy(JNIEnv*,jclass,jlong value) {
    auto* queue=as<QueueHandle>(value,kQueue);if(!queue)return;
    {std::lock_guard<std::mutex> hold(queue->queue->lock);queue->queue->abandoned=true;}
    queue->magic=0;delete queue;
}
jobject queue_surface(JNIEnv* env,jclass,jlong value,jboolean) {
    auto* queue=queue_or_throw(env,value);if(!queue)return nullptr;
    auto* surface=new(std::nothrow) SurfaceHandle{kSurface,queue->queue};
    if(!surface){throw_new(env,"java/lang/OutOfMemoryError","Surface");return nullptr;}
    auto object=env->NewObject(surface_class,surface_ctor,handle(surface));
    if(!object){surface->magic=0;delete surface;}
    return object;
}
jboolean queue_sync_next(JNIEnv* env,jclass,jlong value,jobject callback,jboolean single) {
    auto* queue=queue_or_throw(env,value);if(!queue)return JNI_FALSE;
    std::lock_guard<std::mutex> hold(queue->queue->lock);
    if(queue->queue->sync)return JNI_FALSE;
    if(callback && !(queue->queue->sync=env->NewGlobalRef(callback))){throw_new(env,"java/lang/OutOfMemoryError","sync");return JNI_FALSE;}
    queue->queue->sync_single=single==JNI_TRUE;
    return JNI_TRUE;
}
void queue_clear_sync(JNIEnv* env,jclass,jlong value) {
    auto* queue=queue_or_throw(env,value);if(!queue)return;
    std::lock_guard<std::mutex> hold(queue->queue->lock);delete_global(queue->queue->sync);
}
void queue_update(JNIEnv* env,jclass,jlong value,jlong surface_control,jlong width,jlong height,jint format) {
    auto* queue=queue_or_throw(env,value);if(!queue)return;
    auto* layer=as<Layer>(surface_control,kLayer);
    if(!layer){throw_new(env,"java/lang/IllegalArgumentException","Unknown SurfaceControl");return;}
    if(width<0 || height<0 || width>16384 || height>16384){throw_new(env,"java/lang/IllegalArgumentException","Buffer size");return;}
    std::lock_guard<std::mutex> hold(queue->queue->lock);
    queue->queue->layer=layer->state;queue->queue->width=static_cast<jint>(width);queue->queue->height=static_cast<jint>(height);queue->queue->format=format;
    layer->state->wanted=(static_cast<uint64_t>(width)<<32)|static_cast<uint64_t>(height);
}
void queue_merge_next(JNIEnv* env,jclass,jlong value,jlong transaction_value,jlong frame) {
    auto* queue=queue_or_throw(env,value);if(!queue)return;
    auto* source=transaction_or_throw(env,transaction_value);if(!source)return;
    auto* copy=new(std::nothrow) Transaction;if(!copy){throw_new(env,"java/lang/OutOfMemoryError","Transaction");return;}
    copy->magic=kTransaction;copy->id=next_transaction_id.fetch_add(1);merge_into(*copy,*source);
    std::lock_guard<std::mutex> hold(queue->queue->lock);queue->queue->pending.emplace_back(static_cast<uint64_t>(frame),copy);
}
// Takes the pending transactions whose frame number has been reached into one
// transaction, in the order they were merged.
Transaction* take_pending(Queue& queue,uint64_t frame) {
    auto* result=new(std::nothrow) Transaction;if(!result)return nullptr;
    result->id=next_transaction_id.fetch_add(1);
    auto kept=queue.pending.begin();
    for(auto it=queue.pending.begin();it!=queue.pending.end();++it) {
        if(it->first<=frame){merge_into(*result,*it->second);delete it->second;}
        else *kept++=*it;
    }
    queue.pending.erase(kept,queue.pending.end());
    return result;
}
jlong queue_last_acquired(JNIEnv* env,jclass,jlong value) {
    auto* queue=queue_or_throw(env,value);if(!queue)return 0;
    std::lock_guard<std::mutex> hold(queue->queue->lock);return static_cast<jlong>(queue->queue->last_acquired);
}
void queue_apply_pending(JNIEnv* env,jclass,jlong value,jlong frame) {
    auto* queue=queue_or_throw(env,value);if(!queue)return;
    Transaction* transaction;
    {std::lock_guard<std::mutex> hold(queue->queue->lock);transaction=take_pending(*queue->queue,static_cast<uint64_t>(frame));}
    if(!transaction){throw_new(env,"java/lang/OutOfMemoryError","Transaction");return;}
    commit(env,*transaction);delete transaction;
}
jobject queue_gather_pending(JNIEnv* env,jclass,jlong value,jlong frame) {
    auto* queue=queue_or_throw(env,value);if(!queue)return nullptr;
    Transaction* transaction;
    {std::lock_guard<std::mutex> hold(queue->queue->lock);transaction=take_pending(*queue->queue,static_cast<uint64_t>(frame));}
    if(!transaction){throw_new(env,"java/lang/OutOfMemoryError","Transaction");return nullptr;}
    return java_transaction(env,transaction);
}
jboolean queue_same_layer(JNIEnv* env,jclass,jlong value,jlong surface_control) {
    auto* queue=queue_or_throw(env,value);if(!queue)return JNI_FALSE;
    auto* layer=as<Layer>(surface_control,kLayer);
    std::lock_guard<std::mutex> hold(queue->queue->lock);
    return layer && queue->queue->layer==layer->state ? JNI_TRUE : JNI_FALSE;
}
// Buffers are released as soon as they are copied to the layer, so neither a
// transaction hang nor a wait for a buffer release can occur; the callbacks
// are kept for the queue's lifetime as the original keeps them.
void keep_global(JNIEnv* env,jlong value,jobject object,jobject Queue::*slot) {
    auto* queue=queue_or_throw(env,value);if(!queue)return;
    std::lock_guard<std::mutex> hold(queue->queue->lock);
    delete_global(queue->queue.get()->*slot);
    if(object && !(queue->queue.get()->*slot=env->NewGlobalRef(object)))throw_new(env,"java/lang/OutOfMemoryError","callback");
}
void queue_hang_callback(JNIEnv* env,jclass,jlong value,jobject callback){keep_global(env,value,callback,&Queue::hang);}
void queue_apply_token(JNIEnv* env,jclass,jlong value,jobject token){keep_global(env,value,token,&Queue::apply_token);}
void queue_wait_callback(JNIEnv* env,jclass,jlong value,jobject callback){keep_global(env,value,callback,&Queue::wait);}
JNINativeMethod queue_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeCreate","(Ljava/lang/String;Z)J",queue_create),
    MAKE_JNI_NATIVE_METHOD("nativeDestroy","(J)V",queue_destroy),
    MAKE_JNI_NATIVE_METHOD("nativeGetSurface","(JZ)Landroid/view/Surface;",queue_surface),
    MAKE_JNI_NATIVE_METHOD("nativeSyncNextTransaction","(JLjava/util/function/Consumer;Z)Z",queue_sync_next),
    MAKE_JNI_NATIVE_METHOD("nativeStopContinuousSyncTransaction","(J)V",queue_clear_sync),
    MAKE_JNI_NATIVE_METHOD("nativeClearSyncTransaction","(J)V",queue_clear_sync),
    MAKE_JNI_NATIVE_METHOD("nativeUpdate","(JJJJI)V",queue_update),
    MAKE_JNI_NATIVE_METHOD("nativeMergeWithNextTransaction","(JJJ)V",queue_merge_next),
    MAKE_JNI_NATIVE_METHOD("nativeGetLastAcquiredFrameNum","(J)J",queue_last_acquired),
    MAKE_JNI_NATIVE_METHOD("nativeApplyPendingTransactions","(JJ)V",queue_apply_pending),
    MAKE_JNI_NATIVE_METHOD("nativeIsSameSurfaceControl","(JJ)Z",queue_same_layer),
    MAKE_JNI_NATIVE_METHOD("nativeGatherPendingTransactions","(JJ)Landroid/view/SurfaceControl$Transaction;",queue_gather_pending),
    MAKE_JNI_NATIVE_METHOD("nativeSetTransactionHangCallback","(JLandroid/graphics/BLASTBufferQueue$TransactionHangCallback;)V",queue_hang_callback),
    MAKE_JNI_NATIVE_METHOD("nativeSetApplyToken","(JLandroid/os/IBinder;)V",queue_apply_token),
    MAKE_JNI_NATIVE_METHOD("nativeSetWaitForBufferReleaseCallback","(JLandroid/graphics/BLASTBufferQueue$WaitForBufferReleaseCallback;)V",queue_wait_callback)
};

// android.view.Surface over a queue (the producer end).
SurfaceHandle* surface_or_null(jlong value){return as<SurfaceHandle>(value,kSurface);}
SurfaceHandle* surface_or_throw(JNIEnv* env,jlong value) {
    auto* surface=surface_or_null(value);
    if(!surface)throw_new(env,"java/lang/IllegalArgumentException","Unknown Surface");
    return surface;
}
void surface_release(JNIEnv*,jclass,jlong value){if(auto* surface=surface_or_null(value)){surface->magic=0;delete surface;}}
jboolean surface_valid(JNIEnv*,jclass,jlong value) {
    auto* surface=surface_or_null(value);if(!surface)return JNI_FALSE;
    std::lock_guard<std::mutex> hold(surface->queue->lock);
    return !surface->queue->abandoned && surface->queue->layer ? JNI_TRUE : JNI_FALSE;
}
jlong surface_from_queue(JNIEnv* env,jclass,jlong surface_value,jlong queue_value) {
    auto* queue=queue_or_throw(env,queue_value);if(!queue)return 0;
    auto* current=surface_or_null(surface_value);
    if(current && current->queue==queue->queue)return surface_value;
    auto* surface=new(std::nothrow) SurfaceHandle{kSurface,queue->queue};
    if(!surface)throw_new(env,"java/lang/OutOfMemoryError","Surface");
    return handle(surface);
}
// Surface.copyFrom and createFrom(SurfaceControl) (a drag shadow's surface): the
// layer's own queue, one for all its surfaces, of the layer's size.
std::shared_ptr<Queue> layer_queue(JNIEnv* env,jlong value) {
    auto* layer=as<Layer>(value,kLayer);
    if(!layer){throw_new(env,"java/lang/IllegalArgumentException","Unknown SurfaceControl");return nullptr;}
    static std::mutex lock;static auto* queues=new std::vector<std::weak_ptr<Queue>>;
    std::lock_guard<std::mutex> hold(lock);
    queues->erase(std::remove_if(queues->begin(),queues->end(),[](const std::weak_ptr<Queue>& q){return q.expired();}),queues->end());
    for(auto& weak:*queues)if(auto queue=weak.lock())if(queue->layer==layer->state)return queue;
    auto queue=std::make_shared<Queue>();queue->name=layer->state->name;queue->layer=layer->state;queue->format=layer->state->format;
    {std::lock_guard<std::mutex> state(compositor);queue->width=layer->state->width;queue->height=layer->state->height;}
    queues->push_back(queue);return queue;
}
jlong surface_create_from_layer(JNIEnv* env,jclass,jlong layer) {
    auto queue=layer_queue(env,layer);if(!queue)return 0;
    auto* surface=new(std::nothrow) SurfaceHandle{kSurface,std::move(queue)};
    if(!surface)throw_new(env,"java/lang/OutOfMemoryError","Surface");
    return handle(surface);
}
jlong surface_from_layer(JNIEnv* env,jclass,jlong surface_value,jlong layer) {
    auto queue=layer_queue(env,layer);if(!queue)return 0;
    auto* current=surface_or_null(surface_value);
    if(current && current->queue==queue)return surface_value;
    return surface_create_from_layer(env,nullptr,layer);
}
void surface_write(JNIEnv* env,jclass,jlong value,jobject parcel) {
    auto* surface=surface_or_null(value);parceled<Queue>().write(env,parcel,surface?surface->queue:nullptr);
}
// The same surface when it has the parcel's queue; else a new one, and the old is released.
jlong surface_read(JNIEnv* env,jclass,jlong value,jobject parcel) {
    auto queue=parceled<Queue>().read(env,parcel);if(env->ExceptionCheck())return value;
    auto* current=surface_or_null(value);
    if(current && current->queue==queue)return value;
    surface_release(env,nullptr,value);
    return queue?handle(new(std::nothrow) SurfaceHandle{kSurface,std::move(queue)}):0;
}
// Lock: bind the back buffer to the Java Canvas and clip it to the dirty
// rectangle, which is widened to the whole buffer when its contents are new.
jlong surface_lock(JNIEnv* env,jclass,jlong value,jobject canvas,jobject dirty) {
    auto* surface=surface_or_throw(env,value);if(!surface)return 0;
    auto bind=canvas_bind.load();
    if(!bind){throw_new(env,"java/lang/IllegalStateException","No software Canvas provider for Surface.lockCanvas");return 0;}
    auto& queue=*surface->queue;
    jint left=0,top=0,right=0,bottom=0,width=0,height=0;void* pixels=nullptr;
    {
        std::lock_guard<std::mutex> hold(queue.lock);
        if(queue.abandoned || !queue.layer || queue.width<=0 || queue.height<=0){throw_new(env,"android/view/Surface$OutOfResourcesException","Surface is not connected");return 0;}
        if(queue.locked){throw_new(env,"java/lang/IllegalArgumentException","Surface was already locked");return 0;}
        width=queue.width;height=queue.height;
        bool fresh=false;
        if(queue.back_width!=width || queue.back_height!=height) {
            try{queue.back.assign(static_cast<size_t>(width)*height,0);}catch(const std::bad_alloc&){throw_new(env,"android/view/Surface$OutOfResourcesException","Buffer");return 0;}
            queue.back_width=width;queue.back_height=height;fresh=true;
        }
        left=0;top=0;right=width;bottom=height;
        if(dirty && !fresh) {
            left=std::max<jint>(0,env->GetIntField(dirty,rect_left));top=std::max<jint>(0,env->GetIntField(dirty,rect_top));
            right=std::min<jint>(width,env->GetIntField(dirty,rect_right));bottom=std::min<jint>(height,env->GetIntField(dirty,rect_bottom));
            if(right<=left || bottom<=top){left=0;top=0;right=width;bottom=height;}
        }
        queue.locked=true;pixels=queue.back.data();QueryPerformanceCounter(&queue.locked_at);
    }
    if(bind(env,canvas,pixels,width,height,width*4,left,top,right,bottom)!=0 || env->ExceptionCheck()) {
        std::lock_guard<std::mutex> hold(queue.lock);queue.locked=false;
        if(!env->ExceptionCheck())throw_new(env,"android/view/Surface$OutOfResourcesException","Canvas bind");
        return 0;
    }
    if(dirty) {
        env->SetIntField(dirty,rect_left,left);env->SetIntField(dirty,rect_top,top);
        env->SetIntField(dirty,rect_right,right);env->SetIntField(dirty,rect_bottom,bottom);
    }
    // The locked object is released separately by Surface.unlockCanvasAndPost.
    auto* locked=new(std::nothrow) SurfaceHandle{kSurface,surface->queue};
    if(!locked){bind(env,canvas,nullptr,0,0,0,0,0,0,0);std::lock_guard<std::mutex> hold(queue.lock);queue.locked=false;throw_new(env,"java/lang/OutOfMemoryError","Surface");}
    return handle(locked);
}
// A finished frame for the queue's layer (queue.lock held): numbered, with
// the pending transactions whose frame it reaches; a pending sync takes the
// transaction (its consumer is called by deliver_frame). False with a Java
// exception if no transaction could be made.
bool number_frame(JNIEnv* env,Queue& queue,const std::shared_ptr<Frame>& frame,Transaction*& transaction,jobject& sync) {
    frame->number=queue.next_frame++;
    if(!frame->start_ns)frame->start_ns=posting_start_ns;
    queue.last_acquired=frame->number;
    transaction=take_pending(queue,frame->number);
    if(!transaction){throw_new(env,"java/lang/OutOfMemoryError","Transaction");return false;}
    auto& change=change_for(*transaction,queue.layer);change.what|=kBuffer;change.buffer=frame;
    if(queue.update_destination){change.what|=kCrop;change.crop=Crop{true,0,0,frame->width,frame->height};}
    if(queue.sync){sync=env->NewLocalRef(queue.sync);if(queue.sync_single)delete_global(queue.sync);}
    return true;
}
// Outside queue.lock: hands the transaction to the sync consumer or commits it.
void deliver_frame(JNIEnv* env,Transaction* transaction,jobject sync) {
    if(sync) {
        // A sync is pending: hand the buffer's transaction to its consumer
        // instead of applying it (the original BLASTBufferQueue behaviour).
        auto object=java_transaction(env,transaction);if(!object)return;
        auto type=env->GetObjectClass(sync);
        auto accept=type?env->GetMethodID(type,"accept","(Ljava/lang/Object;)V"):nullptr;
        if(accept)env->CallVoidMethod(sync,accept,object);
        if(type)env->DeleteLocalRef(type);
        env->DeleteLocalRef(object);env->DeleteLocalRef(sync);
        return;
    }
    commit(env,*transaction);delete transaction;
}
// A SurfaceTexture's or an ImageReader's queue: the frame is numbered
// (queue.lock held) and, outside the lock, handed to the consumer.
struct Consumer{std::shared_ptr<TextureSink> texture;std::shared_ptr<ImageConsumer> image;explicit operator bool() const {return texture || image;}};
Consumer number_consumer_frame(Queue& queue,Frame& frame) {
    if(!queue.texture && !queue.image)return {};
    frame.number=queue.next_frame++;queue.last_acquired=frame.number;return {queue.texture,queue.image};
}
// Kept as the newest one and announced (onFrameAvailable), as SurfaceTexture's
// JNISurfaceTextureContext does on the producer's thread.
void deliver_texture_frame(JNIEnv* env,TextureSink& sink,std::shared_ptr<Frame> frame) {
    {std::lock_guard<std::mutex> hold(sink.lock);sink.frame=std::move(frame);sink.time_ns=androdos_frame::now_ns();}
    producer_frames.fetch_add(1);
    env->CallStaticVoidMethod(texture_class,texture_post_event,sink.weak);
    if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}
}
int deliver_consumer_frame(JNIEnv* env,const Consumer& consumer,const std::shared_ptr<Frame>& frame) {
    if(consumer.texture){deliver_texture_frame(env,*consumer.texture,frame);return 1;}
    producer_frames.fetch_add(1);
    if(!cpu_pixels(*frame,AndroDosReadCompose) || frame->pixels.empty())return 0;
    return consumer.image->sink.picture(consumer.image->context,env,frame->pixels.data(),frame->width,frame->height,androdos_frame::now_ns());
}
// Post: detach the Canvas and queue a copy of the back buffer to the layer.
void surface_unlock_post(JNIEnv* env,jclass,jlong value,jobject canvas) {
    auto* surface=surface_or_throw(env,value);if(!surface)return;
    auto& queue=*surface->queue;
    {std::lock_guard<std::mutex> hold(queue.lock);if(!queue.locked){throw_new(env,"java/lang/IllegalStateException","Surface was not locked");return;}}
    if(auto bind=canvas_bind.load())bind(env,canvas,nullptr,0,0,0,0,0,0,0);
    if(env->ExceptionCheck())return;
    // A6 frame stages: the UI thread's drawing ends here; then the post.
    struct PostStages{int64_t start=0,drawn=0;bool posted=false;
        ~PostStages(){posting_start_ns=0;if(posted && start>0){record_stage(AndroDosStageUi,drawn-start);record_stage(AndroDosStagePost,androdos_frame::now_ns()-drawn);}}} stages;
    stages.drawn=androdos_frame::now_ns();
    {std::lock_guard<std::mutex> hold(queue.lock);stages.start=queue.locked?androdos_frame::qpc_ns(queue.locked_at.QuadPart):0;}
    posting_start_ns=stages.start;
    auto frame=std::make_shared<Frame>();
    Transaction* transaction=nullptr;jobject sync=nullptr;int64_t render_us=-1;Consumer consumer;
    {
        std::lock_guard<std::mutex> hold(queue.lock);queue.locked=false;render_us=microseconds_since(queue.locked_at);
        if(queue.abandoned || !queue.layer)return;
        frame->width=queue.back_width;frame->height=queue.back_height;
        // The Canvas drew R, G, B, A (Android's order in memory); frames are Windows' B, G, R, A.
        try{frame->pixels.resize(queue.back.size());}catch(const std::bad_alloc&){throw_new(env,"java/lang/OutOfMemoryError","Frame");return;}
        {const uint32_t* from=queue.back.data();uint32_t* to=frame->pixels.data();const size_t count=queue.back.size();
            for(size_t i=0;i<count;++i){const uint32_t c=from[i];to[i]=(c&0xFF00FF00u)|((c&0xFF)<<16)|((c>>16)&0xFF);}}
        consumer=number_consumer_frame(queue,*frame);
        if(!consumer) {
            if(!number_frame(env,queue,frame,transaction,sync))return;
            std::lock_guard<std::mutex> count(software_layers_lock);software_layers[queue.layer->name]+=1;
        }
    }
    if(consumer){deliver_consumer_frame(env,consumer,frame);return;}
    software_frames.fetch_add(1);record_frame_time(software_frame_us,render_us);
    deliver_frame(env,transaction,sync);
    stages.posted=true;
}
jint surface_width(JNIEnv*,jclass,jlong value){auto* s=surface_or_null(value);if(!s)return 0;std::lock_guard<std::mutex> hold(s->queue->lock);return s->queue->width;}
jint surface_height(JNIEnv*,jclass,jlong value){auto* s=surface_or_null(value);if(!s)return 0;std::lock_guard<std::mutex> hold(s->queue->lock);return s->queue->height;}
jlong surface_next_frame(JNIEnv*,jclass,jlong value){auto* s=surface_or_null(value);if(!s)return 0;std::lock_guard<std::mutex> hold(s->queue->lock);return static_cast<jlong>(s->queue->next_frame);}
jboolean surface_behind(JNIEnv*,jclass,jlong){return JNI_FALSE;}
// The back buffer is allocated on the first lock; nothing to preallocate.
void surface_allocate(JNIEnv*,jclass,jlong){}
// Scaling, scoped disconnects, shared-buffer and auto-refresh modes, and the
// producer frame rate are producer hints the compositor accepts (OK).
jint surface_ok_int(JNIEnv*,jclass,jlong,jint){return 0;}
jint surface_ok(JNIEnv*,jclass,jlong){return 0;}
jint surface_ok_bool(JNIEnv*,jclass,jlong,jboolean){return 0;}
jint surface_frame_rate(JNIEnv*,jclass,jlong,jfloat,jint,jint){return 0;}
void surface_destroy(JNIEnv*,jclass,jlong value) {
    if(auto* s=surface_or_null(value)){std::lock_guard<std::mutex> hold(s->queue->lock);s->queue->locked=false;}
}
// Surface(SurfaceTexture): the producer end of its queue (nativeInit keeps a
// NativeWindowRef in mProducer).
struct NativeWindowRef{std::shared_ptr<Queue> queue;uint64_t surface=0;};
std::shared_ptr<Queue> texture_queue(JNIEnv* env,jobject surface_texture) {
    auto* ref=surface_texture && texture_producer?reinterpret_cast<NativeWindowRef*>(env->GetLongField(surface_texture,texture_producer)):nullptr;
    return ref?ref->queue:nullptr;
}
jlong surface_from_texture(JNIEnv* env,jclass,jobject surface_texture) {
    auto queue=texture_queue(env,surface_texture);
    if(!queue){throw_new(env,"java/lang/IllegalArgumentException","SurfaceTexture has already been released");return 0;}
    auto* surface=new(std::nothrow) SurfaceHandle{kSurface,std::move(queue)};
    if(!surface)throw_new(env,"java/lang/OutOfMemoryError","Surface");
    return handle(surface);
}
// android.view.TextureView: its native window is a Surface over its
// SurfaceTexture's queue, locked and posted as Surface.lockCanvas does.
jfieldID texture_view_window(JNIEnv* env,jobject view) {
    static jfieldID field=nullptr;
    if(!field)if(jclass type=env->FindClass("android/view/TextureView")){field=env->GetFieldID(type,"mNativeWindow","J");env->DeleteLocalRef(type);}
    return view?field:nullptr;
}
void texture_view_create(JNIEnv* env,jobject view,jobject surface_texture) {
    const jfieldID field=texture_view_window(env,view);if(!field)return;
    if(const jlong value=surface_from_texture(env,nullptr,surface_texture))env->SetLongField(view,field,value);
}
void texture_view_destroy(JNIEnv* env,jobject view) {
    const jfieldID field=texture_view_window(env,view);if(!field)return;
    surface_release(env,nullptr,env->GetLongField(view,field));env->SetLongField(view,field,0);
}
jboolean texture_view_lock(JNIEnv* env,jclass,jlong value,jobject canvas,jobject dirty) {
    if(!surface_or_null(value))return JNI_FALSE;
    const jlong locked=surface_lock(env,nullptr,value,canvas,dirty);
    if(env->ExceptionCheck())env->ExceptionClear();  // the original answers false: no buffer to draw in
    if(!locked)return JNI_FALSE;
    surface_release(env,nullptr,locked);  // the queue stays locked; unlock goes by the view's window
    return JNI_TRUE;
}
void texture_view_unlock(JNIEnv* env,jclass,jlong value,jobject canvas){if(surface_or_null(value))surface_unlock_post(env,nullptr,value,canvas);}
JNINativeMethod texture_view_methods[]={
    MAKE_JNI_NATIVE_METHOD("nCreateNativeWindow","(Landroid/graphics/SurfaceTexture;)V",texture_view_create),
    MAKE_JNI_NATIVE_METHOD("nDestroyNativeWindow","()V",texture_view_destroy),
    MAKE_JNI_NATIVE_METHOD("nLockCanvas","(JLandroid/graphics/Canvas;Landroid/graphics/Rect;)Z",texture_view_lock),
    MAKE_JNI_NATIVE_METHOD("nUnlockCanvasAndPost","(JLandroid/graphics/Canvas;)V",texture_view_unlock)
};
JNINativeMethod surface_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeCreateFromSurfaceTexture","(Landroid/graphics/SurfaceTexture;)J",surface_from_texture),
    MAKE_JNI_NATIVE_METHOD("nativeGetFromBlastBufferQueue","(JJ)J",surface_from_queue),
    MAKE_JNI_NATIVE_METHOD("nativeCreateFromSurfaceControl","(J)J",surface_create_from_layer),
    MAKE_JNI_NATIVE_METHOD("nativeGetFromSurfaceControl","(JJ)J",surface_from_layer),
    MAKE_JNI_NATIVE_METHOD("nativeWriteToParcel","(JLandroid/os/Parcel;)V",surface_write),
    MAKE_JNI_NATIVE_METHOD("nativeReadFromParcel","(JLandroid/os/Parcel;)J",surface_read),
    MAKE_JNI_NATIVE_METHOD("nativeLockCanvas","(JLandroid/graphics/Canvas;Landroid/graphics/Rect;)J",surface_lock),
    MAKE_JNI_NATIVE_METHOD("nativeUnlockCanvasAndPost","(JLandroid/graphics/Canvas;)V",surface_unlock_post),
    MAKE_JNI_NATIVE_METHOD("nativeRelease","(J)V",surface_release),
    MAKE_JNI_NATIVE_METHOD("nativeIsValid","(J)Z",surface_valid),
    MAKE_JNI_NATIVE_METHOD("nativeIsConsumerRunningBehind","(J)Z",surface_behind),
    MAKE_JNI_NATIVE_METHOD("nativeAllocateBuffers","(J)V",surface_allocate),
    MAKE_JNI_NATIVE_METHOD("nativeGetWidth","(J)I",surface_width),
    MAKE_JNI_NATIVE_METHOD("nativeGetHeight","(J)I",surface_height),
    MAKE_JNI_NATIVE_METHOD("nativeGetNextFrameNumber","(J)J",surface_next_frame),
    MAKE_JNI_NATIVE_METHOD("nativeSetScalingMode","(JI)I",surface_ok_int),
    MAKE_JNI_NATIVE_METHOD("nativeForceScopedDisconnect","(J)I",surface_ok),
    MAKE_JNI_NATIVE_METHOD("nativeSetSharedBufferModeEnabled","(JZ)I",surface_ok_bool),
    MAKE_JNI_NATIVE_METHOD("nativeSetAutoRefreshEnabled","(JZ)I",surface_ok_bool),
    MAKE_JNI_NATIVE_METHOD("nativeSetFrameRate","(JFII)I",surface_frame_rate),
    MAKE_JNI_NATIVE_METHOD("nativeDestroy","(J)V",surface_destroy)
};

// HWUI's ANativeWindow over a Surface (A5 milestone 2, the resource module's
// hwui_window.cpp): a reference to the Surface's queue, its size and frame
// numbers, and the frames HWUI's RenderThread finished (top-down BGRA, read
// back from its EGL surface), queued as unlockCanvasAndPost queues software
// frames. The RenderThread is attached to the VM (HWUI's start hook).
void* native_window_acquire(JNIEnv* env,jobject surface) {
    if(!env || !surface || !surface_native_object || !surface_lock_object)return nullptr;
    // As android_view_Surface_getSurface: the native object under the Surface's lock.
    jobject lock=env->GetObjectField(surface,surface_lock_object);
    if(lock && env->MonitorEnter(lock)!=JNI_OK){env->DeleteLocalRef(lock);return nullptr;}
    auto* handle=surface_or_null(env->GetLongField(surface,surface_native_object));
    NativeWindowRef* ref=handle?new(std::nothrow) NativeWindowRef{handle->queue,handle->id}:nullptr;
    if(lock){env->MonitorExit(lock);env->DeleteLocalRef(lock);}
    return ref;
}
void native_window_release(void* value){delete static_cast<NativeWindowRef*>(value);}
int native_window_size(void* value,int* width,int* height) {
    auto* ref=static_cast<NativeWindowRef*>(value);if(!ref)return 0;
    std::lock_guard<std::mutex> hold(ref->queue->lock);
    *width=ref->queue->width;*height=ref->queue->height;
    return !ref->queue->abandoned && ref->queue->layer && ref->queue->width>0 && ref->queue->height>0 ? 1 : 0;
}
uint64_t native_window_next_frame(void* value) {
    auto* ref=static_cast<NativeWindowRef*>(value);if(!ref)return 0;
    std::lock_guard<std::mutex> hold(ref->queue->lock);return ref->queue->next_frame;
}
int native_window_post(void* value,const uint32_t* pixels,int width,int height,int64_t render_us) {
    auto* ref=static_cast<NativeWindowRef*>(value);JNIEnv* env=current_env();
    if(!ref || !env || !pixels || width<=0 || height<=0 || width>16384 || height>16384)return 0;
    // render_us -2: a media producer's picture (a codec's output Surface,
    // mediacodec/jni/host_surface.h), not an HWUI frame.
    const bool producer=render_us==-2;
    auto frame=std::make_shared<Frame>();frame->width=width;frame->height=height;frame->hwui=!producer;
    try{frame->pixels.assign(pixels,pixels+static_cast<size_t>(width)*height);}catch(const std::bad_alloc&){return 0;}
    Transaction* transaction=nullptr;jobject sync=nullptr;auto& queue=*ref->queue;Consumer consumer;
    {
        std::lock_guard<std::mutex> hold(queue.lock);
        if(queue.abandoned || !queue.layer)return 0;
        consumer=number_consumer_frame(queue,*frame);
        if(!consumer && !number_frame(env,queue,frame,transaction,sync)){env->ExceptionClear();return 0;}
    }
    if(consumer)return deliver_consumer_frame(env,consumer,frame);
    if(producer)producer_frames.fetch_add(1);
    else{hwui_frames.fetch_add(1);record_frame_time(hwui_frame_us,render_us);}
    deliver_frame(env,transaction,sync);
    if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();return 0;}
    return 1;
}
// A6 frame stages: HWUI's frame with its start; the post stage is the queue,
// copy and commit (the RenderThread's other stages come from hwui_egl.cpp).
int native_window_post_frame(void* value,const uint32_t* pixels,int width,int height,int64_t render_us,int64_t start_ns) {
    const int64_t posted_at=androdos_frame::now_ns();
    posting_start_ns=start_ns;const int result=native_window_post(value,pixels,width,height,render_us);posting_start_ns=0;
    if(result)record_stage(AndroDosStagePost,androdos_frame::now_ns()-posted_at);
    return result;
}
// A6 shared frames: HWUI's frame as a texture (no pixels until a CPU reader
// asks); the frame takes the reference, also when it is refused.
int native_window_post_gpu(void* value,AndroDosGpuFrame* gpu,int width,int height,int64_t render_us,int64_t start_ns) {
    auto frame=std::make_shared<Frame>();frame->gpu=gpu;  // released with the frame
    auto* ref=static_cast<NativeWindowRef*>(value);JNIEnv* env=current_env();
    if(!ref || !env || !gpu || width<=0 || height<=0 || width>16384 || height>16384)return 0;
    const int64_t posted_at=androdos_frame::now_ns();
    frame->width=width;frame->height=height;frame->hwui=true;
    Transaction* transaction=nullptr;jobject sync=nullptr;auto& queue=*ref->queue;Consumer consumer;
    {
        std::lock_guard<std::mutex> hold(queue.lock);
        if(queue.abandoned || !queue.layer)return 0;
        consumer=number_consumer_frame(queue,*frame);
        if(!consumer) {
            posting_start_ns=start_ns;const bool numbered=number_frame(env,queue,frame,transaction,sync);posting_start_ns=0;
            if(!numbered){env->ExceptionClear();return 0;}
        }
    }
    if(consumer)return deliver_consumer_frame(env,consumer,frame);
    hwui_frames.fetch_add(1);record_frame_time(hwui_frame_us,render_us);
    deliver_frame(env,transaction,sync);
    if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();return 0;}
    record_stage(AndroDosStagePost,androdos_frame::now_ns()-posted_at);
    return 1;
}
// SurfaceTexture's queue, for its natives in the resource module
// (surface_texture.cpp). The layer is only the queue's: no window shows it.
void* native_window_retain(void* value) {
    auto* ref=static_cast<NativeWindowRef*>(value);
    return ref?new(std::nothrow) NativeWindowRef{ref->queue}:nullptr;
}
void* texture_create(JNIEnv* env,jobject weak) {
    if(!texture_class) {
        jclass type=env->FindClass("android/graphics/SurfaceTexture");if(!type)return nullptr;
        texture_post_event=env->GetStaticMethodID(type,"postEventFromNative","(Ljava/lang/ref/WeakReference;)V");
        if(texture_post_event)texture_producer=env->GetFieldID(type,"mProducer","J");
        if(texture_producer)texture_class=static_cast<jclass>(env->NewGlobalRef(type));
        env->DeleteLocalRef(type);if(!texture_class)return nullptr;
    }
    auto* ref=new(std::nothrow) NativeWindowRef;
    if(ref) {
        ref->queue=std::make_shared<Queue>();ref->queue->name="SurfaceTexture";
        ref->queue->layer=std::make_shared<LayerState>();ref->queue->layer->name="SurfaceTexture";
        // A buffer queue's default size until the app sets one.
        ref->queue->width=1;ref->queue->height=1;
        ref->queue->texture=std::make_shared<TextureSink>();
        ref->queue->texture->weak=env->NewGlobalRef(weak);
        if(ref->queue->texture->weak)return ref;
        delete ref;
    }
    if(!env->ExceptionCheck())throw_new(env,"android/view/Surface$OutOfResourcesException","Unable to create native SurfaceTexture");
    return nullptr;
}
void texture_size(void* value,int width,int height) {
    auto* ref=static_cast<NativeWindowRef*>(value);if(!ref || width<=0 || height<=0 || width>16384 || height>16384)return;
    std::lock_guard<std::mutex> hold(ref->queue->lock);ref->queue->width=width;ref->queue->height=height;
}
void texture_abandon(void* value) {
    auto* ref=static_cast<NativeWindowRef*>(value);if(!ref)return;
    std::lock_guard<std::mutex> hold(ref->queue->lock);ref->queue->abandoned=true;
}
int texture_abandoned(void* value) {
    auto* ref=static_cast<NativeWindowRef*>(value);if(!ref)return 1;
    std::lock_guard<std::mutex> hold(ref->queue->lock);return ref->queue->abandoned?1:0;
}
void* texture_frame(void* value,uint64_t after,uint64_t* number,const uint32_t** pixels,int* width,int* height,int64_t* time_ns) {
    auto* ref=static_cast<NativeWindowRef*>(value);if(!ref || !ref->queue->texture)return nullptr;
    std::shared_ptr<Frame> frame;auto& sink=*ref->queue->texture;
    {std::lock_guard<std::mutex> hold(sink.lock);if(!sink.frame || sink.frame->number<=after)return nullptr;frame=sink.frame;*time_ns=sink.time_ns;}
    if(!cpu_pixels(*frame,AndroDosReadCompose) || frame->pixels.empty())return nullptr;
    auto* held=new(std::nothrow) std::shared_ptr<Frame>(frame);if(!held)return nullptr;
    *number=frame->number;*pixels=frame->pixels.data();*width=frame->width;*height=frame->height;return held;
}
void texture_frame_release(void* frame){delete static_cast<std::shared_ptr<Frame>*>(frame);}
int native_window_same(void* a,void* b){return a && b && static_cast<NativeWindowRef*>(a)->queue==static_cast<NativeWindowRef*>(b)->queue;}
// ImageReader's queue, for its natives in the resource module (image_reader.cpp).
void* image_create(const AndroDosImageSink* sink,void* context,int width,int height,int format) {
    if(!sink || width<=0 || height<=0 || width>16384 || height>16384)return nullptr;
    auto* ref=new(std::nothrow) NativeWindowRef;if(!ref)return nullptr;
    ref->queue=std::make_shared<Queue>();ref->queue->name="ImageReader";
    ref->queue->layer=std::make_shared<LayerState>();ref->queue->layer->name="ImageReader";
    ref->queue->width=width;ref->queue->height=height;ref->queue->format=format;
    ref->queue->image.reset(new ImageConsumer{*sink,context});
    return ref;
}
jobject window_surface(JNIEnv* env,void* value) {
    auto* ref=static_cast<NativeWindowRef*>(value);if(!env || !ref || !surface_class)return nullptr;
    auto* surface=new(std::nothrow) SurfaceHandle{kSurface,ref->queue};
    if(!surface){throw_new(env,"java/lang/OutOfMemoryError","Surface");return nullptr;}
    auto object=env->NewObject(surface_class,surface_ctor,handle(surface));
    if(!object){surface->magic=0;delete surface;}
    return object;
}
void* image_context(void* value) {
    auto* ref=static_cast<NativeWindowRef*>(value);return ref && ref->queue->image?ref->queue->image->context:nullptr;
}
int window_facts(void* value,int* format,int* kind,uint64_t* id) {
    auto* ref=static_cast<NativeWindowRef*>(value);if(!ref)return 0;
    std::lock_guard<std::mutex> hold(ref->queue->lock);
    *format=ref->queue->format;*kind=ref->queue->image?2:ref->queue->texture?1:0;*id=ref->queue->id;
    return ref->queue->abandoned?0:1;
}
uint64_t window_surface_id(void* value){auto* ref=static_cast<NativeWindowRef*>(value);return ref?ref->surface:0;}
const AndroDosNativeWindowBridge native_window_bridge{native_window_acquire,native_window_release,native_window_size,
    native_window_next_frame,native_window_post,native_window_post_frame,record_stage,native_window_post_gpu,
    native_window_retain,texture_create,texture_size,texture_abandon,texture_abandoned,texture_frame,texture_frame_release,
    native_window_same,image_create,window_surface,image_context,window_facts,window_surface_id};
// Window-gate evidence (ANDRODOS_ACTIVITY_HOST=2): the first two captured
// frames in full (32-bit BGRA, zlib, base64), to compare a GPU run's frames
// with the CPU run's pixel by pixel.
std::atomic<int> full_frames_printed{0};
void print_full_frame(const Frame& frame) {
    wchar_t mode[4]{};
    if(GetEnvironmentVariableW(L"ANDRODOS_ACTIVITY_HOST",mode,4)!=1 || mode[0]!=L'2')return;
    if(full_frames_printed.fetch_add(1)>=2)return;
    const uLong raw=static_cast<uLong>(frame.pixels.size()*4);uLongf packed=compressBound(raw);
    std::vector<Bytef> data(packed);
    if(compress2(data.data(),&packed,reinterpret_cast<const Bytef*>(frame.pixels.data()),raw,6)!=Z_OK)return;
    static const char table[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char head[96];std::snprintf(head,sizeof(head),"ANDRODOS_WINDOW_FRAME_FULL=%dx%d:%s:",frame.width,frame.height,frame.hwui?"hwui":"software");
    std::string text=head;text.reserve(text.size()+packed*4/3+8);
    for(size_t i=0;i<packed;i+=3) {
        const uint32_t v=(data[i]<<16)|((i+1<packed?data[i+1]:0)<<8)|(i+2<packed?data[i+2]:0);
        text+=table[(v>>18)&63];text+=table[(v>>12)&63];text+=i+1<packed?table[(v>>6)&63]:'=';text+=i+2<packed?table[v&63]:'=';
    }
    text+='\n';std::fwrite(text.data(),1,text.size(),stderr);std::fflush(stderr);
}

// com.androdos.host.HostCompositor: the window manager reads back the frame a
// window's layer shows (A2 evidence). Prints a summary and a half-size 8-bit
// grayscale BMP of the frame, base64, to the diagnostics.
void print_frame_bitmap(const Frame& frame) {
    const int w=frame.width/2,h=frame.height/2;if(w<=0 || h<=0 || w>4096 || h>4096)return;
    const int stride=(w+3)&~3;const uint32_t pixels_offset=14+40+256*4;
    std::vector<uint8_t> bmp(pixels_offset+static_cast<size_t>(stride)*h,0);
    auto put32=[&](size_t at,uint32_t v){for(int i=0;i<4;++i)bmp[at+i]=static_cast<uint8_t>(v>>(8*i));};
    bmp[0]='B';bmp[1]='M';put32(2,static_cast<uint32_t>(bmp.size()));put32(10,pixels_offset);
    put32(14,40);put32(18,static_cast<uint32_t>(w));put32(22,static_cast<uint32_t>(h));bmp[26]=1;bmp[28]=8;put32(46,256);
    for(int i=0;i<256;++i)put32(54+i*4,static_cast<uint32_t>(i*0x010101));
    for(int y=0;y<h;++y)for(int x=0;x<w;++x) {
        uint32_t sum=0;
        for(int dy=0;dy<2;++dy)for(int dx=0;dx<2;++dx) {
            const uint32_t p=frame.pixels[static_cast<size_t>(2*y+dy)*frame.width+(2*x+dx)];
            const uint32_t b=p&0xff,g=(p>>8)&0xff,r=(p>>16)&0xff;sum+=(r*77+g*150+b*29)>>8;
        }
        bmp[pixels_offset+static_cast<size_t>(h-1-y)*stride+x]=static_cast<uint8_t>(sum/4);
    }
    static const char table[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string text="ANDRODOS_WINDOW_FRAME_BMP=";text.reserve(text.size()+bmp.size()*4/3+8);
    for(size_t i=0;i<bmp.size();i+=3) {
        const uint32_t v=(bmp[i]<<16)|((i+1<bmp.size()?bmp[i+1]:0)<<8)|(i+2<bmp.size()?bmp[i+2]:0);
        text+=table[(v>>18)&63];text+=table[(v>>12)&63];text+=i+1<bmp.size()?table[(v>>6)&63]:'=';text+=i+2<bmp.size()?table[v&63]:'=';
    }
    text+='\n';std::fwrite(text.data(),1,text.size(),stderr);std::fflush(stderr);
}
jintArray compositor_capture(JNIEnv* env,jclass,jobject surface_control) {
    if(!surface_control){throw_new(env,"java/lang/NullPointerException","layer");return nullptr;}
    auto* layer=as<Layer>(env->GetLongField(surface_control,surface_control_native),kLayer);
    if(!layer){throw_new(env,"java/lang/IllegalArgumentException","Unknown SurfaceControl");return nullptr;}
    std::shared_ptr<const Frame> frame;uint64_t frames=0;jint flags=0;
    {std::lock_guard<std::mutex> hold(compositor);frame=layer->state->buffer;frames=layer->state->frames;flags=layer->state->state_flags;}
    // A6: a shared frame's pixels, read for the window manager (a frame that
    // cannot be read counts as none).
    if(frame && !cpu_pixels(*frame,AndroDosReadCapture))frame.reset();
    jint values[7]{0,0,0,0,static_cast<jint>(frames),flags,0};
    if(frame) {
        std::unordered_set<uint32_t> colors;
        for(auto pixel:frame->pixels){colors.insert(pixel);if(colors.size()>=4096)break;}
        values[0]=frame->width;values[1]=frame->height;values[2]=static_cast<jint>(frame->number);values[3]=static_cast<jint>(colors.size());
        // FNV-1a over the pixels: tells frames with different content apart.
        uint32_t hash=2166136261u;for(auto pixel:frame->pixels){hash^=pixel;hash*=16777619u;}
        values[6]=static_cast<jint>(hash);
        std::fprintf(stderr,"ANDRODOS_WINDOW_FRAME=%dx%d frame=%d colors=%d hash=%08x layer=%s\n",values[0],values[1],values[2],values[3],static_cast<unsigned>(values[6]),layer->state->name.c_str());
        std::fflush(stderr);print_frame_bitmap(*frame);print_full_frame(*frame);
        // With HWUI's GPU renderer: whose frames the layers got so far.
        if(hardware_renderer.load()){std::fprintf(stderr,"ANDRODOS_GPU_HWUI_FRAMES=hwui=%llu software=%llu frame=%s\n",
            static_cast<unsigned long long>(hwui_frames.load()),static_cast<unsigned long long>(software_frames.load()),frame->hwui?"hwui":"software");std::fflush(stderr);}
    }
    auto result=env->NewIntArray(7);if(result)env->SetIntArrayRegion(result,0,7,values);
    return result;
}

// Presentation: one Win32 top-level window per window layer, owned by one
// window thread of the engine (inside the app's AppContainer). The window shows
// the layer's current buffer; it is hidden until the first frame.
struct WindowThread{HANDLE thread=nullptr;DWORD id=0;HANDLE ready=nullptr;};
std::mutex window_lock;WindowThread window_thread;std::atomic<int> live_windows{0};
constexpr UINT kCreateMessage=WM_APP+2,kDestroyMessage=WM_APP+3,kCountsMessage=WM_APP+4,kFocusMessage=WM_APP+5,
    kAddChildMessage=WM_APP+6,kRemoveChildMessage=WM_APP+7,kMoveChildMessage=WM_APP+8,kChildFocusMessage=WM_APP+9,
    // WebView (framework_webview.cpp): a function run on this thread in order
    // with its messages, and a child window's position in its host.
    kRunMessage=WM_APP+10,kChildOriginMessage=WM_APP+11,
    // The window's desktop identity (title, icons) from the window manager,
    // and the check of the DPI of the monitor a new window was placed on.
    kIdentityMessage=WM_APP+12,kDpiCheckMessage=WM_APP+13,
    // Back or Forward (send_navigation) from the host.
    kNavigateMessage=WM_APP+14,
    // The title bar's Back button takes its place again (back_button_changed).
    kBackButtonMessage=WM_APP+15,
    // The app's windows are minimised or shown again (follow_task).
    kTaskMessage=WM_APP+20;
// A child window of an activity (dialog, popup menu): no Win32 window of its
// own; composited into its activity's window at x,y as SurfaceFlinger
// composites it, with its own input channel. WindowManager.LayoutParams
// flags: FLAG_DIM_BEHIND dims what is behind it by dim; without
// FLAG_NOT_TOUCH_MODAL it takes every touch (in its coordinates, also
// outside it, as a modal window does); FLAG_NOT_TOUCHABLE takes none.
constexpr jint kFlagDimBehind=0x2,kFlagNotTouchable=0x10,kFlagNotTouchModal=0x20;
// x,y,width,height: the window's frame in its host; its surface (shadows
// included) starts inset_left,inset_top before it (surfaceInsets).
struct Child{std::shared_ptr<LayerState> layer;AndroDosInputTarget* input=nullptr;int x=0,y=0,width=0,height=0,inset_left=0,inset_top=0;
    jint flags=0;float dim=0;bool focused=false;};
struct ChildRequest{std::shared_ptr<LayerState> layer;AndroDosInputTarget* input=nullptr;int x=0,y=0,width=0,height=0,inset_left=0,inset_top=0;
    jint flags=0;float dim=0;};
const wchar_t kWindowClass[]=L"AndroDosWindow";
// app_id: the taskbar identity (AppUserModelID) of the app's windows.
struct CreateRequest{std::shared_ptr<LayerState> layer;std::wstring title,app_id;AndroDosInputTarget* input=nullptr;HWND window=nullptr;HANDLE done=nullptr;};
// HostCompositor.setIdentity: the window's title and launcher icon (ARGB rows, not premultiplied).
struct IdentityRequest{std::wstring title;std::vector<jint> big,small;int big_size=0,small_size=0;};
struct Scene;  // what one paint of a window shows (window_scene)
// Window thread state: the layer each window presents (kept alive by the
// window) and the server end of its input channel.
struct WindowEntry{HWND window;std::shared_ptr<LayerState> layer;AndroDosInputTarget* input;int64_t down_time=0;bool pressed=false,secondary=false;wchar_t high_surrogate=0;bool swallow_char=false;
    int64_t key_down_time[256]{};int32_t key_repeat[256]{};bool hovering=false;int client_width=0,client_height=0;
    std::vector<Child> children;AndroDosInputTarget* touch_target=nullptr;int touch_dx=0,touch_dy=0;
    AndroDosGpuWindow* gpu=nullptr;  // its EGL window surface (GPU presentation), if any
    // The DPI the window's content is laid out for (the display density the
    // app was given) and the window's icons (destroyed with the window).
    UINT dpi=USER_DEFAULT_SCREEN_DPI;HICON big_icon=nullptr,small_icon=nullptr;
    // The user (or another program) moved or resized the window: its
    // placement is reported for the next run (report_placement).
    bool user_placed=false;
    // The touchpad swipe under way (swipe()): its movement, when it last moved
    // (GetMessageTime), whether its steps are a touchpad's (not a wheel's whole
    // notches), and whether it already did its work.
    int swipe_across=0,swipe_along=0;DWORD swipe_time=0;bool swipe_fine=false,swipe_started=false,swipe_done=false;
    // The Back button in its title bar (back_button.h), and whether
    // kBackButtonMessage is on its way.
    HWND back_button=nullptr;bool back_pending=false,back_restyle=false,painted=false;
    HWND full_screen_bar=nullptr;  // full_screen_bar.h
    // A new size the app has not drawn for (WINDOW-HOST.md "A window's new size"):
    // the change under way; the last whole picture, kept while the window has
    // surfaces of its own; the client area the app's frame last filled; the
    // canvas on the screen; whether the kept picture is shown, and for which
    // client area; the user drags the window's edge or title; its content keeps
    // its place at the top left meanwhile; and the last fit logged.
    androdos_fit::Change change;std::shared_ptr<const Scene> kept;androdos_fit::Size filled,picture,held_in,fitted,fitted_in,changed_from;
    bool holding=false,held_once=false,dragging=false,in_place=false;
    // Whole paints asked for since a first one that Windows cut at the screen's edge (repaint_whole).
    int whole_paints=0;};
// Typed text goes to the host input method (HostInputMethodManager.typed),
// called from this thread attached to the VM for the call only.
jclass ime_class=nullptr;jmethodID ime_typed=nullptr,ime_editor=nullptr;
jclass launcher_class=nullptr;jmethodID launcher_close=nullptr;
jclass session_class=nullptr;jmethodID session_resized=nullptr,session_dpi=nullptr,session_swipe=nullptr,session_away=nullptr;
WindowEntry* entry_of(HWND window);
void send_text(const wchar_t* text,int length) {
    if(!vm || !ime_class || length<=0)return;
    JNIEnv* env=nullptr;JavaVMAttachArgs args{JNI_VERSION_1_6,const_cast<char*>("AndroDosWindowInput"),nullptr};
    if(vm->AttachCurrentThreadAsDaemon(&env,&args)!=JNI_OK || !env)return;
    auto string=env->NewString(reinterpret_cast<const jchar*>(text),length);
    if(string){env->CallStaticBooleanMethod(ime_class,ime_typed,string);env->DeleteLocalRef(string);}
    if(env->ExceptionCheck())env->ExceptionClear();
    vm->DetachCurrentThread();
}
// Whether an editor of the app takes text now (HostInputMethodManager.hasEditor).
bool has_editor() {
    if(!vm || !ime_class)return true;
    JNIEnv* env=nullptr;JavaVMAttachArgs args{JNI_VERSION_1_6,const_cast<char*>("AndroDosWindowInput"),nullptr};
    if(vm->AttachCurrentThreadAsDaemon(&env,&args)!=JNI_OK || !env)return true;
    const bool editor=env->CallStaticBooleanMethod(ime_class,ime_editor)!=JNI_FALSE;
    if(env->ExceptionCheck())env->ExceptionClear();
    vm->DetachCurrentThread();return editor;
}
// Windows virtual-key codes to Android key codes (KeyEvent.KEYCODE_*).
int32_t android_key(UINT vk,bool extended) {
    if(vk>='0' && vk<='9')return 7+static_cast<int32_t>(vk-'0');
    if(vk>='A' && vk<='Z')return 29+static_cast<int32_t>(vk-'A');
    if(vk>=VK_NUMPAD0 && vk<=VK_NUMPAD9)return 144+static_cast<int32_t>(vk-VK_NUMPAD0);
    if(vk>=VK_F1 && vk<=VK_F12)return 131+static_cast<int32_t>(vk-VK_F1);
    switch(vk) {
    case VK_BACK:return 67;case VK_TAB:return 61;case VK_RETURN:return extended?160:66;
    case VK_SHIFT:case VK_LSHIFT:return 59;case VK_RSHIFT:return 60;
    case VK_CONTROL:return extended?114:113;case VK_LCONTROL:return 113;case VK_RCONTROL:return 114;
    case VK_MENU:return extended?58:57;case VK_LMENU:return 57;case VK_RMENU:return 58;
    case VK_PAUSE:return 121;case VK_CAPITAL:return 115;case VK_SPACE:return 62;
    // A PC has no Back button: Escape is Back, as in Android emulators.
    case VK_ESCAPE:case VK_BROWSER_BACK:return 4;case VK_BROWSER_FORWARD:return 125;
    case VK_PRIOR:return 92;case VK_NEXT:return 93;case VK_END:return 123;case VK_HOME:return 122;
    case VK_LEFT:return 21;case VK_UP:return 19;case VK_RIGHT:return 22;case VK_DOWN:return 20;
    case VK_SNAPSHOT:return 120;case VK_INSERT:return 124;case VK_DELETE:return 112;
    case VK_LWIN:return 117;case VK_RWIN:return 118;case VK_APPS:return 82;
    case VK_MULTIPLY:return 155;case VK_ADD:return 157;case VK_SUBTRACT:return 156;case VK_DECIMAL:return 158;case VK_DIVIDE:return 154;
    case VK_NUMLOCK:return 143;case VK_SCROLL:return 116;
    case VK_OEM_1:return 74;case VK_OEM_PLUS:return 70;case VK_OEM_COMMA:return 55;case VK_OEM_MINUS:return 69;case VK_OEM_PERIOD:return 56;
    case VK_OEM_2:return 76;case VK_OEM_3:return 68;case VK_OEM_4:return 71;case VK_OEM_5:return 73;case VK_OEM_6:return 72;case VK_OEM_7:return 75;
    default:return 0;
    }
}
// Keys whose text arrives as WM_CHAR (letters, digits, space, punctuation,
// numpad digits and operators) go to the input method as text unless Ctrl or
// Alt alone is held (shortcuts); Ctrl+Alt is AltGr, which types text. While no
// editor takes text (a game steered with letters), they are keys like the rest,
// as from a keyboard connected to an Android device.
bool character_key(UINT vk) {
    return (vk>='0' && vk<='9') || (vk>='A' && vk<='Z') || vk==VK_SPACE || (vk>=VK_NUMPAD0 && vk<=VK_DIVIDE && vk!=VK_SEPARATOR) ||
        (vk>=VK_OEM_1 && vk<=VK_OEM_3) || (vk>=VK_OEM_4 && vk<=VK_OEM_8) || vk==VK_OEM_102;
}
int32_t meta_state() {
    auto down=[](int vk){return (GetKeyState(vk)&0x8000)!=0;};
    auto on=[](int vk){return (GetKeyState(vk)&0x1)!=0;};
    int32_t meta=0;
    const std::pair<int,int32_t> held[]={{VK_LSHIFT,0x1|0x40},{VK_RSHIFT,0x1|0x80},{VK_LMENU,0x2|0x10},{VK_RMENU,0x2|0x20},
        {VK_LCONTROL,0x1000|0x2000},{VK_RCONTROL,0x1000|0x4000},{VK_LWIN,0x10000|0x20000},{VK_RWIN,0x10000|0x40000}};
    for(const auto& [vk,bits]:held)if(down(vk))meta|=bits;
    const std::pair<int,int32_t> locks[]={{VK_CAPITAL,0x100000},{VK_NUMLOCK,0x200000},{VK_SCROLL,0x400000}};
    for(const auto& [vk,bits]:locks)if(on(vk))meta|=bits;
    return meta;
}
// The window the window manager focused (its top window): the only one with
// input focus, as the dispatcher has one focused window. Windows' own focus
// (which of the app's windows the desktop activated) only says whether the
// app has the desktop's focus; it never moves input focus to another of the
// app's windows (a covered activity whose dialog closes must not take it from
// the activity above it). Window thread only.
HWND wm_focused=nullptr;
// Keys go to the focused window: the focused child, else the activity's.
AndroDosInputTarget* focused_input(WindowEntry* entry) {
    for(auto it=entry->children.rbegin();it!=entry->children.rend();++it)if(it->focused && it->input)return it->input;
    return entry->input;
}
// The window a pointer at x,y goes to: the topmost child that is modal or
// contains it (and is touchable), else the activity's; offsets to its coordinates.
AndroDosInputTarget* pointer_target(WindowEntry* entry,int x,int y,int& dx,int& dy) {
    for(auto it=entry->children.rbegin();it!=entry->children.rend();++it) {
        if(!it->input || (it->flags&kFlagNotTouchable))continue;
        const bool inside=x>=it->x && y>=it->y && x<it->x+it->width && y<it->y+it->height;
        if(inside || !(it->flags&kFlagNotTouchModal)){dx=it->x;dy=it->y;return it->input;}
    }
    dx=0;dy=0;return entry->input;
}
// The character a key types with the active keyboard layout and the modifiers
// held now, for a number pad the app draws (framework_input.cpp, HostKeypad);
// 0 for a shortcut, a dead key and a key without one. The layout's own state
// stays as it is (flag 4): WM_CHAR follows as always.
char16_t typed_by(UINT vk,LPARAM lparam,bool ctrl,bool alt) {
    if(ctrl!=alt)return 0;
    if(vk==VK_RETURN)return '\n';
    if(vk==VK_BACK)return '\b';
    if(!character_key(vk))return 0;
    BYTE state[256];wchar_t text[8]={};
    if(!GetKeyboardState(state))return 0;
    const int length=ToUnicodeEx(vk,static_cast<UINT>((lparam>>16)&0xff),state,text,8,4,GetKeyboardLayout(0));
    return length==1 && text[0]>0x20 && text[0]!=0x7f?static_cast<char16_t>(text[0]):0;
}
bool windows_key(WPARAM key) {return key>=VK_VOLUME_MUTE && key<=VK_MEDIA_PLAY_PAUSE;}
void send_key(HWND window,bool down,WPARAM wparam,LPARAM lparam) {
    auto* entry=entry_of(window);if(!entry || !focused_input(entry))return;
    const UINT vk=static_cast<UINT>(wparam)&0xff;const bool extended=(lparam>>24)&1;
    const int32_t code=android_key(vk,extended);if(!code)return;
    const int32_t meta=meta_state();
    const bool ctrl=(meta&0x1000)!=0,alt=(meta&0x2)!=0;
    if(character_key(vk)) {
        if(down) {
            const bool text=ctrl==alt && has_editor();entry->swallow_char=!text && ctrl==alt;
            if(text){entry->key_down_time[vk]=0;return;}  // WM_CHAR and the input method
        } else if(!entry->key_down_time[vk])return;       // its press was text
    } else if(down)entry->swallow_char=false;
    const int64_t now=AndroDosUptimeNanos();
    int32_t repeat=0;
    if(down) {
        if((lparam>>30)&1)repeat=++entry->key_repeat[vk];
        else {entry->key_repeat[vk]=0;entry->key_down_time[vk]=now;}
    }
    const int64_t down_time=entry->key_down_time[vk]?entry->key_down_time[vk]:now;
    const int32_t scan=static_cast<int32_t>((lparam>>16)&0xff);
    AndroDosInputSendKey(focused_input(entry),down?0:1,code,scan,meta,repeat,0x8 /*FLAG_FROM_SYSTEM*/,down_time,now,typed_by(vk,lparam,ctrl,alt));
    if(!down)entry->key_down_time[vk]=0;
}
// Back or Forward: a press and release of the Android key in the focused window.
void send_navigation(HWND window,bool forward) {
    auto* entry=entry_of(window);if(!entry || !focused_input(entry))return;
    const int64_t now=AndroDosUptimeNanos();
    std::fprintf(stderr,"ANDRODOS_NAVIGATION=%s\n",forward?"forward":"back");std::fflush(stderr);
    for(int32_t action:{0,1})AndroDosInputSendKey(focused_input(entry),action,forward?125:4,0,0,0,0x8 /*FLAG_FROM_SYSTEM*/,now,now);
}
// The language of the interface around the apps (HostLocaleManager.nativeNavigation,
// before any window): in a right-to-left one the last screen is to the right, so
// the Back arrow points right and the two directions of a swipe change places.
std::atomic<bool> right_to_left{false};
struct BackText{const wchar_t *name,*tip;};
constexpr BackText kBackTexts[]={{L"Back",L"Back (Esc)"},{L"\u05d7\u05d6\u05d5\u05e8",L"\u05d7\u05d6\u05d5\u05e8 (Esc)"},{L"Retour",L"Retour (\u00c9chap)"}};
std::atomic<int> back_text{0};
void press_back(HWND window){send_navigation(window,false);}
// The window's Back button (back_button.h): made when the window has painted
// (the app's first picture does not wait for it) and has a title bar to put it
// in, then moved, coloured, shown and hidden with it. A window that is not a
// frame (full screen) has none.
void back_button_changed(HWND window,bool restyle) {
    auto* entry=entry_of(window);if(!entry)return;
    if(!entry->back_button) {
        if(!entry->painted || (GetWindowLongPtrW(window,GWL_STYLE)&WS_CAPTION)!=WS_CAPTION || !IsWindowVisible(window))return;
        const BackText& text=kBackTexts[back_text.load()];
        entry->back_button=androdos_back::create(window,text.name,text.tip,right_to_left.load(),press_back);
        std::fprintf(stderr,"ANDRODOS_BACK_BUTTON=%s arrow=%s\n",entry->back_button?"made":"failed",right_to_left.load()?"right":"left");std::fflush(stderr);
        if(!entry->back_button)return;
        restyle=true;
    }
    androdos_back::update(entry->back_button,restyle);
}
// Once more when Windows is done with what it is doing now: a title bar that
// was just shown, sized or coloured says where its buttons are only then.
void back_button_later(HWND window,bool restyle) {
    auto* entry=entry_of(window);if(!entry)return;
    entry->back_restyle=entry->back_restyle || restyle;
    if(!entry->back_pending)entry->back_pending=PostMessageW(window,kBackButtonMessage,0,0)!=FALSE;
}
// A full-screen window has no title bar: the bar of full_screen_bar.h has its
// buttons, and the window keeps the system menu (Alt+Space) and its place in
// the taskbar, whose click minimises it, as that of a window with a title does.
constexpr DWORD kFullScreenStyle=WS_POPUP|WS_MINIMIZEBOX|WS_SYSMENU;
constexpr androdos_bar::Texts kBarTexts[]={
    {L"Window controls (Ctrl+Alt+Home)",{L"Back",L"Minimize",L"Close"},{L"Back (Esc)",L"Minimize",L"Close (Alt+F4)"}},
    {L"\u05e4\u05e7\u05d3\u05d9 \u05d4\u05d7\u05dc\u05d5\u05df (Ctrl+Alt+Home)",{L"\u05d7\u05d6\u05d5\u05e8",L"\u05de\u05d6\u05e2\u05d5\u05e8",L"\u05e1\u05d2\u05d9\u05e8\u05d4"},
        {L"\u05d7\u05d6\u05d5\u05e8 (Esc)",L"\u05de\u05d6\u05e2\u05d5\u05e8",L"\u05e1\u05d2\u05d9\u05e8\u05d4 (Alt+F4)"}},
    {L"Commandes de la fen\u00eatre (Ctrl+Alt+Origine)",{L"Retour",L"R\u00e9duire",L"Fermer"},{L"Retour (\u00c9chap)",L"R\u00e9duire",L"Fermer (Alt+F4)"}}};
bool is_full_screen(HWND window){return (GetWindowLongPtrW(window,GWL_STYLE)&(WS_CAPTION|WS_POPUP))==static_cast<LONG_PTR>(WS_POPUP);}
void press_bar(HWND window,androdos_bar::Action action) {
    if(action==androdos_bar::kBack)send_navigation(window,false);
    else PostMessageW(window,WM_SYSCOMMAND,action==androdos_bar::kMinimize?SC_MINIMIZE:SC_CLOSE,0);
}
// Made once the window has painted, as the Back button; what cannot be done to
// a full-screen window leaves its system menu.
void full_screen_painted(HWND window) {
    auto* entry=entry_of(window);if(!entry || entry->full_screen_bar || !is_full_screen(window))return;
    if(HMENU menu=GetSystemMenu(window,FALSE))for(UINT item:{SC_MOVE,SC_SIZE,SC_MAXIMIZE})DeleteMenu(menu,item,MF_BYCOMMAND);
    entry->full_screen_bar=androdos_bar::create(window,kBarTexts[back_text.load()],right_to_left.load(),press_bar);
    std::fprintf(stderr,"ANDRODOS_FULL_SCREEN_BAR=%s\n",entry->full_screen_bar?"made":"failed");std::fflush(stderr);
}
// Ctrl+Alt+Home, as in remote desktop: the bar with the focus.
bool opens_bar(HWND window,WPARAM key) {
    if(key!=VK_HOME || GetKeyState(VK_CONTROL)>=0 || GetKeyState(VK_MENU)>=0)return false;
    auto* entry=entry_of(window);if(!entry || !entry->full_screen_bar)return false;
    androdos_bar::open_by_keyboard(entry->full_screen_bar);return true;
}
// Windows can cut the first paint of a window that was just shown at the edge
// of the screen. The desktop keeps the window's picture whole and asks for no
// paint when it is moved into sight, so what was cut would stay white until the
// app draws again: the window is painted once more a moment later, and again
// while the paint is still cut (a few times: some desktops always cut).
// Windows whose pictures the GPU shows are never painted here.
constexpr UINT_PTR kWholePaintTimer=1;constexpr int kWholePaints=8;
bool reaches_off_screen(HWND window) {
    RECT client{};if(!GetClientRect(window,&client))return false;
    MapWindowPoints(window,nullptr,reinterpret_cast<POINT*>(&client),2);
    struct Seen{RECT client;long long area;} seen{client,0};
    EnumDisplayMonitors(nullptr,&client,[](HMONITOR,HDC,LPRECT monitor,LPARAM data)->BOOL{
        auto* to=reinterpret_cast<Seen*>(data);RECT part{};
        if(IntersectRect(&part,monitor,&to->client))to->area+=static_cast<long long>(part.right-part.left)*(part.bottom-part.top);
        return TRUE;},reinterpret_cast<LPARAM>(&seen));
    return seen.area<static_cast<long long>(client.right-client.left)*(client.bottom-client.top);
}
void repaint_whole(HWND window,const RECT& painted) {
    auto* entry=entry_of(window);if(!entry || entry->gpu)return;
    if(entry->painted?entry->whole_paints==0:!reaches_off_screen(window))return;
    RECT client{};GetClientRect(window,&client);
    const bool cut=painted.right-painted.left<client.right || painted.bottom-painted.top<client.bottom;
    if(!entry->painted || cut)
        std::fprintf(stderr,"ANDRODOS_WINDOW_PAINT=%s %ldx%ld of %ldx%ld\n",cut?"cut":"whole",painted.right-painted.left,painted.bottom-painted.top,client.right,client.bottom),std::fflush(stderr);
    if(entry->painted && (!cut || entry->whole_paints>=kWholePaints)){entry->whole_paints=0;return;}
    if(SetTimer(window,kWholePaintTimer,250,nullptr))++entry->whole_paints;
}
// The desktop closes the window: the host finishes the activity (the original
// pause/stop/destroy), as Back or finish() would. Called on this thread
// attached to the VM for the call only.
void request_close() {
    if(!vm || !launcher_class)return;
    JNIEnv* env=nullptr;JavaVMAttachArgs args{JNI_VERSION_1_6,const_cast<char*>("AndroDosWindowInput"),nullptr};
    if(vm->AttachCurrentThreadAsDaemon(&env,&args)!=JNI_OK || !env)return;
    env->CallStaticVoidMethod(launcher_class,launcher_close);
    if(env->ExceptionCheck())env->ExceptionClear();
    vm->DetachCurrentThread();
}
// The desktop resized the window (WM_SIZE): the window manager gives the
// window its new size (HostWindowSession.desktopResized).
void client_resized(HWND window,int width,int height) {
    auto* entry=entry_of(window);if(!entry || width<=0 || height<=0)return;
    if(width==entry->client_width && height==entry->client_height)return;
    entry->client_width=width;entry->client_height=height;
    if(!vm || !session_class)return;
    JNIEnv* env=nullptr;JavaVMAttachArgs args{JNI_VERSION_1_6,const_cast<char*>("AndroDosWindowInput"),nullptr};
    if(vm->AttachCurrentThreadAsDaemon(&env,&args)!=JNI_OK || !env)return;
    env->CallStaticVoidMethod(session_class,session_resized,entry->layer->id,width,height);
    if(env->ExceptionCheck())env->ExceptionClear();
    vm->DetachCurrentThread();
}
// Minimising (WINDOW-HOST.md "Minimising"): the app is one task, so its windows
// are minimised and shown again together, and the task pauses and stops, or
// resumes, with them (HostWindowSession.desktopAway). kTaskMinimized: they are, or
// the app asked for it before it had a window. kTaskHidden: the app is in the
// background (BACKGROUND-HOST.md, compositor_background) and none is on the
// screen or in the taskbar; its windows are then neither minimised nor shown.
enum TaskPlace{kTaskShown,kTaskMinimized,kTaskHidden};
std::atomic<int> task_place{kTaskShown};
bool place_task(bool away) {
    for(int now=task_place.load();now!=kTaskHidden;)if(task_place.compare_exchange_weak(now,away?kTaskMinimized:kTaskShown))return true;
    return false;
}
void report_away(bool away) {
    static bool reported=false;  // window thread
    if(reported==away || !vm || !session_class || !session_away)return;
    reported=away;
    std::fprintf(stderr,"ANDRODOS_WINDOW_TASK=%s\n",away?"minimized":"shown");std::fflush(stderr);
    JNIEnv* env=nullptr;JavaVMAttachArgs args{JNI_VERSION_1_6,const_cast<char*>("AndroDosWindowInput"),nullptr};
    if(vm->AttachCurrentThreadAsDaemon(&env,&args)!=JNI_OK || !env)return;
    env->CallStaticVoidMethod(session_class,session_away,static_cast<jboolean>(away));
    if(env->ExceptionCheck())env->ExceptionClear();
    vm->DetachCurrentThread();
}
// Every window on the screen (or in the taskbar) becomes what the task is.
void follow_task(HWND first,bool away) {
    if(!place_task(away))return;
    std::vector<HWND> windows{first};
    for(HWND next=GetWindow(first,GW_HWNDFIRST);next;next=GetWindow(next,GW_HWNDNEXT))if(next!=first && entry_of(next))windows.push_back(next);
    for(HWND window:windows)
        if(IsWindowVisible(window) && (IsIconic(window)!=FALSE)!=away)ShowWindow(window,away?SW_MINIMIZE:SW_RESTORE);
}
// WM_SIZE: the user, the desktop or follow_task minimised a window or showed it again.
void task_sized(HWND window,bool minimized) {
    if(!IsWindowVisible(window) || task_place.load()==kTaskHidden)return;
    if(auto* entry=entry_of(window);entry && minimized)androdos_bar::close(entry->full_screen_bar);
    if((task_place.load()==kTaskMinimized)!=minimized)follow_task(window,minimized);
    report_away(minimized);
}
// Per-monitor DPI awareness (v2) and the window's desktop identity. The
// functions of Windows 10 1703 and later (user32, shcore) and the shell's
// window property store (shell32) are looked up at run time; without them a
// window keeps 96 DPI (100%) and the shell's defaults.
struct DesktopApi {
    DPI_AWARENESS_CONTEXT (WINAPI* set_thread_awareness)(DPI_AWARENESS_CONTEXT)=nullptr;
    UINT (WINAPI* dpi_for_window)(HWND)=nullptr;
    int (WINAPI* metrics_for_dpi)(int,UINT)=nullptr;
    BOOL (WINAPI* adjust_for_dpi)(LPRECT,DWORD,BOOL,DWORD,UINT)=nullptr;
    HRESULT (WINAPI* dpi_for_monitor)(HMONITOR,int,UINT*,UINT*)=nullptr;
    HRESULT (WINAPI* window_property_store)(HWND,REFIID,void**)=nullptr;
    HRESULT (WINAPI* com_initialize)(LPVOID,DWORD)=nullptr;
    void (WINAPI* com_uninitialize)()=nullptr;
};
template<typename T> void bind_function(T& target,HMODULE module,const char* name) {
    if(module)target=reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(module,name)));
}
const DesktopApi& desktop_api() {
    static const DesktopApi api=[] {
        DesktopApi value;
        HMODULE user=GetModuleHandleW(L"user32.dll");
        bind_function(value.set_thread_awareness,user,"SetThreadDpiAwarenessContext");
        bind_function(value.dpi_for_window,user,"GetDpiForWindow");
        bind_function(value.metrics_for_dpi,user,"GetSystemMetricsForDpi");
        bind_function(value.adjust_for_dpi,user,"AdjustWindowRectExForDpi");
        bind_function(value.dpi_for_monitor,LoadLibraryExW(L"shcore.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32),"GetDpiForMonitor");
        bind_function(value.window_property_store,LoadLibraryExW(L"shell32.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32),"SHGetPropertyStoreForWindow");
        HMODULE ole=LoadLibraryExW(L"ole32.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        bind_function(value.com_initialize,ole,"CoInitializeEx");bind_function(value.com_uninitialize,ole,"CoUninitialize");
        return value;
    }();
    return api;
}
// The effective DPI of a monitor (its Windows scale x 96), read in the
// per-monitor-aware context (an unaware caller is told 96).
UINT monitor_dpi(HMONITOR monitor) {
    const auto& api=desktop_api();
    if(!monitor || !api.dpi_for_monitor)return USER_DEFAULT_SCREEN_DPI;
    DPI_AWARENESS_CONTEXT previous=api.set_thread_awareness?api.set_thread_awareness(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2):nullptr;
    UINT x=0,y=0;const HRESULT read=api.dpi_for_monitor(monitor,0 /*MDT_EFFECTIVE_DPI*/,&x,&y);
    if(previous)api.set_thread_awareness(previous);
    return SUCCEEDED(read) && x>=USER_DEFAULT_SCREEN_DPI/2 && x<=USER_DEFAULT_SCREEN_DPI*8?x:USER_DEFAULT_SCREEN_DPI;
}
// A Java thread that measures or sizes a window does it per-monitor aware,
// as the window thread: in physical pixels (an unaware thread would be given
// and would give coordinates scaled to 96 DPI).
struct PerMonitorScope {
    DPI_AWARENESS_CONTEXT previous=nullptr;
    PerMonitorScope(){if(const auto& api=desktop_api();api.set_thread_awareness)previous=api.set_thread_awareness(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);}
    ~PerMonitorScope(){if(previous)desktop_api().set_thread_awareness(previous);}
    PerMonitorScope(const PerMonitorScope&)=delete;PerMonitorScope& operator=(const PerMonitorScope&)=delete;
};
UINT window_dpi(HWND window) {
    const auto& api=desktop_api();
    const UINT dpi=api.dpi_for_window?api.dpi_for_window(window):0;
    return dpi?dpi:USER_DEFAULT_SCREEN_DPI;
}
// The DPI the app's display was last given (HostDisplayManager): a window
// placed on a monitor with another DPI changes it (dpi_changed).
std::atomic<UINT> display_dpi{USER_DEFAULT_SCREEN_DPI};
// The outer size of a window whose client area is width x height at dpi.
RECT outer_rect(HWND window,int width,int height,UINT dpi) {
    RECT bounds{0,0,width,height};
    const DWORD style=static_cast<DWORD>(GetWindowLongPtrW(window,GWL_STYLE));  // no extended style (as created)
    if(const auto& api=desktop_api();api.adjust_for_dpi)api.adjust_for_dpi(&bounds,style,FALSE,0,dpi);
    else AdjustWindowRectEx(&bounds,style,FALSE,0);
    return bounds;
}
// The shell's properties of the window (the taskbar reads them): one
// AppUserModelID per app gives each app its own taskbar button.
const PROPERTYKEY kAppUserModelId={{0x9F4C2855,0x9F79,0x4B39,{0xA8,0xD0,0xE1,0xD4,0x2D,0xE1,0xD5,0xF3}},5};
bool set_window_string(HWND window,const PROPERTYKEY& key,const std::wstring& value) {
    const auto& api=desktop_api();if(!api.window_property_store || value.empty())return false;
    IPropertyStore* store=nullptr;
    static const IID kPropertyStore={0x886d8eeb,0x8cf2,0x4446,{0x8d,0x02,0xcd,0xba,0x1d,0xbd,0xcf,0x99}};  // IID_IPropertyStore
    if(FAILED(api.window_property_store(window,kPropertyStore,reinterpret_cast<void**>(&store))) || !store)return false;
    PROPVARIANT text{};text.vt=VT_LPWSTR;text.pwszVal=const_cast<wchar_t*>(value.c_str());  // copied by the store
    const bool set=SUCCEEDED(store->SetValue(key,text)) && SUCCEEDED(store->Commit());
    store->Release();return set;
}
std::string utf8(const std::wstring& text) {
    if(text.empty())return std::string();
    const int size=WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);
    std::string out(size>0?static_cast<size_t>(size):0,'\0');
    if(size>0)WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),out.data(),size,nullptr,nullptr);
    return out;
}
// %-encodes control characters, spaces and '%' for a one-line diagnostic.
std::string escaped(const std::string& text) {
    std::string out;
    for(unsigned char c:text){if(c<=0x20 || c=='%'){char hex[4];std::snprintf(hex,sizeof(hex),"%%%02X",c);out+=hex;}else out+=static_cast<char>(c);}
    return out;
}
// A 32-bit icon from ARGB rows (alpha not premultiplied, as Bitmap.getPixels gives them).
HICON make_icon(const std::vector<jint>& argb,int size) {
    if(size<=0 || size>256 || argb.size()!=static_cast<size_t>(size)*static_cast<size_t>(size))return nullptr;
    BITMAPV5HEADER header{};header.bV5Size=sizeof(header);header.bV5Width=size;header.bV5Height=-size;header.bV5Planes=1;
    header.bV5BitCount=32;header.bV5Compression=BI_BITFIELDS;header.bV5RedMask=0x00ff0000;header.bV5GreenMask=0x0000ff00;
    header.bV5BlueMask=0x000000ff;header.bV5AlphaMask=0xff000000;
    void* bits=nullptr;HDC screen=GetDC(nullptr);
    HBITMAP color=screen?CreateDIBSection(screen,reinterpret_cast<BITMAPINFO*>(&header),DIB_RGB_COLORS,&bits,nullptr,0):nullptr;
    if(screen)ReleaseDC(nullptr,screen);
    if(!color || !bits){if(color)DeleteObject(color);return nullptr;}
    std::memcpy(bits,argb.data(),argb.size()*sizeof(jint));  // 0xAARRGGBB: BGRA in memory
    // The AND mask, all zero: the colour bitmap's alpha decides (monochrome rows are WORD-aligned).
    const std::vector<BYTE> clear(static_cast<size_t>((size+15)/16*2)*static_cast<size_t>(size),0);
    HBITMAP mask=CreateBitmap(size,size,1,1,clear.data());
    ICONINFO info{};info.fIcon=TRUE;info.hbmColor=color;info.hbmMask=mask;
    HICON icon=mask?CreateIconIndirect(&info):nullptr;
    DeleteObject(color);if(mask)DeleteObject(mask);
    return icon;
}
uint32_t pixels_hash(const std::vector<jint>& pixels) {
    uint32_t hash=2166136261u;for(auto pixel:pixels){hash^=static_cast<uint32_t>(pixel);hash*=16777619u;}
    return hash;
}
// Window thread: the window manager sets the window's title and icons (the
// app's label and launcher icon); the taskbar shows them.
bool apply_identity(HWND window,const IdentityRequest& request) {
    auto* entry=entry_of(window);if(!entry)return false;
    if(!request.title.empty())SetWindowTextW(window,request.title.c_str());
    HICON big=make_icon(request.big,request.big_size),small=make_icon(request.small,request.small_size);
    if(big){SendMessageW(window,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(big));if(entry->big_icon)DestroyIcon(entry->big_icon);entry->big_icon=big;}
    if(small){SendMessageW(window,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(small));if(entry->small_icon)DestroyIcon(entry->small_icon);entry->small_icon=small;}
    std::fprintf(stderr,"ANDRODOS_WINDOW_IDENTITY window=%p title=%s icon_big=%d icon_small=%d icon_big_hash=%08x icon_small_hash=%08x dpi=%u\n",
        static_cast<void*>(window),escaped(utf8(request.title)).c_str(),big?request.big_size:0,small?request.small_size:0,
        static_cast<unsigned>(pixels_hash(request.big)),static_cast<unsigned>(pixels_hash(request.small)),entry->dpi);
    std::fflush(stderr);
    return !request.title.empty() || big || small;
}
// Window modes (run-app --window, art/framework/WINDOW-HOST.md "Window
// modes"): where the app's top-level windows open and how they look, set
// once by HostDisplayManager.start (display_window_plan) before any window.
// placed: at x,y (outer position, physical pixels), else where Windows puts
// a new window; fullscreen: a borderless window over the whole monitor.
struct WindowPlan{bool placed=false,fullscreen=false;int x=0,y=0;};
std::mutex plan_lock;WindowPlan window_plan;
WindowPlan current_plan(){std::lock_guard<std::mutex> hold(plan_lock);return window_plan;}
// The window thread's own moves and sizes (creation, a DPI change) are not
// the user's; anything else that moves or sizes a window is.
int own_positioning=0;
struct OwnPositioning{OwnPositioning(){++own_positioning;}~OwnPositioning(){--own_positioning;}
    OwnPositioning(const OwnPositioning&)=delete;OwnPositioning& operator=(const OwnPositioning&)=delete;};
// Window thread: a top-level window the user moved or resized reports its
// placement (outer position, client size, DPI) when the move ends and when
// it closes; the engine keeps the last one for the app's next run in the
// same mode. Later windows of this run open there too. A minimized or
// maximized window, or a full-screen one, reports nothing.
void report_placement(HWND window,const char* reason) {
    auto* entry=entry_of(window);if(!entry || !entry->user_placed)return;
    if(IsIconic(window) || IsZoomed(window) || current_plan().fullscreen)return;
    RECT outer{},client{};if(!GetWindowRect(window,&outer) || !GetClientRect(window,&client))return;
    const int width=client.right-client.left,height=client.bottom-client.top;if(width<=0 || height<=0)return;
    {std::lock_guard<std::mutex> hold(plan_lock);window_plan.placed=true;window_plan.x=outer.left;window_plan.y=outer.top;}
    std::fprintf(stderr,"ANDRODOS_WINDOW_PLACEMENT x=%ld y=%ld width=%d height=%d dpi=%u reason=%s\n",static_cast<long>(outer.left),
        static_cast<long>(outer.top),width,height,window_dpi(window),reason);std::fflush(stderr);
}
// The window is now on a monitor with another DPI (WM_DPICHANGED, or a new
// window placed on such a monitor): the window manager gives the app the new
// display density first (a configuration change, HostWindowSession.desktopDpiChanged),
// then the window takes the size Windows suggests (or keeps its logical size),
// which reaches the app as a resize.
void dpi_changed(HWND window,UINT dpi,const RECT* suggested) {
    auto* entry=entry_of(window);if(!entry || !dpi || dpi==entry->dpi)return;
    const UINT previous=entry->dpi;entry->dpi=dpi;display_dpi.store(dpi);
    std::fprintf(stderr,"ANDRODOS_WINDOW_DPI window=%p from=%u to=%u\n",static_cast<void*>(window),previous,dpi);std::fflush(stderr);
    if(vm && session_class && session_dpi) {
        JNIEnv* env=nullptr;JavaVMAttachArgs args{JNI_VERSION_1_6,const_cast<char*>("AndroDosWindowInput"),nullptr};
        if(vm->AttachCurrentThreadAsDaemon(&env,&args)==JNI_OK && env) {
            env->CallStaticVoidMethod(session_class,session_dpi,entry->layer->id,static_cast<jint>(dpi));
            if(env->ExceptionCheck())env->ExceptionClear();
            vm->DetachCurrentThread();
        }
    }
    RECT target{};
    if(suggested)target=*suggested;
    else {
        RECT client{},outer{};GetClientRect(window,&client);GetWindowRect(window,&outer);
        const RECT size=outer_rect(window,MulDiv(client.right-client.left,static_cast<int>(dpi),static_cast<int>(previous)),
            MulDiv(client.bottom-client.top,static_cast<int>(dpi),static_cast<int>(previous)),dpi);
        target=RECT{outer.left,outer.top,outer.left+(size.right-size.left),outer.top+(size.bottom-size.top)};
    }
    OwnPositioning own;
    SetWindowPos(window,nullptr,target.left,target.top,target.right-target.left,target.bottom-target.top,SWP_NOZORDER|SWP_NOACTIVATE);
}
// A client point in the pixels of the picture on the screen, which is fitted
// into the window while the app has not drawn for its new size (window_scene).
// False beside it, and while the last whole picture is held: the app may have
// moved what it shows, so nothing new begins then. What had begun goes on.
bool on_picture(const WindowEntry* entry,float& x,float& y) {
    double px=x,py=y;const bool inside=androdos_fit::to_picture(entry->picture,{entry->client_width,entry->client_height},px,py);
    x=static_cast<float>(px);y=static_cast<float>(py);return inside && !entry->holding;
}
// The mouse without the left button is a mouse pointer: hover enter, move
// and exit (TrackMouseEvent reports leaving), and wheel scrolls.
void send_hover(HWND window,int32_t action,float x,float y) {
    auto* entry=entry_of(window);if(!entry || !entry->input)return;
    const int64_t now=AndroDosUptimeNanos();int dx=0,dy=0;
    auto* target=pointer_target(entry,static_cast<int>(x),static_cast<int>(y),dx,dy);
    AndroDosInputSendMouse(target,action,0,now,now,x-dx,y-dy,0,0);
}
void hover_move(HWND window,LPARAM position) {
    auto* entry=entry_of(window);if(!entry || entry->pressed || entry->secondary)return;
    float x=static_cast<float>(static_cast<short>(LOWORD(position))),y=static_cast<float>(static_cast<short>(HIWORD(position)));
    if(!on_picture(entry,x,y))return;
    if(!entry->hovering) {
        TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,window,0};TrackMouseEvent(&track);
        entry->hovering=true;send_hover(window,9,x,y);  // ACTION_HOVER_ENTER
    }
    send_hover(window,7,x,y);  // ACTION_HOVER_MOVE
}
void hover_exit(HWND window) {
    auto* entry=entry_of(window);if(!entry || !entry->hovering)return;
    entry->hovering=false;
    POINT p{};GetCursorPos(&p);ScreenToClient(window,&p);
    float x=static_cast<float>(p.x),y=static_cast<float>(p.y);on_picture(entry,x,y);
    send_hover(window,10,x,y);  // ACTION_HOVER_EXIT
}
// Two fingers across the touchpad: Back and Forward, as in Windows browsers.
// The fingers move the screen they are on away and the last one in, so Back is
// fingers to the right, and fingers to the left where the interface is
// right-to-left (right_to_left; Chromium has the same rule, gesture_nav_simple.cc).
// A positive delta scrolls the content to the right: fingers to the left.
// The app may scroll sideways itself, so the host decides
// (HostWindowSession.desktopSwipe): it looks at what is under the pointer when
// the swipe starts, and is told when the swipe was long enough. A touchpad
// moves in steps smaller than a wheel's notch, but some drivers send whole
// notches only: those need a longer swipe, so that a wheel tilted once, or a
// few times, does nothing. After its work a swipe is over at a short pause (the
// touchpad's own slowing down has none), else at a longer one.
constexpr DWORD kSwipePause=200,kSwipeDonePause=80;constexpr int kSwipeLength=240,kSwipeNotches=5*WHEEL_DELTA;
void swipe(HWND window,WindowEntry* entry,int delta,bool horizontal,int x,int y) {
    const DWORD now=static_cast<DWORD>(GetMessageTime());
    if(now-entry->swipe_time>(entry->swipe_done?kSwipeDonePause:kSwipePause)){entry->swipe_across=entry->swipe_along=0;entry->swipe_fine=entry->swipe_started=entry->swipe_done=false;}
    entry->swipe_time=now;
    if(delta%WHEEL_DELTA)entry->swipe_fine=true;
    if(horizontal)entry->swipe_across+=delta;else entry->swipe_along+=std::abs(delta);
    if(!horizontal || entry->swipe_done || !vm || !session_class)return;
    const bool start=!entry->swipe_started,right=entry->swipe_across>0,forward=right!=right_to_left.load(),
        enough=std::abs(entry->swipe_across)>=(entry->swipe_fine?kSwipeLength:kSwipeNotches) && entry->swipe_along*2<std::abs(entry->swipe_across);
    if(!start && !enough)return;
    JNIEnv* env=nullptr;JavaVMAttachArgs args{JNI_VERSION_1_6,const_cast<char*>("AndroDosWindowInput"),nullptr};
    if(vm->AttachCurrentThreadAsDaemon(&env,&args)!=JNI_OK || !env)return;
    const auto call=[&](bool done){env->CallStaticVoidMethod(session_class,session_swipe,static_cast<jlong>(reinterpret_cast<intptr_t>(window)),x,y,
        static_cast<jboolean>(right),static_cast<jboolean>(forward),static_cast<jboolean>(done));if(env->ExceptionCheck())env->ExceptionClear();};
    if(start){entry->swipe_started=true;call(false);}
    if(enough){entry->swipe_done=true;call(true);}
    vm->DetachCurrentThread();
}
void wheel(HWND window,WPARAM wparam,LPARAM lparam,bool horizontal) {
    auto* entry=entry_of(window);if(!entry || !entry->input)return;
    POINT p{static_cast<short>(LOWORD(lparam)),static_cast<short>(HIWORD(lparam))};ScreenToClient(window,&p);
    float px=static_cast<float>(p.x),py=static_cast<float>(p.y);if(!on_picture(entry,px,py))return;
    p.x=static_cast<LONG>(px);p.y=static_cast<LONG>(py);
    const float detents=static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam))/WHEEL_DELTA;
    const int64_t now=AndroDosUptimeNanos();int dx=0,dy=0;
    auto* target=pointer_target(entry,p.x,p.y,dx,dy);
    swipe(window,entry,GET_WHEEL_DELTA_WPARAM(wparam),horizontal,p.x-dx,p.y-dy);
    AndroDosInputSendMouse(target,8,0,now,now,static_cast<float>(p.x-dx),static_cast<float>(p.y-dy),horizontal?0:detents,horizontal?detents:0);  // ACTION_SCROLL
}
// WM_CHAR carries UTF-16 from the active Windows keyboard layout (Hebrew
// included); a surrogate pair arrives as two messages. Control characters
// (Backspace, Enter, Tab, Escape, Ctrl+letter) arrive as key events instead.
void typed_char(HWND window,wchar_t c) {
    auto* entry=entry_of(window);if(!entry)return;
    if(c<0x20 || c==0x7f)return;
    if(entry->swallow_char){entry->swallow_char=false;return;}  // its press was a key event
    if(c>=0xd800 && c<0xdc00){entry->high_surrogate=c;return;}
    if(c>=0xdc00 && c<0xe000) {
        if(!entry->high_surrogate)return;
        const wchar_t pair[2]={entry->high_surrogate,c};entry->high_surrogate=0;send_text(pair,2);return;
    }
    entry->high_surrogate=0;send_text(&c,1);
}
std::vector<WindowEntry>& windows_on_thread() {
    static std::vector<WindowEntry> windows;return windows;
}
WindowEntry* entry_of(HWND window) {
    for(auto& entry:windows_on_thread())if(entry.window==window)return &entry;
    return nullptr;
}
std::shared_ptr<LayerState> layer_of(HWND window){auto* entry=entry_of(window);return entry?entry->layer:nullptr;}
// Win32 mouse to Android touch: the left button is one finger (touchscreen
// source), in client pixels, which are the window's coordinates.
constexpr uint32_t kSourceTouchscreen=0x1002;constexpr int32_t kToolFinger=1;
void send_touch(HWND window,int32_t action,LPARAM position) {
    auto* entry=entry_of(window);if(!entry || !entry->input)return;
    float x=static_cast<float>(static_cast<short>(LOWORD(position))),y=static_cast<float>(static_cast<short>(HIWORD(position)));
    if(!on_picture(entry,x,y) && action==0)return;
    const int64_t now=AndroDosUptimeNanos();
    // A gesture stays with the window its down went to.
    if(action==0){entry->down_time=now;entry->pressed=true;entry->touch_target=pointer_target(entry,static_cast<int>(x),static_cast<int>(y),entry->touch_dx,entry->touch_dy);}
    else if(!entry->pressed)return;
    AndroDosInputSendPointer(entry->touch_target?entry->touch_target:entry->input,kSourceTouchscreen,action,0,0,kToolFinger,entry->down_time,now,x-entry->touch_dx,y-entry->touch_dy);
    if(action==1 || action==3){entry->pressed=false;entry->touch_target=nullptr;entry->touch_dx=entry->touch_dy=0;}
}
// The right button is a mouse's secondary button, with the events Android's
// input reader makes of it: a down and its button press, moves, the button's
// release and an up. Views open their context menu at it (a text's Cut, Copy
// and Paste).
void send_secondary(HWND window,int32_t action,LPARAM position) {
    auto* entry=entry_of(window);if(!entry || !entry->input)return;
    constexpr uint32_t kSourceMouse=0x2002;constexpr int32_t kToolMouse=3,kSecondary=2;
    float x=static_cast<float>(static_cast<short>(LOWORD(position))),y=static_cast<float>(static_cast<short>(HIWORD(position)));
    if(!on_picture(entry,x,y) && action==0)return;
    if(action==0){entry->down_time=AndroDosUptimeNanos();entry->secondary=true;}
    else if(!entry->secondary)return;
    if(action==0)entry->touch_target=pointer_target(entry,static_cast<int>(x),static_cast<int>(y),entry->touch_dx,entry->touch_dy);
    const auto send=[&](int32_t what,int32_t button,int32_t state){AndroDosInputSendPointer(entry->touch_target?entry->touch_target:entry->input,kSourceMouse,
        what,button,state,kToolMouse,entry->down_time,AndroDosUptimeNanos(),x-entry->touch_dx,y-entry->touch_dy);};
    if(action==1)send(12,kSecondary,0);  // ACTION_BUTTON_RELEASE
    send(action,0,action==0 || action==2?kSecondary:0);
    if(action==0)send(11,kSecondary,kSecondary);  // ACTION_BUTTON_PRESS
    if(action==1 || action==3){entry->secondary=false;entry->touch_target=nullptr;entry->touch_dx=entry->touch_dy=0;}
}
// The frame each window painted last, for readback comparisons; for a GPU
// window also its presenter record and how many presents it has queued.
struct Painted{HWND window;std::shared_ptr<const Frame> frame;AndroDosGpuWindow* gpu=nullptr;uint64_t queued=0;};
std::mutex painted_lock;std::vector<Painted> painted;
// Copies the layer's current frame to the device context (top-down 32-bit
// DIB rows); black before the first frame.
// Media milestone 3 (art/framework/MEDIA-HOST.md): the layers composed into a
// window besides its own buffer and its child windows. A SurfaceView gives
// its surface a layer below the window (setRelativeLayer to the window's
// layer, z < 0) and clears its rectangle of the window's buffer, so the
// video shows through; a colour layer (setColorLayer) fills its crop. Each
// layer's rectangle in the window comes from the positions, 2x2 matrices'
// scale and window crops of the layers from the window's layer down to it,
// and its destination frame (else its buffer's size; a frame drawn before its
// view's last change of size is fitted into it, never stretched); alpha multiplies down
// the chain; z-order is the first relative z-order to the window's layer on
// the way down, else the window's child's own.
struct Composed{std::shared_ptr<const Frame> frame;uint32_t color=0;float alpha=1;double left=0,top=0,width=0,height=0;bool wallpaper=false;
    double clip_left=-1e9,clip_top=-1e9,clip_right=1e9,clip_bottom=1e9;jint z=0;jint id=0;uint64_t frames=0;std::string name;
    // The z-order of each layer on the way down (the first: z): siblings are
    // ordered by their own z under their parent, as SurfaceFlinger does (a
    // SurfaceView's black background layer, Integer.MIN_VALUE under the
    // SurfaceView's layer, stays below its BLAST layer).
    std::vector<jint> z_path;
    bool settled=true;};  // its producer drew for the size asked for (androdos_fit::Follower)
// The wallpaper (HostCompositor.setWallpaper; guarded by compositor): the
// host's default wallpaper image, as the wallpaper window shows it on a device.
std::shared_ptr<const Frame> wallpaper_frame;
// The composed layers of a window's layer (compositor held), lowest first.
std::vector<Composed> composed_layers(const std::shared_ptr<LayerState>& root) {
    std::vector<Composed> out;const int64_t now=milliseconds();
    if(!root)return out;
    if(root->shows_wallpaper.load() && wallpaper_frame && root->buffer && root->buffer->width>0 && root->buffer->height>0) {
        // A window with FLAG_SHOW_WALLPAPER: WindowManager places the
        // wallpaper window below it; ImageWallpaper draws the image scaled to
        // cover the display, centred. It is the lowest layer, opaque, and the
        // window's own pixels are drawn over it.
        Composed c;c.frame=wallpaper_frame;c.wallpaper=true;c.name="wallpaper";c.frames=1;
        c.z=std::numeric_limits<jint>::min();c.z_path.push_back(c.z);
        const double W=root->buffer->width,H=root->buffer->height,w=wallpaper_frame->width,h=wallpaper_frame->height;
        const double scale=std::max(W/w,H/h);
        c.width=w*scale;c.height=h*scale;c.left=(W-c.width)/2;c.top=(H-c.height)/2;
        c.clip_left=0;c.clip_top=0;c.clip_right=W;c.clip_bottom=H;
        out.push_back(std::move(c));
    }
    for(auto& weak:layer_registry) {
        auto layer=weak.lock();if(!layer || layer==root)continue;
        const bool buffer=layer->buffer && !layer->buffer->pixels.empty();
        const bool color=!buffer && layer->color_set && (layer->flags&0x00020000);  // FX_SURFACE_EFFECT
        if(!buffer && !color)continue;
        std::vector<LayerState*> chain;bool reached=false;
        for(LayerState* l=layer.get();l && chain.size()<64;l=l->parent.get()){if(l==root.get()){reached=true;break;}chain.push_back(l);}
        if(!reached || chain.empty())continue;
        Composed c;bool hidden=false,z_set=false;double ox=0,oy=0,sx=1,sy=1;
        for(auto it=chain.rbegin();it!=chain.rend();++it) {
            LayerState* l=*it;
            if(l->state_flags&kHidden)hidden=true;
            ox+=l->x*sx;oy+=l->y*sy;
            // A layer's crop is in its own space, so its own scale applies to
            // it too (SurfaceFlinger). A SurfaceView with a buffer of another
            // size than the view crops to the buffer and scales the layer.
            sx*=l->matrix[0];sy*=l->matrix[3];c.alpha*=l->alpha;
            if(l->crop.set) {
                c.clip_left=std::max(c.clip_left,ox+l->crop.left*sx);c.clip_top=std::max(c.clip_top,oy+l->crop.top*sy);
                c.clip_right=std::min(c.clip_right,ox+l->crop.right*sx);c.clip_bottom=std::min(c.clip_bottom,oy+l->crop.bottom*sy);
            }
            if(!z_set && l->relative_set && l->relative.lock()==root){c.z=l->z;z_set=true;}
            c.z_path.push_back(l->z);
        }
        if(!z_set)c.z=chain.back()->z;
        c.z_path.front()=c.z;
        if(hidden || c.alpha<=0)continue;
        c.id=layer->id;c.frames=layer->frames;c.name=layer->name;
        if(buffer) {
            c.frame=layer->buffer;
            double w=c.frame->width,h=c.frame->height,dx=0,dy=0;
            if(layer->destination_set){dx=layer->destination[0];dy=layer->destination[1];w=layer->destination[2]-layer->destination[0];h=layer->destination[3]-layer->destination[1];}
            c.left=ox+dx*sx;c.top=oy+dy*sy;c.width=w*sx;c.height=h*sy;
            const auto wanted=wanted_size(*layer);c.settled=layer->follower.settled(wanted,now);
            if(layer->follower.stale(wanted) && c.width>0 && c.height>0) {
                const auto place=androdos_fit::fit(c.frame->width,c.frame->height,c.width,c.height);
                c.left+=place.left;c.top+=place.top;c.width=c.frame->width*place.scale;c.height=c.frame->height*place.scale;
            }
        } else {
            if(c.clip_right>=1e9 || c.clip_bottom>=1e9)continue;   // a colour layer without bounds
            c.left=c.clip_left;c.top=c.clip_top;c.width=c.clip_right-c.clip_left;c.height=c.clip_bottom-c.clip_top;
            auto unit=[](float v){return static_cast<uint32_t>(std::clamp(v,0.0f,1.0f)*255.0f+0.5f);};
            c.color=0xFF000000u|(unit(layer->color[0])<<16)|(unit(layer->color[1])<<8)|unit(layer->color[2]);
        }
        if(c.width<=0 || c.height<=0)continue;
        out.push_back(std::move(c));
    }
    std::stable_sort(out.begin(),out.end(),[](const Composed& a,const Composed& b){return a.z_path<b.z_path;});
    return out;
}
// Draws one composed layer into the window's canvas: its buffer scaled to
// its rectangle (nearest sample) or its colour, clipped, with its alpha;
// buffers are premultiplied BGRA (a decoder's pictures are opaque).
void draw_composed(std::vector<uint32_t>& canvas,int width,int height,const Composed& c) {
    const int x0=std::max(0,static_cast<int>(std::ceil(std::max(c.left,c.clip_left)))),y0=std::max(0,static_cast<int>(std::ceil(std::max(c.top,c.clip_top))));
    const int x1=std::min(width,static_cast<int>(std::ceil(std::min(c.left+c.width,c.clip_right))));
    const int y1=std::min(height,static_cast<int>(std::ceil(std::min(c.top+c.height,c.clip_bottom))));
    const uint32_t layer_alpha=static_cast<uint32_t>(std::clamp(c.alpha,0.0f,1.0f)*255.0f+0.5f);
    for(int y=y0;y<y1;++y) {
        uint32_t* row=canvas.data()+static_cast<size_t>(y)*width;
        const Frame* f=c.frame.get();
        const uint32_t* source=nullptr;
        if(f) {
            const int sy=std::clamp(static_cast<int>((y+0.5-c.top)*f->height/c.height),0,f->height-1);
            source=f->pixels.data()+static_cast<size_t>(sy)*f->width;
        }
        for(int x=x0;x<x1;++x) {
            uint32_t src=c.color;
            if(f){const int sx=std::clamp(static_cast<int>((x+0.5-c.left)*f->width/c.width),0,f->width-1);src=source[sx];}
            uint32_t alpha=(src>>24)*layer_alpha/255;
            if(alpha==255){row[x]=src;continue;}
            if(!alpha)continue;
            auto scaled=[&](int shift){return ((src>>shift)&0xFF)*layer_alpha/255;};
            const uint32_t inverse=255-alpha,dst=row[x];
            auto channel=[&](int shift){return std::min<uint32_t>(255,scaled(shift)+(((dst>>shift)&0xFF)*inverse+127)/255);};
            row[x]=0xFF000000u|(channel(16)<<16)|(channel(8)<<8)|channel(0);
        }
    }
}
// One stderr line per new frame of a composed buffer layer (the first 600):
// its rectangle and five samples of the composed result (20%/80% of its
// width and height, and its centre), for the media tests.
std::mutex composed_log_lock;std::vector<std::pair<jint,uint64_t>> composed_logged;std::atomic<int> composed_lines{0};
template<typename Sample> void log_composed_with(const Composed& c,Sample sample) {
    if(!c.frame || c.wallpaper)return;  // the wallpaper is no surface of the app's
    {
        std::lock_guard<std::mutex> hold(composed_log_lock);
        for(auto& entry:composed_logged)if(entry.first==c.id){if(entry.second==c.frames)return;entry.second=c.frames;goto log;}
        composed_logged.emplace_back(c.id,c.frames);
    }
log:
    if(composed_lines.fetch_add(1)>=600)return;
    char line[512];int at=std::snprintf(line,sizeof(line),"ANDRODOS_SURFACE_FRAME layer=%d frames=%llu size=%dx%d rect=%d,%d,%d,%d z=%d samples=",
        c.id,static_cast<unsigned long long>(c.frames),c.frame->width,c.frame->height,static_cast<int>(c.left),static_cast<int>(c.top),
        static_cast<int>(c.width),static_cast<int>(c.height),c.z);
    const double fx[5]={0.2,0.8,0.5,0.2,0.8},fy[5]={0.2,0.2,0.5,0.8,0.8};
    for(int i=0;i<5 && at>0 && at<static_cast<int>(sizeof(line))-16;++i) {
        const int x=static_cast<int>(c.left+c.width*fx[i]),y=static_cast<int>(c.top+c.height*fy[i]);
        at+=std::snprintf(line+at,sizeof(line)-at,"%s%06x",i?",":"",sample(x,y)&0xFFFFFFu);
    }
    std::fprintf(stderr,"%s\n",line);std::fflush(stderr);
}
void log_composed(const std::vector<uint32_t>& canvas,int width,int height,const Composed& c) {
    log_composed_with(c,[&](int x,int y)->uint32_t{return x>=0 && y>=0 && x<width && y<height?canvas[static_cast<size_t>(y)*width+x]:0;});
}
// The same line for a layer the presenter composes (present_shared): the
// samples are the layer's own pixels, which are the composed result where the
// window is transparent over it (a SurfaceView's hole).
void log_composed_layer(const Composed& c) {
    if(!c.frame || c.frame->pixels.empty())return;
    const Frame& f=*c.frame;
    // The buffer's pixel drawn there (draw_composed's nearest sample).
    log_composed_with(c,[&](int x,int y)->uint32_t{
        if(x<c.left || y<c.top || x>=c.left+c.width || y>=c.top+c.height)return 0;
        const int col=std::clamp(static_cast<int>((x+0.5-c.left)*f.width/c.width),0,f.width-1);
        const int row=std::clamp(static_cast<int>((y+0.5-c.top)*f.height/c.height),0,f.height-1);
        return f.pixels[static_cast<size_t>(row)*f.width+col];});
}
// One paint of a window: its frame, its own surfaces, its child windows
// (dialogs, popups) and where, and the canvas they are drawn on.
struct ShownChild{std::shared_ptr<const Frame> frame;int x,y;jint flags;float dim;};
struct Scene{std::shared_ptr<const Frame> frame;std::vector<Composed> surfaces;std::vector<ShownChild> shown;androdos_fit::Size canvas;};
// Whether two scenes have the same shapes: only what is in the pictures differs.
bool same_shapes(const Scene& a,const Scene& b) {
    if(!a.frame || !b.frame || a.frame->width!=b.frame->width || a.frame->height!=b.frame->height || a.surfaces.size()!=b.surfaces.size())return false;
    for(size_t i=0;i<a.surfaces.size();++i) {
        const Composed& p=a.surfaces[i];const Composed& q=b.surfaces[i];
        if(p.id!=q.id || p.left!=q.left || p.top!=q.top || p.width!=q.width || p.height!=q.height || !p.frame!=!q.frame ||
            (p.frame && (p.frame->width!=q.frame->width || p.frame->height!=q.frame->height)))return false;
    }
    return true;
}
constexpr UINT_PTR kChangeTimer=2;  // looks again while a change of size is under way
// What a paint of the window shows (WINDOW-HOST.md "A window's new size"):
// what the app has drawn, or, after a change of size and never longer than
// androdos_fit::Change says, the last whole picture, until the window's frame
// and its surfaces are all for the new size.
std::shared_ptr<const Scene> window_scene(HWND window) {
    auto live=std::make_shared<Scene>();auto* entry=entry_of(window);if(!entry)return live;
    RECT rect{};GetClientRect(window,&rect);const androdos_fit::Size client{static_cast<int>(rect.right),static_cast<int>(rect.bottom)};
    {
        std::lock_guard<std::mutex> hold(compositor);
        live->frame=entry->layer->buffer;live->surfaces=composed_layers(entry->layer);
        for(const auto& child:entry->children)
            if(child.layer->buffer && !(child.layer->state_flags&kHidden))live->shown.push_back({child.layer->buffer,child.x-child.inset_left,child.y-child.inset_top,child.flags,child.dim});
    }
    entry->holding=false;live->canvas=client;
    if(!live->frame)return live;
    const androdos_fit::Size frame{live->frame->width,live->frame->height};
    const bool changing=entry->change.active();
    bool drawn=frame==client;for(const auto& s:live->surfaces)drawn=drawn && s.settled;
    const auto show=entry->change.paint(drawn,entry->kept && same_shapes(*entry->kept,*live),entry->kept!=nullptr,milliseconds());
    if(show==androdos_fit::Change::kHeld){entry->holding=entry->held_once=true;entry->picture=entry->kept->canvas;return entry->kept;}
    if(changing && !entry->change.active()) {
        KillTimer(window,kChangeTimer);
        // An app that answered with a frame of another size than its window made itself smaller.
        if(entry->change.late() && frame!=client && frame!=entry->filled)entry->filled={};
        std::fprintf(stderr,"ANDRODOS_WINDOW_RESIZED=%dx%d from=%dx%d frame=%dx%d ms=%lld held=%d by=%s\n",client.width,client.height,entry->changed_from.width,entry->changed_from.height,
            frame.width,frame.height,static_cast<long long>(milliseconds()-entry->change.since()),entry->held_once?1:0,entry->change.late()?"limit":"drawn");std::fflush(stderr);
    }
    if(!entry->in_place)live->canvas=androdos_fit::canvas(frame,client,entry->filled,entry->change.active());
    if(frame==client)entry->filled=client;
    entry->picture=live->canvas;
    if(live->surfaces.empty())entry->kept.reset();else entry->kept=live;
    return live;
}
// Top-down 32-bit rows into the window with GDI: in place, or, if the canvas
// has another size than the client area, fitted into it, black beside it.
void put_picture(HWND window,HDC dc,const RECT& client,const uint32_t* pixels,int width,int height) {
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;
    info.bmiHeader.biHeight=-height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    const androdos_fit::Size picture{width,height},area{static_cast<int>(client.right),static_cast<int>(client.bottom)};
    auto* entry=entry_of(window);
    if(picture==area || area.empty()) {
        if(entry)entry->fitted={};
        SetDIBitsToDevice(dc,0,0,width,height,0,0,0,height,pixels,&info,DIB_RGB_COLORS);return;
    }
    const auto box=androdos_fit::box(picture,area);const RECT inside{box.left,box.top,box.left+box.width,box.top+box.height};
    const HBRUSH black=static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    for(const RECT& side:{RECT{0,0,client.right,inside.top},RECT{0,inside.bottom,client.right,client.bottom},
            RECT{0,inside.top,inside.left,inside.bottom},RECT{inside.right,inside.top,client.right,inside.bottom}})
        if(side.right>side.left && side.bottom>side.top)FillRect(dc,&side,black);
    const int mode=SetStretchBltMode(dc,HALFTONE);SetBrushOrgEx(dc,0,0,nullptr);
    StretchDIBits(dc,box.left,box.top,box.width,box.height,0,0,width,height,pixels,&info,DIB_RGB_COLORS,SRCCOPY);
    if(mode)SetStretchBltMode(dc,mode);
    if(!entry || (entry->fitted==picture && entry->fitted_in==area))return;
    entry->fitted=picture;entry->fitted_in=area;
    std::fprintf(stderr,"ANDRODOS_WINDOW_FIT=%dx%d in %dx%d at=%d,%d size=%dx%d by=gdi\n",width,height,area.width,area.height,box.left,box.top,box.width,box.height);std::fflush(stderr);
}
void paint_layer(HWND window,HDC dc,const Scene& scene,bool printing=false) {
    const auto& frame=scene.frame;const auto& surfaces=scene.surfaces;const auto& shown=scene.shown;
    // A GPU window's pixels are only those its swap chain presents: GDI
    // neither paints nor prints them.
    // After the presenter lost its device (A5 milestone 3) every window is
    // painted with GDI, as on the CPU path.
    auto* gpu_entry=entry_of(window);const auto* gpu=gpu_bridge.load();
    AndroDosGpuWindow* gpu_window=gpu && gpu_entry && !gpu->lost()?gpu_entry->gpu:nullptr;
    if(gpu_window && printing)return;
    {
        // Every paint of a GPU window with a frame queues exactly one present.
        const uint64_t queues=gpu_window && frame && !frame->pixels.empty()?1:0;
        std::lock_guard<std::mutex> hold(painted_lock);bool found=false;
        for(auto& entry:painted)if(entry.window==window){entry.frame=frame;entry.gpu=gpu_window;entry.queued+=queues;found=true;}
        if(!found)painted.push_back(Painted{window,frame,gpu_window,queues});
    }
    RECT client{};GetClientRect(window,&client);
    if(!frame || frame->pixels.empty()){if(!gpu_window)FillRect(dc,&client,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));return;}
    const int width=scene.canvas.width,height=scene.canvas.height;if(width<=0 || height<=0)return;
    // Child windows (dialogs, popups) are composited over the activity's
    // frame, in order: dim behind, then their premultiplied pixels. Until the
    // app draws at a new size, an uncovered part is the background.
    if(!shown.empty() || !surfaces.empty() || width!=frame->width || height!=frame->height) {
        // Layers below the window (a SurfaceView's) start from black, as
        // SurfaceFlinger's empty display; otherwise the window's background.
        const bool below=!surfaces.empty() && surfaces.front().z<0;
        std::vector<uint32_t> canvas(static_cast<size_t>(width)*height,below?0xFF000000u:0xFFFFFFFFu);
        for(const auto& s:surfaces)if(s.z<0)draw_composed(canvas,width,height,s);
        if(below) {
            // The window's premultiplied pixels over what is below it (the
            // SurfaceView cleared its rectangle to transparent).
            Composed window_frame;window_frame.frame=frame;window_frame.width=frame->width;window_frame.height=frame->height;
            draw_composed(canvas,width,height,window_frame);
        } else {
            for(int row=0;row<std::min<int>(frame->height,height);++row)
                std::copy_n(frame->pixels.data()+static_cast<size_t>(row)*frame->width,std::min<int>(frame->width,width),canvas.data()+static_cast<size_t>(row)*width);
        }
        for(const auto& s:surfaces)if(s.z>=0)draw_composed(canvas,width,height,s);
        for(const auto& s:surfaces)log_composed(canvas,width,height,s);
        for(const auto& child:shown) {
            if(child.flags&kFlagDimBehind) {
                const uint32_t keep=static_cast<uint32_t>(std::clamp(1.0f-child.dim,0.0f,1.0f)*256.0f);
                for(auto& px:canvas)px=(px&0xFF000000u)|((((px>>16)&0xFF)*keep>>8)<<16)|((((px>>8)&0xFF)*keep>>8)<<8)|(((px&0xFF)*keep)>>8);
            }
            const auto& f=*child.frame;
            for(int row=0;row<f.height;++row) {
                const int y=child.y+row;if(y<0 || y>=height)continue;
                for(int col=0;col<f.width;++col) {
                    const int x=child.x+col;if(x<0 || x>=width)continue;
                    const uint32_t src=f.pixels[static_cast<size_t>(row)*f.width+col];const uint32_t alpha=src>>24;
                    uint32_t& dst=canvas[static_cast<size_t>(y)*width+x];
                    if(alpha==255){dst=src;continue;}
                    if(!alpha)continue;
                    const uint32_t inverse=255-alpha;
                    auto channel=[&](int shift){return std::min<uint32_t>(255,((src>>shift)&0xFF)+(((dst>>shift)&0xFF)*inverse+127)/255);};
                    dst=0xFF000000u|(channel(16)<<16)|(channel(8)<<8)|channel(0);
                }
            }
        }
        if(gpu_window)gpu->present(gpu_window,canvas.data(),width,height,width*4);
        else put_picture(window,dc,client,canvas.data(),width,height);
        return;
    }
    if(gpu_window)gpu->present(gpu_window,frame->pixels.data(),width,height,width*4);
    else put_picture(window,dc,client,frame->pixels.data(),width,height);
}
// A6 frame stages: a paint of a frame not presented before is its
// presentation. GPU windows: compose is this paint (children composited, the
// frame copied to the presenter's queue); the presenter records the rest.
// GDI: the paint is the present (composite and copy to the window), then the
// desktop's next vertical blank.
thread_local int64_t painting_start_ns=0;
int present_painted(AndroDosGpuWindow* w,const uint32_t* pixels,int width,int height,int stride) {
    return gpu_module->present_frame(w,pixels,width,height,stride,painting_start_ns);
}
// A6 shared frames: a GPU window whose frame (or a child's) is a shared
// texture is composited by the presenter, as paint_layer composites on the
// CPU (white canvas of the scene's size, the frame, then each child after
// dimming what is below it), with no pixels read back. False: paint_layer
// paints it. A window with layers of its own (a SurfaceView's: an app's GL
// frames, a codec's pictures) is composed here too, as paint_layer composes
// it (draw_composed): the layers below the window over black, the window's
// frame over them, then the layers above it, each scaled, clipped and with
// its alpha by the presenter, so its shared frames are never read back.
bool present_shared(HWND window,WindowEntry* entry,const AndroDosGpuBridge& gpu,const Scene& scene,int64_t start) {
    const auto& frame=scene.frame;const auto& surfaces=scene.surfaces;const auto& shown=scene.shown;
    if(!frame || !gpu.present_layers || !entry || !entry->gpu)return false;
    bool shared=frame->gpu!=nullptr;for(const auto& child:shown)shared=shared || child.frame->gpu!=nullptr;
    if(!shared || (!frame->gpu && frame->pixels.empty()))return false;
    const int width=scene.canvas.width,height=scene.canvas.height;
    std::vector<AndroDosGpuLayer> layers;
    auto add=[&](const Frame& f,int x,int y,bool dim,float amount){layers.push_back({f.gpu,f.gpu?nullptr:f.pixels.data(),f.width,f.height,x,y,dim?1:0,amount});};
    auto add_surface=[&](const Composed& c) {
        AndroDosGpuLayer l{};
        if(c.frame) {
            add(*c.frame,static_cast<int>(std::lround(c.left)),static_cast<int>(std::lround(c.top)),false,0);l=layers.back();layers.pop_back();
            l.dst_left=static_cast<float>(c.left);l.dst_top=static_cast<float>(c.top);l.dst_width=static_cast<float>(c.width);l.dst_height=static_cast<float>(c.height);
        } else {
            l.width=1;l.height=1;l.has_color=1;l.color=c.color;   // its clip is its rectangle (composed_layers)
        }
        l.alpha=c.alpha;
        if(c.clip_left>-1e8 || c.clip_top>-1e8 || c.clip_right<1e8 || c.clip_bottom<1e8) {
            l.clip_set=1;
            l.clip_left=static_cast<float>(std::clamp(c.clip_left,0.0,static_cast<double>(width)));l.clip_top=static_cast<float>(std::clamp(c.clip_top,0.0,static_cast<double>(height)));
            l.clip_right=static_cast<float>(std::clamp(c.clip_right,0.0,static_cast<double>(width)));l.clip_bottom=static_cast<float>(std::clamp(c.clip_bottom,0.0,static_cast<double>(height)));
        }
        layers.push_back(l);
    };
    if(!surfaces.empty() && surfaces.front().z<0) {
        // As SurfaceFlinger's empty display (paint_layer starts from black).
        AndroDosGpuLayer black{};black.width=1;black.height=1;black.has_color=1;black.color=0xFF000000u;
        layers.push_back(black);
    }
    for(const auto& c:surfaces)if(c.z<0)add_surface(c);
    add(*frame,0,0,false,0);
    for(const auto& c:surfaces)if(c.z>=0)add_surface(c);
    for(const auto& child:shown)if(child.frame->gpu || !child.frame->pixels.empty())add(*child.frame,child.x,child.y,(child.flags&kFlagDimBehind)!=0,child.dim);
    if(!gpu.present_layers(entry->gpu,layers.data(),static_cast<int>(layers.size()),width,height,start)) {
        static std::atomic<int> logged{0};
        if(!surfaces.empty() && logged.fetch_add(1)<4){std::fprintf(stderr,"ANDRODOS_GPU_COMPOSE=refused layers=%zu surfaces=%zu\n",layers.size(),surfaces.size());std::fflush(stderr);}
        return false;
    }
    for(const auto& c:surfaces)log_composed_layer(c);
    // As paint_layer records a GPU window's present (readWindow waits for it).
    std::lock_guard<std::mutex> hold(painted_lock);bool found=false;
    for(auto& p:painted)if(p.window==window){p.frame=frame;p.gpu=entry->gpu;p.queued+=1;found=true;}
    if(!found)painted.push_back(Painted{window,frame,entry->gpu,1});
    return true;
}
// Before paint_layer: the pixels of shared frames it composites or paints
// with GDI (a window painted with GDI after a device loss, or composited on
// the CPU).
void read_scene(const Scene& scene) {
    if(scene.frame)cpu_pixels(*scene.frame,AndroDosReadCompose);
    for(const auto& child:scene.shown)cpu_pixels(*child.frame,AndroDosReadCompose);
}
void timed_paint(HWND window,HDC dc) {
    const auto scene=window_scene(window);const auto& frame=scene->frame;
    const bool first=frame && !frame->presented && frame->start_ns>0;
    auto* entry=entry_of(window);const auto* gpu=gpu_bridge.load();
    const bool on_gpu=gpu && entry && entry->gpu && !gpu->lost();
    if(on_gpu && entry->holding) {
        // The held picture is on the screen already, for this client area.
        const androdos_fit::Size client{entry->client_width,entry->client_height};
        if(entry->held_in==client)return;
        entry->held_in=client;
    } else if(entry)entry->held_in={};
    painting_start_ns=first?frame->start_ns:0;
    const int64_t begin=androdos_frame::now_ns();
    if(!(on_gpu && present_shared(window,entry,*gpu,*scene,painting_start_ns))){read_scene(*scene);paint_layer(window,dc,*scene);}
    const int64_t end=androdos_frame::now_ns();painting_start_ns=0;
    if(!first)return;
    frame->presented=true;
    if(on_gpu){record_stage(AndroDosStageCompose,end-begin);return;}
    record_stage(AndroDosStagePresent,end-begin);record_stage(AndroDosStageTotal,end-frame->start_ns);
    if(const int64_t vblank=androdos_frame::next_vblank_ns(end)) {
        record_stage(AndroDosStageDisplay,vblank-end);record_stage(AndroDosStageToScreen,vblank-frame->start_ns);
    }
}
// WM_SIZE. The window's picture for the new client area is on the screen before
// Windows goes on: until then the desktop stretches the one before it (and when
// a window only gets smaller, nothing else asks for a paint).
constexpr int kPresentWaitMs=100;
void window_sized(HWND window,int width,int height) {
    auto* entry=entry_of(window);if(!entry || width<=0 || height<=0)return;
    const androdos_fit::Size before{entry->client_width,entry->client_height},now{width,height};
    if(before==now)return;
    const bool seen=entry->painted && IsWindowVisible(window);
    // While the user drags an edge, content without surfaces of its own stays
    // where it is, and the edge uncovers or covers it.
    entry->in_place=entry->dragging && !entry->kept && !own_positioning && !IsZoomed(window);
    if(seen && !entry->filled.empty() && !entry->change.active()) {
        entry->change.begin(milliseconds());entry->changed_from=before;entry->held_once=false;
        SetTimer(window,kChangeTimer,50,nullptr);
    }
    client_resized(window,width,height);
    if(!seen)return;
    RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_NOCHILDREN);
    const auto* gpu=gpu_bridge.load();entry=entry_of(window);
    if(gpu && entry && entry->gpu && !gpu->lost())gpu->wait_presented(entry->gpu,kPresentWaitMs);
}
// The pages of the window's WebViews live in child windows (art/framework/webview/bridge), on this
// thread. An activity that another one covers is stopped and its window destroyed, but its WebView
// stays: each host leaves the window before Windows destroys it with its children. The message
// is the bridge's kParkMessage.
void release_web_views(HWND window) {
    std::vector<HWND> hosts;
    for(HWND child=GetWindow(window,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)) {
        wchar_t name[32]{};
        if(GetClassNameW(child,name,32) && !std::wcscmp(name,L"AndroDosWebViewHost"))hosts.push_back(child);
    }
    for(HWND host:hosts)SendMessageW(host,WM_APP+41,0,0);
}
// An app in the background (art/framework/BACKGROUND-HOST.md) has no window on the screen, whatever its
// layers do. Its windows stay, hidden, as those of a minimised app do, and come back as they were, in front:
// the engine let this process take the foreground when the user opened the app. If none is left, the
// next one comes where the last one was.
std::atomic<bool> comes_forward{false};
bool was_maximized=false;  // window thread
void leave_screen(void*) {
    std::vector<HWND> shown;
    for(auto& entry:windows_on_thread()) {
        androdos_bar::close(entry.full_screen_bar);
        if(IsWindowVisible(entry.window))shown.push_back(entry.window);
    }
    OwnPositioning own;
    for(HWND window:shown) {
        WINDOWPLACEMENT placement{};placement.length=sizeof(placement);
        was_maximized=IsZoomed(window) || (IsIconic(window) && GetWindowPlacement(window,&placement) && (placement.flags&WPF_RESTORETOMAXIMIZED));
        RECT outer{};
        if(!was_maximized && !IsIconic(window) && GetWindowRect(window,&outer)) {
            std::lock_guard<std::mutex> hold(plan_lock);
            if(!window_plan.fullscreen){window_plan.placed=true;window_plan.x=outer.left;window_plan.y=outer.top;}
        }
        ShowWindow(window,SW_HIDE);
    }
}
bool layer_shown(HWND window) {
    auto layer=layer_of(window);if(!layer)return false;
    std::lock_guard<std::mutex> hold(compositor);return !(layer->state_flags&kHidden) && layer->buffer;
}
void return_to_screen(void*) {
    std::vector<HWND> windows;
    for(const auto& entry:windows_on_thread())if(!IsWindowVisible(entry.window) && layer_shown(entry.window))windows.push_back(entry.window);
    OwnPositioning own;
    for(HWND window:windows)ShowWindow(window,IsIconic(window)?SW_RESTORE:IsZoomed(window)?SW_SHOWMAXIMIZED:SW_SHOW);
    if(!windows.empty() && comes_forward.exchange(false))SetForegroundWindow(windows.back());
    report_away(false);  // the host knows; the next time is told again
}
bool show_returning(HWND window) {
    if(!comes_forward.exchange(false))return false;
    ShowWindow(window,was_maximized?SW_SHOWMAXIMIZED:SW_SHOWNORMAL);SetForegroundWindow(window);
    return true;
}
LRESULT CALLBACK window_procedure(HWND window,UINT message,WPARAM wparam,LPARAM lparam) {
    switch(message) {
    case kFrameMessage:{
        // Shown while the layer is shown and has a buffer (the window manager
        // shows the layer once the window has drawn), hidden otherwise.
        const int place=task_place.load();
        const bool visible=place!=kTaskHidden && layer_shown(window);
        OwnPositioning own;  // showing is not a move
        if(visible && !IsWindowVisible(window)) {
            if(place==kTaskMinimized)ShowWindow(window,SW_SHOWMINNOACTIVE);
            else if(!show_returning(window))ShowWindow(window,SW_SHOWNOACTIVATE);
            // A system app's screen (UIDs below the apps' 10600, engine/src/sandbox.cpp): the app that
            // opened it allowed it to come forward (HostDesktop.allowForeground). Else Windows refuses.
            if(AndroDosAppUid()>=10500 && AndroDosAppUid()<10600)SetForegroundWindow(window);
        }
        if(!visible && IsWindowVisible(window))ShowWindow(window,SW_HIDE);
        InvalidateRect(window,nullptr,FALSE);return 0;}
    // The window keeps the display size even where the desktop is smaller.
    case WM_GETMINMAXINFO:{
        auto* info=reinterpret_cast<MINMAXINFO*>(lparam);auto layer=layer_of(window);
        if(layer) {
            const RECT bounds=outer_rect(window,layer->width,layer->height,window_dpi(window));
            info->ptMaxTrackSize.x=std::max<LONG>(info->ptMaxTrackSize.x,bounds.right-bounds.left);
            info->ptMaxTrackSize.y=std::max<LONG>(info->ptMaxTrackSize.y,bounds.bottom-bounds.top);
        }
        return 0;}
    case WM_CHAR:typed_char(window,static_cast<wchar_t>(wparam));return 0;
    // Alt with an arrow, the mouse's side buttons and a keyboard's or touchpad's own Back and Forward, as in Windows programs.
    case WM_SYSKEYDOWN:
        if((wparam==VK_LEFT || wparam==VK_RIGHT) && ((lparam>>29)&1)){if(!((lparam>>30)&1))send_navigation(window,wparam==VK_RIGHT);return 0;}
        if(opens_bar(window,wparam))return 0;
        send_key(window,true,wparam,lparam);break;
    case WM_XBUTTONDOWN:return TRUE;
    case WM_XBUTTONUP:send_navigation(window,GET_XBUTTON_WPARAM(wparam)==XBUTTON2);return TRUE;
    case WM_APPCOMMAND:
        if(GET_APPCOMMAND_LPARAM(lparam)==APPCOMMAND_BROWSER_BACKWARD || GET_APPCOMMAND_LPARAM(lparam)==APPCOMMAND_BROWSER_FORWARD){
            send_navigation(window,GET_APPCOMMAND_LPARAM(lparam)==APPCOMMAND_BROWSER_FORWARD);return TRUE;}
        break;
    // The volume and media keys are Windows' own: DefWindowProc makes a WM_APPCOMMAND of them, which goes on to the shell and
    // so to the player that played last (Windows 10 has no other way for them; Windows 11 takes them before any window).
    case WM_KEYDOWN:if(windows_key(wparam))break;if(!opens_bar(window,wparam))send_key(window,true,wparam,lparam);return 0;
    case WM_KEYUP:case WM_SYSKEYUP:if(windows_key(wparam))break;if(message==WM_SYSKEYUP && (wparam==VK_LEFT || wparam==VK_RIGHT) && ((lparam>>29)&1))return 0;send_key(window,false,wparam,lparam);if(message==WM_SYSKEYUP)break;return 0;
    // Desktop focus is the window's input focus (the dispatcher's FocusEvent).
    case WM_SETFOCUS:{
        std::fprintf(stderr,"ANDRODOS_FOCUS=desktop %p focused=%p\n",static_cast<void*>(window),static_cast<void*>(wm_focused));std::fflush(stderr);
        if(!wm_focused)wm_focused=window;
        if(auto* entry=entry_of(wm_focused))AndroDosInputSendFocus(focused_input(entry),true);
        return 0;}
    case WM_KILLFOCUS:{
        // Focus moving between the app's own windows keeps it in the app.
        HWND next=reinterpret_cast<HWND>(wparam);
        if(next && entry_of(next))return 0;
        if(window==wm_focused)if(auto* entry=entry_of(window))AndroDosInputSendFocus(focused_input(entry),false);
        return 0;}
    case kAddChildMessage:{
        auto* entry=entry_of(window);auto* request=reinterpret_cast<ChildRequest*>(lparam);if(!entry || !request)return 0;
        entry->children.push_back(Child{request->layer,request->input,request->x,request->y,request->width,request->height,
            request->inset_left,request->inset_top,request->flags,request->dim,false});
        request->input=nullptr;request->layer->host=window;InvalidateRect(window,nullptr,FALSE);return 1;}
    case kRemoveChildMessage:{
        auto* entry=entry_of(window);if(!entry)return 0;
        for(auto it=entry->children.begin();it!=entry->children.end();++it)if(it->layer.get()==reinterpret_cast<LayerState*>(lparam)) {
            const bool focused=it->focused;
            if(entry->touch_target==it->input){entry->touch_target=nullptr;entry->pressed=entry->secondary=false;}
            it->layer->host=nullptr;AndroDosInputTargetRelease(it->input);entry->children.erase(it);
            if(focused && window==wm_focused)AndroDosInputSendFocus(focused_input(entry),true);
            InvalidateRect(window,nullptr,FALSE);return 1;
        }
        return 0;}
    case kMoveChildMessage:{
        auto* entry=entry_of(window);auto* request=reinterpret_cast<ChildRequest*>(lparam);if(!entry || !request)return 0;
        for(auto& child:entry->children)if(child.layer==request->layer){child.x=request->x;child.y=request->y;child.width=request->width;child.height=request->height;
            child.inset_left=request->inset_left;child.inset_top=request->inset_top;InvalidateRect(window,nullptr,FALSE);return 1;}
        return 0;}
    case kChildFocusMessage:{
        // The window manager focuses a child (the top window): it gets the
        // input focus and the activity's window loses it, and back.
        auto* entry=entry_of(window);if(!entry)return 0;
        for(auto& child:entry->children)if(child.layer.get()==reinterpret_cast<LayerState*>(lparam)) {
            if(child.focused==(wparam!=0))return 1;
            // Input focus events only for the focused window's children.
            const bool active=!wm_focused || window==wm_focused;
            if(wparam){if(active)AndroDosInputSendFocus(focused_input(entry),false);child.focused=true;if(active)AndroDosInputSendFocus(child.input,true);}
            else{child.focused=false;if(active){AndroDosInputSendFocus(child.input,false);AndroDosInputSendFocus(focused_input(entry),true);}}
            return 1;
        }
        return 0;}
    case WM_LBUTTONDOWN:if(auto* entry=entry_of(window);entry && entry->secondary)return 0;hover_exit(window);SetCapture(window);send_touch(window,0,lparam);return 0;
    case WM_MOUSEMOVE:if(wparam&MK_LBUTTON)send_touch(window,2,lparam);else if(wparam&MK_RBUTTON)send_secondary(window,2,lparam);else hover_move(window,lparam);return 0;
    case WM_LBUTTONUP:send_touch(window,1,lparam);if(GetCapture()==window)ReleaseCapture();return 0;
    case WM_RBUTTONDOWN:if(auto* entry=entry_of(window);entry && entry->pressed)return 0;hover_exit(window);SetCapture(window);send_secondary(window,0,lparam);return 0;
    case WM_RBUTTONUP:send_secondary(window,1,lparam);if(auto* entry=entry_of(window);GetCapture()==window && !(entry && entry->pressed))ReleaseCapture();return 0;
    case WM_CAPTURECHANGED:if(auto* entry=entry_of(window)){if(entry->pressed)send_touch(window,3,0);if(entry->secondary)send_secondary(window,3,0);}return 0;
    case WM_PAINT:{PAINTSTRUCT paint{};HDC dc=BeginPaint(window,&paint);if(dc)timed_paint(window,dc);EndPaint(window,&paint);
        repaint_whole(window,paint.rcPaint);
        if(auto* entry=entry_of(window);entry && !entry->painted){entry->painted=true;back_button_later(window,true);full_screen_painted(window);}
        return 0;}
    case WM_PRINTCLIENT:{const auto scene=window_scene(window);read_scene(*scene);paint_layer(window,reinterpret_cast<HDC>(wparam),*scene,true);return 0;}
    case WM_TIMER:
        if(wparam==kChangeTimer) {
            auto* entry=entry_of(window);
            if(!entry || !entry->change.active() || milliseconds()-entry->change.since()>2*androdos_fit::Change::kLimitMs)KillTimer(window,kChangeTimer);
            InvalidateRect(window,nullptr,FALSE);return 0;
        }
        if(wparam!=kWholePaintTimer)break;
        KillTimer(window,kWholePaintTimer);InvalidateRect(window,nullptr,FALSE);return 0;
    case WM_ERASEBKGND:return 1;
    // Alt or F10 alone, or with a letter, opens the menu of a title bar; there is none in full screen, and
    // a game's keys must not stop it. Alt+Space does.
    case WM_SYSCOMMAND:if((wparam&0xfff0)==SC_KEYMENU && lparam!=VK_SPACE && is_full_screen(window))return 0;
        break;
    case WM_CLOSE:request_close();return 0;  // the window goes when the activity is destroyed
    case WM_MOUSELEAVE:hover_exit(window);return 0;
    case WM_SIZE:
        if(wparam!=SIZE_MINIMIZED)window_sized(window,LOWORD(lparam),HIWORD(lparam));
        task_sized(window,wparam==SIZE_MINIMIZED);return 0;
    case kTaskMessage:follow_task(window,wparam!=0);return 0;
    // A move or size the window thread did not make itself (the user's, or
    // another program's SetWindowPos) is the user's placement.
    case WM_WINDOWPOSCHANGED:{
        const auto* position=reinterpret_cast<const WINDOWPOS*>(lparam);
        if(!own_positioning && position && (position->flags&(SWP_NOMOVE|SWP_NOSIZE))!=(SWP_NOMOVE|SWP_NOSIZE))
            if(auto* entry=entry_of(window))entry->user_placed=true;
        const LRESULT result=DefWindowProcW(window,message,wparam,lparam);  // sends WM_SIZE and WM_MOVE
        back_button_changed(window,false);back_button_later(window,false);
        return result;}
    // What the title bar's Back button is drawn from: whether the window is
    // active, its title and style, and the colours of the desktop.
    case WM_NCACTIVATE:{
        const LRESULT result=DefWindowProcW(window,message,wparam,lparam);
        if(auto* entry=entry_of(window)){androdos_back::set_active(entry->back_button,wparam!=0);androdos_bar::set_active(entry->full_screen_bar,wparam!=0);}
        return result;}
    case WM_SETTEXT:case WM_STYLECHANGED:case WM_SETTINGCHANGE:case WM_THEMECHANGED:case WM_SYSCOLORCHANGE:
    case 0x0320 /*WM_DWMCOLORIZATIONCOLORCHANGED*/:back_button_later(window,true);break;
    case kBackButtonMessage:if(auto* entry=entry_of(window)) {
            const bool restyle=entry->back_restyle;entry->back_pending=entry->back_restyle=false;back_button_changed(window,restyle);}
        return 0;
    case WM_ENTERSIZEMOVE:if(auto* entry=entry_of(window))entry->dragging=true;return 0;
    case WM_EXITSIZEMOVE:if(auto* entry=entry_of(window))entry->dragging=false;
        report_placement(window,"moved");return 0;
    case WM_MOUSEWHEEL:wheel(window,wparam,lparam,false);return 0;
    case WM_MOUSEHWHEEL:wheel(window,wparam,lparam,true);return 0;
    case kNavigateMessage:send_navigation(window,wparam!=0);return 0;
    case kDestroyMessage:release_web_views(window);DestroyWindow(window);return 0;
    case WM_DESTROY:
        report_placement(window,"closed");
        // The presenter releases the window's EGL surface while the HWND exists.
        if(auto* entry=entry_of(window);entry && entry->gpu) {
            {std::lock_guard<std::mutex> hold(painted_lock);for(auto& p:painted)if(p.window==window)p.gpu=nullptr;}
            gpu_bridge.load()->destroy(entry->gpu);entry->gpu=nullptr;
        }
        break;
    case kFocusMessage:{
        // The window manager focuses its top window (or takes focus away):
        // the previously focused window loses input focus first.
        auto* entry=entry_of(window);if(!entry)return 0;
        std::fprintf(stderr,"ANDRODOS_FOCUS=window %p %s previous=%p\n",static_cast<void*>(window),wparam?"focused":"unfocused",static_cast<void*>(wm_focused));std::fflush(stderr);
        if(wparam) {
            if(wm_focused && wm_focused!=window)if(auto* previous=entry_of(wm_focused))AndroDosInputSendFocus(focused_input(previous),false);
            wm_focused=window;
            // Keep the desktop's focus on the focused window when the app has it.
            // (WM_SETFOCUS then reports the focus.)
            HWND desktop=GetFocus();
            if(desktop && desktop!=window && entry_of(desktop) && SetFocus(window) && GetFocus()==window)return 1;
            return AndroDosInputSendFocus(focused_input(entry),true)?1:0;
        }
        if(wm_focused==window)wm_focused=nullptr;
        return AndroDosInputSendFocus(focused_input(entry),false)?1:0;}
    case kCountsMessage:if(auto* entry=entry_of(window))AndroDosInputCounts(entry->input,reinterpret_cast<uint64_t*>(lparam));return 0;
    case kIdentityMessage:return apply_identity(window,*reinterpret_cast<const IdentityRequest*>(lparam))?1:0;
    // Per-monitor DPI (v2): the window moved to a monitor with another DPI
    // (or the monitor's scale changed); lparam is the size Windows suggests.
    case WM_DPICHANGED:dpi_changed(window,HIWORD(wparam),reinterpret_cast<const RECT*>(lparam));back_button_later(window,true);return 0;
    // A new window: the monitor Windows placed it on may have another DPI
    // than the display the app laid it out for.
    case kDpiCheckMessage:dpi_changed(window,window_dpi(window),nullptr);return 0;
    case kChildOriginMessage:{
        auto* entry=entry_of(window);auto* origin=reinterpret_cast<POINT*>(wparam);if(!entry || !origin)return 0;
        for(const auto& child:entry->children)if(child.layer.get()==reinterpret_cast<LayerState*>(lparam)){origin->x=child.x;origin->y=child.y;return 1;}
        return 0;}
    case WM_NCDESTROY:{
        auto& windows=windows_on_thread();
        if(wm_focused==window) {
            // The window manager focuses the next top window: the app's
            // topmost visible window in the desktop's Z order.
            wm_focused=nullptr;
            for(HWND next=GetWindow(window,GW_HWNDFIRST);next;next=GetWindow(next,GW_HWNDNEXT))
                if(next!=window && IsWindowVisible(next) && entry_of(next)){wm_focused=next;break;}
            if(wm_focused)if(auto* next=entry_of(wm_focused))AndroDosInputSendFocus(focused_input(next),true);
        }
        for(auto it=windows.begin();it!=windows.end();++it)if(it->window==window){
            HWND expected=window;it->layer->window.compare_exchange_strong(expected,nullptr);
            for(auto& child:it->children){child.layer->host=nullptr;AndroDosInputTargetRelease(child.input);}
            it->children.clear();
            {std::lock_guard<std::mutex> hold(painted_lock);
             for(auto p=painted.begin();p!=painted.end();++p)if(p->window==window){painted.erase(p);break;}}
            if(it->big_icon)DestroyIcon(it->big_icon);
            if(it->small_icon)DestroyIcon(it->small_icon);
            AndroDosInputTargetRelease(it->input);windows.erase(it);live_windows.fetch_sub(1);break;}
        break;}
    }
    return DefWindowProcW(window,message,wparam,lparam);
}
DWORD WINAPI window_thread_main(void*) {
    MSG message{};PeekMessageW(&message,nullptr,WM_USER,WM_USER,PM_NOREMOVE);  // create the queue
    // The windows are per-monitor DPI aware (v2): drawn in physical pixels at
    // the display density, told when they move to a monitor with another DPI
    // (WM_DPICHANGED), never stretched by the desktop. The thread is a
    // single-threaded COM apartment (the shell's window properties; WebView2).
    const auto& api=desktop_api();
    if(api.set_thread_awareness)api.set_thread_awareness(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const bool com=api.com_initialize && SUCCEEDED(api.com_initialize(nullptr,COINIT_APARTMENTTHREADED));
    WNDCLASSEXW type{};type.cbSize=sizeof(type);type.lpfnWndProc=window_procedure;type.hInstance=GetModuleHandleW(nullptr);
    type.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));type.lpszClassName=kWindowClass;
    const bool registered=RegisterClassExW(&type)!=0;
    SetEvent(window_thread.ready);
    while(GetMessageW(&message,nullptr,0,0)>0) {
        if(!message.hwnd && message.message==kCreateMessage) {
            auto* request=reinterpret_cast<CreateRequest*>(message.lParam);
            if(registered) {
                RECT bounds{0,0,request->layer->width,request->layer->height};
                // Resizable: sizes reach the app as IWindow.resized; full
                // screen: borderless over the monitor (Alt+F4 closes it).
                const WindowPlan plan=current_plan();
                const DWORD style=plan.fullscreen?kFullScreenStyle:WS_OVERLAPPEDWINDOW;
                const UINT laid_out=display_dpi.load();
                if(api.adjust_for_dpi)api.adjust_for_dpi(&bounds,style,FALSE,0,laid_out);else AdjustWindowRectEx(&bounds,style,FALSE,0);
                OwnPositioning own;
                HWND window=CreateWindowExW(0,kWindowClass,request->title.c_str(),style,plan.placed?plan.x:CW_USEDEFAULT,plan.placed?plan.y:CW_USEDEFAULT,
                    bounds.right-bounds.left,bounds.bottom-bounds.top,nullptr,nullptr,type.hInstance,nullptr);
                if(window) {
                    windows_on_thread().push_back(WindowEntry{window,request->layer,request->input});request->input=nullptr;
                    windows_on_thread().back().client_width=request->layer->width;windows_on_thread().back().client_height=request->layer->height;
                    windows_on_thread().back().dpi=laid_out;
                    // The app's own taskbar button, set before the window is shown.
                    const bool identity=set_window_string(window,kAppUserModelId,request->app_id);
                    std::fprintf(stderr,"ANDRODOS_WINDOW_APP_ID window=%p app_user_model_id=%s set=%d\n",static_cast<void*>(window),
                        escaped(utf8(request->app_id)).c_str(),identity?1:0);std::fflush(stderr);
                    request->layer->window=window;live_windows.fetch_add(1);request->window=window;
                    if(const auto* gpu=gpu_bridge.load()) {
                        windows_on_thread().back().gpu=gpu->create(window);
                        std::fprintf(stderr,"ANDRODOS_GPU_WINDOW=%s\n",windows_on_thread().back().gpu?"egl-surface-requested":"cpu-fallback");std::fflush(stderr);
                    }
                    // The client area is the display size even on a smaller desktop.
                    const RECT outer=outer_rect(window,request->layer->width,request->layer->height,laid_out);
                    SetWindowPos(window,nullptr,0,0,outer.right-outer.left,outer.bottom-outer.top,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
                    PostMessageW(window,kDpiCheckMessage,0,0);
                }
            }
            SetEvent(request->done);continue;
        }
        if(!message.hwnd && message.message==kRunMessage) {
            reinterpret_cast<void (*)(void*)>(message.wParam)(reinterpret_cast<void*>(message.lParam));continue;
        }
        TranslateMessage(&message);DispatchMessageW(&message);
    }
    // Shutdown: destroy whatever is left (each WM_NCDESTROY unregisters it).
    while(!windows_on_thread().empty())DestroyWindow(windows_on_thread().back().window);
    if(registered)UnregisterClassW(kWindowClass,type.hInstance);
    androdos_back::unregister();androdos_bar::unregister();
    if(com && api.com_uninitialize)api.com_uninitialize();
    return 0;
}
bool start_window_thread() {
    std::lock_guard<std::mutex> hold(window_lock);
    if(window_thread.thread)return true;
    window_thread.ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);if(!window_thread.ready)return false;
    window_thread.thread=CreateThread(nullptr,0,window_thread_main,nullptr,0,&window_thread.id);
    if(!window_thread.thread){CloseHandle(window_thread.ready);window_thread.ready=nullptr;return false;}
    WaitForSingleObject(window_thread.ready,INFINITE);return true;
}
Layer* layer_from_java(JNIEnv* env,jobject surface_control) {
    if(!surface_control){throw_new(env,"java/lang/NullPointerException","layer");return nullptr;}
    auto* layer=as<Layer>(env->GetLongField(surface_control,surface_control_native),kLayer);
    if(!layer)throw_new(env,"java/lang/IllegalArgumentException","Unknown SurfaceControl");
    return layer;
}
std::wstring java_string(JNIEnv* env,jstring value) {
    std::wstring out;if(!value)return out;
    const jchar* text=env->GetStringChars(value,nullptr);
    if(text){out.assign(reinterpret_cast<const wchar_t*>(text),env->GetStringLength(value));env->ReleaseStringChars(value,text);}
    return out;
}
// The app's taskbar identity: "AndroDos.App." and the app id run-app was
// given (the name of its AppContainer profile), else the package name. Only
// letters, digits, '.' and '_' (an AppUserModelID has at most 128 characters).
std::wstring app_user_model_id(const std::wstring& package) {
    auto valid=[](const std::wstring& id) {
        if(id.empty() || id.size()>100)return false;
        for(wchar_t c:id)if(!((c>=L'a' && c<=L'z') || (c>=L'A' && c<=L'Z') || (c>=L'0' && c<=L'9') || c==L'.' || c==L'_'))return false;
        return true;
    };
    wchar_t buffer[128]{};const DWORD length=GetEnvironmentVariableW(L"ANDRODOS_APP_ID",buffer,128);
    const std::wstring app_id=length>0 && length<128?std::wstring(buffer,length):std::wstring();
    if(valid(app_id))return L"AndroDos.App."+app_id;
    return valid(package)?L"AndroDos.App."+package:std::wstring();
}
// HostCompositor.present: give a window layer its desktop window; input in
// the window goes to the server end of the window's input channel. The
// window belongs to the app's taskbar button (app_user_model_id).
jboolean compositor_present(JNIEnv* env,jclass,jobject surface_control,jstring title,jstring package,jobject server_channel) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return JNI_FALSE;
    if(layer->state->window.load())return JNI_TRUE;
    if(layer->state->width<=0 || layer->state->height<=0 || layer->state->width>16384 || layer->state->height>16384){throw_new(env,"java/lang/IllegalArgumentException","Window size");return JNI_FALSE;}
    if(!start_window_thread()){throw_new(env,"java/lang/IllegalStateException","No window thread");return JNI_FALSE;}
    CreateRequest request;request.layer=layer->state;
    request.title=java_string(env,title);request.app_id=app_user_model_id(java_string(env,package));
    if(server_channel && !(request.input=AndroDosInputTargetFromChannel(env,server_channel))){throw_new(env,"java/lang/IllegalArgumentException","Not the server end of an input channel");return JNI_FALSE;}
    request.done=CreateEventW(nullptr,TRUE,FALSE,nullptr);if(!request.done){AndroDosInputTargetRelease(request.input);throw_new(env,"java/lang/OutOfMemoryError","event");return JNI_FALSE;}
    const bool posted=PostThreadMessageW(window_thread.id,kCreateMessage,0,reinterpret_cast<LPARAM>(&request))!=FALSE;
    if(posted)WaitForSingleObject(request.done,INFINITE);
    CloseHandle(request.done);
    AndroDosInputTargetRelease(request.input);  // not taken by a window
    return posted && request.window ? JNI_TRUE : JNI_FALSE;
}
// HostCompositor.setIdentity: the window manager names the window (the
// activity's label) and gives it the launcher icon, ARGB rows of bigSize and
// smallSize pixels (iconSizes), for the title bar and the taskbar.
jboolean compositor_set_identity(JNIEnv* env,jclass,jobject surface_control,jstring title,jintArray big,jint big_size,jintArray small,jint small_size) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return JNI_FALSE;
    HWND window=layer->state->window.load();if(!window)return JNI_FALSE;
    IdentityRequest request;request.title=java_string(env,title);
    auto pixels=[env](jintArray array,jint size,std::vector<jint>& out,int& out_size) {
        if(!array || size<=0 || size>256 || env->GetArrayLength(array)!=size*size)return;
        out.resize(static_cast<size_t>(size)*static_cast<size_t>(size));env->GetIntArrayRegion(array,0,size*size,out.data());
        if(env->ExceptionCheck()){env->ExceptionClear();out.clear();return;}
        out_size=size;
    };
    pixels(big,big_size,request.big,request.big_size);pixels(small,small_size,request.small,request.small_size);
    return SendMessageW(window,kIdentityMessage,0,reinterpret_cast<LPARAM>(&request))?JNI_TRUE:JNI_FALSE;
}
// HostCompositor.iconSizes: {big, small} icon sizes in pixels at the
// window's DPI (SM_CXICON, SM_CXSMICON), {0, 0} without a window.
jintArray compositor_icon_sizes(JNIEnv* env,jclass,jobject surface_control) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return nullptr;
    jint sizes[2]{0,0};
    if(HWND window=layer->state->window.load()) {
        const UINT dpi=window_dpi(window);const auto& api=desktop_api();
        sizes[0]=api.metrics_for_dpi?api.metrics_for_dpi(SM_CXICON,dpi):MulDiv(GetSystemMetrics(SM_CXICON),static_cast<int>(dpi),USER_DEFAULT_SCREEN_DPI);
        sizes[1]=api.metrics_for_dpi?api.metrics_for_dpi(SM_CXSMICON,dpi):MulDiv(GetSystemMetrics(SM_CXSMICON),static_cast<int>(dpi),USER_DEFAULT_SCREEN_DPI);
    }
    auto result=env->NewIntArray(2);if(result)env->SetIntArrayRegion(result,0,2,sizes);
    return result;
}
// HostCompositor.presentChild: a child window of an activity (dialog,
// popup) composited into the owner layer's window at x,y of its client
// area, with its window flags and dim amount.
jboolean compositor_present_child(JNIEnv* env,jclass,jobject surface_control,jobject server_channel,
        jobject owner_control,jint x,jint y,jint width,jint height,jint inset_left,jint inset_top,jint flags,jfloat dim) {
    auto* layer=layer_from_java(env,surface_control);auto* owner=layer_from_java(env,owner_control);if(!layer || !owner)return JNI_FALSE;
    if(layer->state->host.load())return JNI_TRUE;
    // The owner is the activity's window, or itself a child of it (a popup in
    // a dialog): both are composited into the activity's window. An owner that
    // has gone meanwhile leaves the window unshown, as on a device.
    HWND host=owner->state->window.load();if(!host)host=owner->state->host.load();
    if(!host){std::fprintf(stderr,"ANDRODOS_WINDOW_CHILD=owner-not-presented\n");std::fflush(stderr);return JNI_FALSE;}
    ChildRequest request;request.layer=layer->state;request.x=x;request.y=y;request.width=width;request.height=height;
    request.inset_left=inset_left;request.inset_top=inset_top;request.flags=flags;request.dim=dim;
    if(server_channel && !(request.input=AndroDosInputTargetFromChannel(env,server_channel))){throw_new(env,"java/lang/IllegalArgumentException","Not the server end of an input channel");return JNI_FALSE;}
    const bool added=SendMessageW(host,kAddChildMessage,0,reinterpret_cast<LPARAM>(&request))!=0;
    AndroDosInputTargetRelease(request.input);  // not taken by a window
    return added?JNI_TRUE:JNI_FALSE;
}
// HostCompositor.place: moves a child window to x,y of its host window.
jboolean compositor_place(JNIEnv* env,jclass,jobject surface_control,jint x,jint y,jint width,jint height,jint inset_left,jint inset_top) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return JNI_FALSE;
    HWND host=layer->state->host.load();if(!host)return JNI_FALSE;
    ChildRequest request;request.layer=layer->state;request.x=x;request.y=y;request.width=width;request.height=height;
    request.inset_left=inset_left;request.inset_top=inset_top;
    return SendMessageW(host,kMoveChildMessage,0,reinterpret_cast<LPARAM>(&request))?JNI_TRUE:JNI_FALSE;
}
// HostCompositor.dismiss: the window manager removed the window.
void compositor_dismiss(JNIEnv* env,jclass,jobject surface_control) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return;
    if(HWND host=layer->state->host.load()){SendMessageW(host,kRemoveChildMessage,0,reinterpret_cast<LPARAM>(layer->state.get()));return;}
    if(HWND window=layer->state->window.load())SendMessageW(window,kDestroyMessage,0,0);
}
// HostCompositor.readWindow: {client width, client height, pixels equal to the
// layer's frame, visible}. The window paints itself into a memory bitmap
// (PrintWindow, the window's own WM_PRINTCLIENT path), after its pending frame
// notification has been handled.
jintArray compositor_read_window(JNIEnv* env,jclass,jobject surface_control) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return nullptr;
    PerMonitorScope physical;
    jint values[4]{0,0,0,0};
    HWND window=layer->state->window.load();
    std::shared_ptr<const Frame> frame;{std::lock_guard<std::mutex> hold(compositor);frame=layer->state->buffer;}
    if(frame && !cpu_pixels(*frame,AndroDosReadWindow))frame.reset();  // A6: a shared frame's pixels, read for the comparison
    if(window && frame) {
        SendMessageW(window,kFrameMessage,0,0);
        RECT client{};GetClientRect(window,&client);values[0]=client.right-client.left;values[1]=client.bottom-client.top;
        values[3]=IsWindowVisible(window)?1:0;
        if(values[0]==frame->width && values[1]==frame->height) {
            BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=frame->width;
            info.bmiHeader.biHeight=-frame->height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
            void* bits=nullptr;HDC screen=GetDC(nullptr);HDC memory=screen?CreateCompatibleDC(screen):nullptr;
            HBITMAP bitmap=memory?CreateDIBSection(memory,&info,DIB_RGB_COLORS,&bits,nullptr,0):nullptr;
            if(bitmap && bits) {
                auto old=SelectObject(memory,bitmap);
                // A newer frame can be painted between PrintWindow and reading
                // which frame was painted: retry until both agree.
                // (Up to about a second: a slow desktop can take several paints.)
                // A GPU window is read from what the desktop composed (its swap
                // chain), which its own print path does not paint, after the
                // presenter thread has presented.
                const bool gpu=gpu_bridge.load()!=nullptr && !gpu_bridge.load()->lost();jint gpu_detail[3]{0,0,0};
                // A6: the presenter reads its swap chain back only while asked
                // (never on the present path otherwise); a repaint presents the
                // window's frame again with the readback on.
                // Asked in the loop: a window's first paint can come only after
                // this call (its thread still sets up the title bar), and there
                // is no presenter record to ask before it.
                AndroDosGpuWindow* reading=nullptr;
                const auto ask=[&] {
                    {
                        std::lock_guard<std::mutex> hold(painted_lock);
                        for(auto& entry:painted)if(entry.window==window && entry.gpu){reading=entry.gpu;entry.queued+=1;}
                    }
                    if(reading){gpu_bridge.load()->want_readback(reading,1);gpu_bridge.load()->repaint(reading);}
                };
                for(int attempt=0;attempt<(gpu?180:60) && values[2]!=static_cast<jint>(frame->pixels.size());++attempt) {
                if(attempt)Sleep(16);
                if(gpu && !reading){ask();if(!reading)continue;}
                // GPU: read only once the presenter has swapped every present
                // queued so far (the last one is of the frame below) and the
                // desktop had time to compose it, and keep the reading only if
                // the window's frame did not change meanwhile. (Printing a GPU
                // window can itself cause a paint, which presents the same frame
                // again.)
                std::shared_ptr<const Frame> presented_frame;AndroDosGpuWindow* presenting=nullptr;
                if(gpu) {
                    uint64_t queued=0;
                    {std::lock_guard<std::mutex> hold(painted_lock);for(auto& entry:painted)if(entry.window==window){presenting=entry.gpu;queued=entry.queued;presented_frame=entry.frame;}}
                    if(!presenting || !presented_frame || gpu_bridge.load()->presented(presenting)<queued)continue;
                    Sleep(50);
                }
                if(PrintWindow(window,memory,gpu?(PW_CLIENTONLY|0x2 /*PW_RENDERFULLCONTENT*/):PW_CLIENTONLY)) {
                    GdiFlush();
                    // Compare with the frame this paint used: a newer frame may
                    // have been committed since the snapshot above.
                    std::shared_ptr<const Frame> shown;
                    {std::lock_guard<std::mutex> hold(painted_lock);for(auto& entry:painted)if(entry.window==window)shown=entry.frame;}
                    if(shown && !cpu_pixels(*shown,AndroDosReadWindow))continue;
                    if(gpu && shown!=presented_frame)continue;
                    if(gpu && shown && shown->width==frame->width && shown->height==frame->height) {
                        // The desktop composes only the part of the client area
                        // that is on the (virtual) screen: there the capture is
                        // compared; the rest of the window (it keeps the display
                        // size on a smaller desktop) is compared from what the
                        // GPU drew into the swap chain's back buffer.
                        POINT origin{0,0};ClientToScreen(window,&origin);
                        const int sx=GetSystemMetrics(SM_XVIRTUALSCREEN),sy=GetSystemMetrics(SM_YVIRTUALSCREEN);
                        const int ox=static_cast<int>(origin.x),oy=static_cast<int>(origin.y);
                        const int left=std::max(0,sx-ox),top=std::max(0,sy-oy);
                        const int right=std::min<int>(frame->width,sx+GetSystemMetrics(SM_CXVIRTUALSCREEN)-ox);
                        const int bottom=std::min<int>(frame->height,sy+GetSystemMetrics(SM_CYVIRTUALSCREEN)-oy);
                        std::vector<uint32_t> drawn(shown->pixels.size());
                        const bool have_drawn=gpu_bridge.load()->readback(presenting,drawn.data(),frame->width,frame->height)!=0;
                        const auto* read=static_cast<const uint32_t*>(bits);jint equal=0,desktop=0,desktop_equal=0,drawn_equal=0;
                        for(int y=0;y<frame->height;++y)for(int x=0;x<frame->width;++x) {
                            const size_t i=static_cast<size_t>(y)*frame->width+x;
                            const bool on_desktop=x>=left && x<right && y>=top && y<bottom;
                            const bool from_gpu=have_drawn && ((drawn[i]^shown->pixels[i])&0x00ffffff)==0;
                            drawn_equal+=from_gpu?1:0;
                            if(on_desktop){++desktop;const bool same=((read[i]^shown->pixels[i])&0x00ffffff)==0;desktop_equal+=same?1:0;equal+=same?1:0;}
                            else equal+=from_gpu?1:0;
                        }
                        values[2]=desktop>0?equal:0;
                        gpu_detail[0]=desktop_equal;gpu_detail[1]=desktop;gpu_detail[2]=drawn_equal;
                    } else if(shown && shown->width==frame->width && shown->height==frame->height) {
                        const auto* read=static_cast<const uint32_t*>(bits);jint equal=0;
                        for(size_t i=0;i<shown->pixels.size();++i)if(((read[i]^shown->pixels[i])&0x00ffffff)==0)++equal;
                        values[2]=equal;
                    }
                }
                }
                if(reading)gpu_bridge.load()->want_readback(reading,0);
                SelectObject(memory,old);
                if(gpu){std::fprintf(stderr,"ANDRODOS_GPU_WINDOW_READBACK=%d/%zu desktop=%d/%d swapchain=%d/%zu\n",values[2],frame->pixels.size(),
                    gpu_detail[0],gpu_detail[1],gpu_detail[2],frame->pixels.size());std::fflush(stderr);}
            }
            if(bitmap)DeleteObject(bitmap);
            if(memory)DeleteDC(memory);
            if(screen)ReleaseDC(nullptr,screen);
        }
    }
    auto result=env->NewIntArray(4);if(result)env->SetIntArrayRegion(result,0,4,values);
    return result;
}
// HostCompositor.showFrame: the window handles its pending frame notification
// (kFrameMessage shows it with its first frame) before the caller goes on.
jboolean compositor_show_frame(JNIEnv* env,jclass,jobject surface_control) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return JNI_FALSE;
    HWND window=layer->state->window.load();if(!window)return JNI_FALSE;
    SendMessageW(window,kFrameMessage,0,0);
    return IsWindowVisible(window)?JNI_TRUE:JNI_FALSE;
}
jint compositor_windows(JNIEnv*,jclass){return live_windows.load();}
// HostCompositor.hardwareRenderer: HWUI's GPU renderer is installed (the
// activity host then enables ThreadedRenderer).
jboolean compositor_hardware_renderer(JNIEnv*,jclass){return hardware_renderer.load()?JNI_TRUE:JNI_FALSE;}
// HostCompositor.click: a left-button press and release at a client point,
// posted to the window as the desktop would (the Win32 input path).
jboolean compositor_click(JNIEnv* env,jclass,jobject surface_control,jint x,jint y) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return JNI_FALSE;
    HWND window=layer->state->window.load();if(!window)return JNI_FALSE;
    const LPARAM position=MAKELPARAM(x,y);
    return PostMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,position) && PostMessageW(window,WM_LBUTTONUP,0,position)?JNI_TRUE:JNI_FALSE;
}
// HostCompositor.type: text typed into the layer's window, posted as the
// WM_CHAR messages a keyboard produces (one per UTF-16 unit).
jboolean compositor_type(JNIEnv* env,jclass,jobject surface_control,jstring text) {
    auto* layer=layer_from_java(env,surface_control);if(!layer || !text)return JNI_FALSE;
    HWND window=layer->state->window.load();if(!window)return JNI_FALSE;
    const jsize length=env->GetStringLength(text);const jchar* chars=env->GetStringChars(text,nullptr);if(!chars)return JNI_FALSE;
    bool posted=true;
    for(jsize i=0;i<length && posted;++i)posted=PostMessageW(window,WM_CHAR,chars[i],1)!=FALSE;
    env->ReleaseStringChars(text,chars);return posted?JNI_TRUE:JNI_FALSE;
}
// HostCompositor.key: a key press and release posted to the layer's window as
// the keyboard produces them (WM_KEYDOWN/WM_KEYUP with a virtual-key code).
jboolean compositor_key(JNIEnv* env,jclass,jobject surface_control,jint vk) {
    auto* layer=layer_from_java(env,surface_control);if(!layer || vk<1 || vk>254)return JNI_FALSE;
    HWND window=layer->state->window.load();if(!window)return JNI_FALSE;
    const UINT scan=MapVirtualKeyW(static_cast<UINT>(vk),MAPVK_VK_TO_VSC);
    const LPARAM press=1|(static_cast<LPARAM>(scan)<<16),release=press|(1LL<<30)|(1LL<<31);
    return PostMessageW(window,WM_KEYDOWN,static_cast<WPARAM>(vk),press) && PostMessageW(window,WM_KEYUP,static_cast<WPARAM>(vk),release)?JNI_TRUE:JNI_FALSE;
}
// HostCompositor.navigate: Back or Forward for the window a swipe was made in
// (HostWindowSession.desktopSwipe), posted to the thread that owns it.
jboolean compositor_navigate(JNIEnv*,jclass,jlong window,jboolean forward) {
    return PostMessageW(reinterpret_cast<HWND>(static_cast<intptr_t>(window)),kNavigateMessage,forward,0)?JNI_TRUE:JNI_FALSE;
}
// HostCompositor.minimize: the app's windows go to the taskbar, or come back (follow_task).
void compositor_minimize(JNIEnv* env,jclass,jobject surface_control,jboolean away) {
    if(!place_task(away!=JNI_FALSE))return;
    if(!surface_control)return;  // none yet: the first one is shown that way
    auto* layer=layer_from_java(env,surface_control);if(!layer)return;
    if(HWND window=layer->state->window.load())PostMessageW(window,kTaskMessage,away,0);
}
// HostCompositor.hover: the mouse moves to a client point (WM_MOUSEMOVE, no button).
jboolean compositor_hover(JNIEnv* env,jclass,jobject surface_control,jint x,jint y) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return JNI_FALSE;
    HWND window=layer->state->window.load();if(!window)return JNI_FALSE;
    return PostMessageW(window,WM_MOUSEMOVE,0,MAKELPARAM(x,y))?JNI_TRUE:JNI_FALSE;
}
// HostCompositor.wheel: the wheel turns at a client point (WM_MOUSEWHEEL,
// screen coordinates, delta in 1/120 detents; negative towards the user).
jboolean compositor_wheel(JNIEnv* env,jclass,jobject surface_control,jint x,jint y,jint delta) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return JNI_FALSE;
    HWND window=layer->state->window.load();if(!window)return JNI_FALSE;
    PerMonitorScope physical;
    POINT p{x,y};ClientToScreen(window,&p);
    return PostMessageW(window,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<short>(delta)),MAKELPARAM(p.x,p.y))?JNI_TRUE:JNI_FALSE;
}
// HostCompositor.resize: the desktop sizes the window's client area.
jboolean compositor_resize(JNIEnv* env,jclass,jobject surface_control,jint width,jint height) {
    auto* layer=layer_from_java(env,surface_control);if(!layer || width<=0 || height<=0)return JNI_FALSE;
    HWND window=layer->state->window.load();if(!window)return JNI_FALSE;
    PerMonitorScope physical;
    const RECT bounds=outer_rect(window,width,height,window_dpi(window));
    return SetWindowPos(window,nullptr,0,0,bounds.right-bounds.left,bounds.bottom-bounds.top,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE)?JNI_TRUE:JNI_FALSE;
}
// HostCompositor.setWallpaper: the wallpaper image (ARGB rows, opaque), shown
// below every window that asks for it (composed_layers).
void compositor_set_wallpaper(JNIEnv* env,jclass,jintArray pixels,jint width,jint height) {
    if(!pixels || width<=0 || height<=0 || width>4096 || height>4096 || env->GetArrayLength(pixels)!=width*height) {
        throw_new(env,"java/lang/IllegalArgumentException","wallpaper pixels");return;
    }
    auto frame=std::make_shared<Frame>();frame->width=width;frame->height=height;
    frame->pixels.resize(static_cast<size_t>(width)*height);
    env->GetIntArrayRegion(pixels,0,width*height,reinterpret_cast<jint*>(frame->pixels.data()));
    if(env->ExceptionCheck())return;
    for(auto& px:frame->pixels)px|=0xFF000000u;
    std::lock_guard<std::mutex> hold(compositor);wallpaper_frame=std::move(frame);
}
// HostCompositor.showWallpaper: whether the window shows the wallpaper behind
// it (its attributes' FLAG_SHOW_WALLPAPER), repainted when that changes.
jboolean compositor_show_wallpaper(JNIEnv* env,jclass,jobject surface_control,jboolean show) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return JNI_FALSE;
    if(layer->state->shows_wallpaper.exchange(show!=JNI_FALSE)!=(show!=JNI_FALSE))
        if(HWND window=layer->state->window.load())InvalidateRect(window,nullptr,FALSE);
    return JNI_TRUE;
}
// HostCompositor.frameSize: {width, height} of the layer's current buffer.
jintArray compositor_frame_size(JNIEnv* env,jclass,jobject surface_control) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return nullptr;
    jint values[2]{0,0};
    {std::lock_guard<std::mutex> hold(compositor);if(layer->state->buffer){values[0]=layer->state->buffer->width;values[1]=layer->state->buffer->height;}}
    auto result=env->NewIntArray(2);if(result)env->SetIntArrayRegion(result,0,2,values);
    return result;
}
// HostCompositor.close: the desktop asks the window to close (WM_CLOSE).
jboolean compositor_close(JNIEnv* env,jclass,jobject surface_control) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return JNI_FALSE;
    HWND window=layer->state->window.load();if(!window)return JNI_FALSE;
    return PostMessageW(window,WM_CLOSE,0,0)?JNI_TRUE:JNI_FALSE;
}
// HostCompositor.focus: the window manager gives or takes the window's input
// focus (the dispatcher's FocusEvent), as when it focuses the top window.
jboolean compositor_focus(JNIEnv* env,jclass,jobject surface_control,jboolean focused) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return JNI_FALSE;
    if(HWND host=layer->state->host.load())return SendMessageW(host,kChildFocusMessage,focused,reinterpret_cast<LPARAM>(layer->state.get()))?JNI_TRUE:JNI_FALSE;
    HWND window=layer->state->window.load();if(!window)return JNI_FALSE;
    return SendMessageW(window,kFocusMessage,focused,0)?JNI_TRUE:JNI_FALSE;
}
// HostCompositor.frames: buffers committed to the layer.
jlong compositor_frames(JNIEnv* env,jclass,jobject surface_control) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return 0;
    std::lock_guard<std::mutex> hold(compositor);return static_cast<jlong>(layer->state->frames);
}
// HostCompositor.inputCounts: {sent, finished, handled} on the window's channel.
jlongArray compositor_input_counts(JNIEnv* env,jclass,jobject surface_control) {
    auto* layer=layer_from_java(env,surface_control);if(!layer)return nullptr;
    uint64_t counts[3]{};HWND window=layer->state->window.load();
    if(window)SendMessageW(window,kCountsMessage,0,reinterpret_cast<LPARAM>(counts));
    const jlong values[3]={static_cast<jlong>(counts[0]),static_cast<jlong>(counts[1]),static_cast<jlong>(counts[2])};
    auto result=env->NewLongArray(3);if(result)env->SetLongArrayRegion(result,0,3,values);
    return result;
}
// HostCompositor.background: the app's windows leave the screen, or may come back.
void compositor_background(JNIEnv*,jclass,jboolean on) {
    comes_forward=!on;
    task_place=on?kTaskHidden:kTaskShown;
    AndroDosWindowThreadPost(on?leave_screen:return_to_screen,nullptr);
}
JNINativeMethod compositor_methods[]={
    MAKE_JNI_NATIVE_METHOD("background","(Z)V",compositor_background),
    MAKE_JNI_NATIVE_METHOD("capture","(Landroid/view/SurfaceControl;)[I",compositor_capture),
    MAKE_JNI_NATIVE_METHOD("present","(Landroid/view/SurfaceControl;Ljava/lang/String;Ljava/lang/String;Landroid/view/InputChannel;)Z",compositor_present),
    MAKE_JNI_NATIVE_METHOD("setIdentity","(Landroid/view/SurfaceControl;Ljava/lang/String;[II[II)Z",compositor_set_identity),
    MAKE_JNI_NATIVE_METHOD("iconSizes","(Landroid/view/SurfaceControl;)[I",compositor_icon_sizes),
    MAKE_JNI_NATIVE_METHOD("presentChild","(Landroid/view/SurfaceControl;Landroid/view/InputChannel;Landroid/view/SurfaceControl;IIIIIIIF)Z",compositor_present_child),
    MAKE_JNI_NATIVE_METHOD("place","(Landroid/view/SurfaceControl;IIIIII)Z",compositor_place),
    MAKE_JNI_NATIVE_METHOD("click","(Landroid/view/SurfaceControl;II)Z",compositor_click),
    MAKE_JNI_NATIVE_METHOD("type","(Landroid/view/SurfaceControl;Ljava/lang/String;)Z",compositor_type),
    MAKE_JNI_NATIVE_METHOD("focus","(Landroid/view/SurfaceControl;Z)Z",compositor_focus),
    MAKE_JNI_NATIVE_METHOD("key","(Landroid/view/SurfaceControl;I)Z",compositor_key),
    MAKE_JNI_NATIVE_METHOD("hover","(Landroid/view/SurfaceControl;II)Z",compositor_hover),
    MAKE_JNI_NATIVE_METHOD("navigate","(JZ)Z",compositor_navigate),
    MAKE_JNI_NATIVE_METHOD("minimize","(Landroid/view/SurfaceControl;Z)V",compositor_minimize),
    MAKE_JNI_NATIVE_METHOD("wheel","(Landroid/view/SurfaceControl;III)Z",compositor_wheel),
    MAKE_JNI_NATIVE_METHOD("close","(Landroid/view/SurfaceControl;)Z",compositor_close),
    MAKE_JNI_NATIVE_METHOD("resize","(Landroid/view/SurfaceControl;II)Z",compositor_resize),
    MAKE_JNI_NATIVE_METHOD("frameSize","(Landroid/view/SurfaceControl;)[I",compositor_frame_size),
    MAKE_JNI_NATIVE_METHOD("setWallpaper","([III)V",compositor_set_wallpaper),
    MAKE_JNI_NATIVE_METHOD("showWallpaper","(Landroid/view/SurfaceControl;Z)Z",compositor_show_wallpaper),
    MAKE_JNI_NATIVE_METHOD("frames","(Landroid/view/SurfaceControl;)J",compositor_frames),
    MAKE_JNI_NATIVE_METHOD("inputCounts","(Landroid/view/SurfaceControl;)[J",compositor_input_counts),
    MAKE_JNI_NATIVE_METHOD("dismiss","(Landroid/view/SurfaceControl;)V",compositor_dismiss),
    MAKE_JNI_NATIVE_METHOD("showFrame","(Landroid/view/SurfaceControl;)Z",compositor_show_frame),
    MAKE_JNI_NATIVE_METHOD("readWindow","(Landroid/view/SurfaceControl;)[I",compositor_read_window),
    MAKE_JNI_NATIVE_METHOD("windows","()I",compositor_windows),
    MAKE_JNI_NATIVE_METHOD("hardwareRenderer","()Z",compositor_hardware_renderer)
};
// HostDisplayManager.nativeMonitorDpi: the effective DPI (Windows scale x 96)
// of the primary monitor, where the app's windows open; the display density
// is 160 x DPI / 96. Remembered as the DPI the app lays its windows out for.
jint display_monitor_dpi(JNIEnv*,jclass) {
    const POINT origin{0,0};
    const UINT dpi=monitor_dpi(MonitorFromPoint(origin,MONITOR_DEFAULTTOPRIMARY));
    display_dpi.store(dpi);return static_cast<jint>(dpi);
}
// The placement the app's window had when the user last moved or resized it
// in this mode (run-app passes it as ANDRODOS_WINDOW=MODE,X,Y,WIDTH,HEIGHT,DPI:
// outer position and client size in physical pixels at DPI), if well-formed.
struct SavedPlacement{bool valid=false;long x=0,y=0,width=0,height=0;UINT dpi=0;};
SavedPlacement saved_placement() {
    SavedPlacement saved;wchar_t buffer[128]{};
    const DWORD length=GetEnvironmentVariableW(L"ANDRODOS_WINDOW",buffer,128);
    if(length==0 || length>=128)return saved;
    const wchar_t* at=std::wcschr(buffer,L',');if(!at)return saved;
    long values[5]{};
    for(int i=0;i<5;++i) {
        if(*at!=L',')return saved;
        ++at;wchar_t* end=nullptr;values[i]=std::wcstol(at,&end,10);
        if(end==at)return saved;
        at=end;
    }
    if(*at)return saved;
    if(values[0]<-100000 || values[0]>100000 || values[1]<-100000 || values[1]>100000 || values[2]<1 || values[2]>16384 ||
       values[3]<1 || values[3]>16384 || values[4]<USER_DEFAULT_SCREEN_DPI/2 || values[4]>USER_DEFAULT_SCREEN_DPI*8)return saved;
    saved.valid=true;saved.x=values[0];saved.y=values[1];saved.width=values[2];saved.height=values[3];saved.dpi=static_cast<UINT>(values[4]);
    return saved;
}
// HostDisplayManager.nativeWindowMode: the window mode run-app was given
// (ANDRODOS_WINDOW up to its first ','), or null without one. The Java side
// accepts only the engine's mode names.
jstring display_window_mode(JNIEnv* env,jclass) {
    wchar_t buffer[128]{};
    const DWORD length=GetEnvironmentVariableW(L"ANDRODOS_WINDOW",buffer,128);
    if(length==0 || length>=128)return nullptr;
    std::wstring mode(buffer,length);
    mode=mode.substr(0,mode.find(L','));
    if(mode.empty() || mode.size()>16)return nullptr;
    for(wchar_t c:mode)if(c<L'a' || c>L'z')return nullptr;
    return env->NewString(reinterpret_cast<const jchar*>(mode.c_str()),static_cast<jsize>(mode.size()));
}
// HostDisplayManager.nativeWindowPlan: the monitor the app's first window
// opens on, its DPI and the window's client size for a window mode (kind 0
// regular, 1 phone or tablet, 2 full screen; the mode's size in dp at 160
// dpi). Sizes are dp x DPI / 96, the display density's formula. A placement
// the user gave the window on an earlier run in this mode wins, on the
// monitor it was on (if that monitor is still there; its size follows that
// monitor's DPI now). Phone, tablet and restored windows are kept inside the
// monitor's work area (centred when new); a regular new window opens where
// Windows puts it at its full size, as before modes. Returns {DPI, width,
// height, restored, clamped} and remembers where windows open.
jintArray display_window_plan(JNIEnv* env,jclass,jint kind,jint width_dp,jint height_dp) {
    if(kind<0 || kind>2 || width_dp<1 || width_dp>8192 || height_dp<1 || height_dp>8192) {
        throw_new(env,"java/lang/IllegalArgumentException","Window plan");return nullptr;
    }
    PerMonitorScope aware;
    const SavedPlacement saved=kind==2?SavedPlacement{}:saved_placement();
    HMONITOR monitor=nullptr;
    if(saved.valid){RECT rect{saved.x,saved.y,saved.x+saved.width,saved.y+saved.height};monitor=MonitorFromRect(&rect,MONITOR_DEFAULTTONULL);}
    const bool restored=monitor!=nullptr;
    if(!monitor){const POINT origin{0,0};monitor=MonitorFromPoint(origin,MONITOR_DEFAULTTOPRIMARY);}
    const UINT dpi=monitor_dpi(monitor);
    display_dpi.store(dpi);
    MONITORINFO info{};info.cbSize=sizeof(info);
    const bool known=GetMonitorInfoW(monitor,&info)!=FALSE;
    WindowPlan plan;int width=0,height=0;bool clamped=false;
    if(kind==2 && known) {
        plan.placed=plan.fullscreen=true;plan.x=info.rcMonitor.left;plan.y=info.rcMonitor.top;
        width=info.rcMonitor.right-info.rcMonitor.left;height=info.rcMonitor.bottom-info.rcMonitor.top;
    } else {
        width=restored?MulDiv(saved.width,static_cast<int>(dpi),static_cast<int>(saved.dpi)):(width_dp*static_cast<int>(dpi)+48)/96;
        height=restored?MulDiv(saved.height,static_cast<int>(dpi),static_cast<int>(saved.dpi)):(height_dp*static_cast<int>(dpi)+48)/96;
        if((kind==1 || restored) && known) {
            RECT frame{0,0,0,0};const auto& api=desktop_api();
            if(api.adjust_for_dpi)api.adjust_for_dpi(&frame,WS_OVERLAPPEDWINDOW,FALSE,0,dpi);else AdjustWindowRectEx(&frame,WS_OVERLAPPEDWINDOW,FALSE,0);
            const int frame_width=frame.right-frame.left,frame_height=frame.bottom-frame.top;
            const RECT& work=info.rcWork;
            const int most_width=std::max(1,static_cast<int>(work.right-work.left)-frame_width);
            const int most_height=std::max(1,static_cast<int>(work.bottom-work.top)-frame_height);
            clamped=width>most_width || height>most_height;
            width=std::max(1,std::min(width,most_width));height=std::max(1,std::min(height,most_height));
            const int outer_width=width+frame_width,outer_height=height+frame_height;
            const long x=restored?saved.x:work.left+(work.right-work.left-outer_width)/2;
            const long y=restored?saved.y:work.top+(work.bottom-work.top-outer_height)/2;
            plan.placed=true;
            plan.x=static_cast<int>(std::max<long>(work.left,std::min<long>(x,work.right-outer_width)));
            plan.y=static_cast<int>(std::max<long>(work.top,std::min<long>(y,work.bottom-outer_height)));
        }
    }
    {std::lock_guard<std::mutex> hold(plan_lock);window_plan=plan;}
    const jint values[5]={static_cast<jint>(dpi),width,height,restored?1:0,clamped?1:0};
    auto result=env->NewIntArray(5);if(!result)return nullptr;
    env->SetIntArrayRegion(result,0,5,values);return result;
}
// HostLocaleManager.nativeNavigation: the direction of Back and Forward (the
// Back button's arrow, a swipe on the touchpad) from the language the apps are
// given, before there is a window. When the user chose a left-to-right language
// for AndroDos itself, the manager says so for this run
// (ANDRODOS_NAVIGATION_DIRECTION, forwarded by the engine only when it is ltr
// or rtl) and that decides. The apps' own language stays as it is. Returns
// whether the direction is right-to-left.
// The button's words are those of AndroDos (ANDRODOS_UI_LANGUAGE) where it is
// left-to-right, else those of the apps' language; Hebrew only where the arrow is Hebrew's too.
jboolean locale_navigation(JNIEnv* env,jclass,jboolean rtl,jstring locale) {
    wchar_t chosen[8]{};const DWORD length=GetEnvironmentVariableW(L"ANDRODOS_NAVIGATION_DIRECTION",chosen,8);
    const std::wstring direction=length>0 && length<8?std::wstring(chosen,length):std::wstring();
    const bool set=direction==L"ltr" || direction==L"rtl",right=set?direction==L"rtl":rtl!=JNI_FALSE;
    std::string language;
    if(const char* text=locale?env->GetStringUTFChars(locale,nullptr):nullptr){language=text;env->ReleaseStringUTFChars(locale,text);}
    wchar_t interface_language[8]{};const DWORD size=GetEnvironmentVariableW(L"ANDRODOS_UI_LANGUAGE",interface_language,8);
    const std::wstring words=size>0 && size<8?std::wstring(interface_language,size):std::wstring();
    right_to_left=right;
    if(right)back_text=language=="iw" || language=="he"?1:0;
    else back_text=words==L"fr" || (words!=L"en" && language=="fr")?2:0;
    std::fprintf(stderr,"ANDRODOS_BACK_DIRECTION=%s source=%s\n",right?"rtl":"ltr",set?"controller":"language");std::fflush(stderr);
    return right?JNI_TRUE:JNI_FALSE;
}
// HostLocaleManager.nativeWindowsLanguages: {source, language names...}:
// the Windows user's display languages in order of preference
// (GetUserPreferredUILanguages: "he-IL", "en-US"), source "windows"; the
// user's default UI language when the list is empty ("windows-default");
// or the list a test controller states for this run (ANDRODOS_UI_LANGUAGES,
// forwarded by the engine only when well-formed; "controller").
jobjectArray locale_windows_languages(JNIEnv* env,jclass) {
    std::vector<std::wstring> names;std::wstring source=L"windows";
    auto add=[&names](const std::wstring& name){if(!name.empty() && name.size()<LOCALE_NAME_MAX_LENGTH && names.size()<32)names.push_back(name);};
    wchar_t forced[256]{};const DWORD length=GetEnvironmentVariableW(L"ANDRODOS_UI_LANGUAGES",forced,256);
    bool controller=length>0 && length<256;
    for(DWORD i=0;controller && i<length;++i){const wchar_t c=forced[i];
        controller=(c>=L'a' && c<=L'z') || (c>=L'A' && c<=L'Z') || (c>=L'0' && c<=L'9') || c==L'-' || c==L'_' || c==L';';}
    if(controller) {
        source=L"controller";std::wstring name;
        for(DWORD i=0;i<=length;++i){if(i==length || forced[i]==L';'){add(name);name.clear();}else name+=forced[i];}
    } else {
        ULONG count=0,size=0;
        if(GetUserPreferredUILanguages(MUI_LANGUAGE_NAME,&count,nullptr,&size) && size>0 && size<8192) {
            std::vector<wchar_t> buffer(size,L'\0');
            if(GetUserPreferredUILanguages(MUI_LANGUAGE_NAME,&count,buffer.data(),&size))
                for(const wchar_t* name=buffer.data();name<buffer.data()+buffer.size() && *name;name+=std::wcslen(name)+1)add(name);
        }
        if(names.empty()) {
            wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
            if(LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(),SORT_DEFAULT),name,LOCALE_NAME_MAX_LENGTH,0)>0){source=L"windows-default";add(name);}
        }
    }
    auto string_class=env->FindClass("java/lang/String");if(!string_class)return nullptr;
    auto result=env->NewObjectArray(static_cast<jsize>(names.size()+1),string_class,nullptr);env->DeleteLocalRef(string_class);
    if(!result)return nullptr;
    for(size_t i=0;i<=names.size();++i) {
        const std::wstring& text=i?names[i-1]:source;
        auto value=env->NewString(reinterpret_cast<const jchar*>(text.c_str()),static_cast<jsize>(text.size()));if(!value)return nullptr;
        env->SetObjectArrayElement(result,static_cast<jsize>(i),value);env->DeleteLocalRef(value);
    }
    return result;
}
JNINativeMethod display_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeMonitorDpi","()I",display_monitor_dpi),
    MAKE_JNI_NATIVE_METHOD("nativeWindowMode","()Ljava/lang/String;",display_window_mode),
    MAKE_JNI_NATIVE_METHOD("nativeWindowPlan","(III)[I",display_window_plan)
};
JNINativeMethod locale_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeWindowsLanguages","()[Ljava/lang/String;",locale_windows_languages),
    MAKE_JNI_NATIVE_METHOD("nativeNavigation","(ZLjava/lang/String;)Z",locale_navigation)
};
bool register_class(JNIEnv* env,const char* name,const JNINativeMethod* methods,size_t count) {
    auto type=env->FindClass(name);if(!type)return false;
    const bool okay=env->RegisterNatives(type,methods,static_cast<jint>(count))==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
jclass global_class(JNIEnv* env,const char* name) {
    auto local=env->FindClass(name);if(!local)return nullptr;
    auto global=static_cast<jclass>(env->NewGlobalRef(local));env->DeleteLocalRef(local);return global;
}
}

// The resource module provides the software Canvas binding (HWUI lives there).
void AndroDosSetSurfaceCanvasBridge(AndroDosCanvasBind bind){canvas_bind.store(bind);}
// ... and, with ANDRODOS_GPU, the GPU window presenter (set before any window).
// A6 frame stages: the compositor's presents carry the painted frame's start,
// and the presenter records its stages here. Shared frames are released
// through the presenter's module.
void AndroDosSetGpuBridge(const AndroDosGpuBridge* bridge) {
    if(bridge && bridge->present_frame && bridge->set_stage_sink) {
        static AndroDosGpuBridge wrapped{};
        gpu_module=bridge;wrapped=*bridge;wrapped.present=present_painted;
        bridge->set_stage_sink(record_stage);gpu_frame_release.store(bridge->frame_release);bridge=&wrapped;
    }
    gpu_bridge.store(bridge);
}
// One whole line on the process's standard error with a single WriteFile
// (the rest, if a pipe takes only part, with the next ones).
static void write_report_line(const std::string& line) {
    HANDLE error=GetStdHandle(STD_ERROR_HANDLE);
    size_t done=0;
    // Under the C runtime's stderr lock, which native loggers hold for each
    // of their lines (os_bootstrap.cpp): no line lands inside another.
    _lock_file(stderr);std::fflush(stderr);
    if(error && error!=INVALID_HANDLE_VALUE)
        while(done<line.size()) {
            DWORD written=0;const DWORD count=static_cast<DWORD>(std::min<size_t>(line.size()-done,1u<<20));
            if(!WriteFile(error,line.data()+done,count,&written,nullptr) || !written)break;
            done+=written;
        }
    if(done<line.size()){std::fputs(line.c_str()+done,stderr);std::fflush(stderr);}
    _unlock_file(stderr);
}
// A layer's name as one token: bytes outside [A-Za-z0-9._/$-] as %XX
// (Python's unquote_plus reads it, as the Java side's URLEncoder text).
static std::string encode_name(const std::string& name) {
    std::string out;char hex[4];
    for(unsigned char c:name) {
        if(std::isalnum(c) || c=='.' || c=='_' || c=='/' || c=='$' || c=='-')out+=static_cast<char>(c);
        else{std::snprintf(hex,sizeof(hex),"%%%02X",c);out+=hex;}
    }
    return out.empty()?"%00":out;
}
// A5 milestone 3: which renderer drew the app's frames, and how long a frame
// took (average and percentiles, milliseconds). One line per process, printed
// when the activity host returns (its windows are gone), or when the app's
// native code ends the process (exit_group, bionic_runtime.cpp: an SDL app
// such as Luanti exits from its own code when its window closes); once.
void AndroDosPrintFrameStats() {
    static std::atomic<bool> printed{false};
    if(printed.exchange(true))return;
    auto summary=[](std::vector<uint32_t> times) {
        char text[160]="none";
        if(!times.empty()) {
            std::sort(times.begin(),times.end());uint64_t sum=0;for(const auto t:times)sum+=t;
            auto at=[&](double q){return times[std::min(times.size()-1,static_cast<size_t>(q*(times.size()-1)+0.5))]/1000.0;};
            std::snprintf(text,sizeof(text),"avg=%.2f,p50=%.2f,p95=%.2f,max=%.2f,n=%zu",static_cast<double>(sum)/times.size()/1000.0,at(0.5),at(0.95),at(1.0),times.size());
        }
        return std::string(text);
    };
    std::vector<uint32_t> software,hwui;
    {std::lock_guard<std::mutex> hold(frame_times_lock);software=software_frame_us;hwui=hwui_frame_us;}
    const auto* gpu=gpu_bridge.load();
    char head[1024];
    std::snprintf(head,sizeof(head),"ANDRODOS_FRAME_STATS software=%llu hwui=%llu renderer=%s presenter=%s software_ms=%s hwui_ms=%s producer=%llu\n",
        static_cast<unsigned long long>(software_frames.load()),static_cast<unsigned long long>(hwui_frames.load()),
        hardware_renderer.load()?"hwui":"software",gpu?(gpu->lost()?"lost-gdi":"egl"):"gdi",summary(software).c_str(),summary(hwui).c_str(),
        static_cast<unsigned long long>(producer_frames.load()));
    // A6: the same stages for either renderer (art/framework/GPU-HOST.md
    // "Frame stages"), in milliseconds; a stage with no sample is "none".
    std::string stages="ANDRODOS_FRAME_STAGES renderer=";stages+=hardware_renderer.load()?"hwui":"software";
    stages+=" presenter=";stages+=gpu?(gpu->lost()?"lost-gdi":"egl"):"gdi";
    {
        std::lock_guard<std::mutex> hold(stage_lock);
        for(int i=0;i<AndroDosStageCount;++i){stages+=' ';stages+=kStageNames[i];stages+='=';stages+=summary(stage_us[i]);}
    }
    // Each report line in one write: the C library writes an unbuffered
    // stream in pieces, and another thread's output (an app dying before its
    // first frame prints its exception) could land inside a line.
    std::fflush(stderr);
    write_report_line(head);write_report_line(stages+"\n");
    // Which windows drew in software, by layer: the GPU pass exempts only a
    // window that asked for software drawing (ANDRODOS_WINDOW_RENDERING,
    // HostWindowSession; docs/APP-COMPATIBILITY.md, owner decision 15 December 2026).
    {
        std::lock_guard<std::mutex> hold(software_layers_lock);
        for(const auto& [name,frames]:software_layers)
            write_report_line("ANDRODOS_SOFTWARE_WINDOW_FRAMES layer="+encode_name(name)+" frames="+std::to_string(frames)+"\n");
    }
    if(gpu_module && gpu_module->report)gpu_module->report();
}
// The process ends from the app's native code (exit_group): the report, if
// the app drew a frame (a process with no window prints none, as before).
void AndroDosPrintFrameStatsAtExit() {
    if(software_frames.load()+hwui_frames.load()+producer_frames.load())AndroDosPrintFrameStats();
}
// ... and, with ANDRODOS_GPU, HWUI's ANativeWindow over the queues (A5 milestone 2).
const AndroDosNativeWindowBridge* AndroDosNativeWindowBridgeGet(){return &native_window_bridge;}
// Media milestone 3: the same bridge for the media code of the resource
// module (a codec's output Surface, jni/media_codec.cpp), which finds it by
// name in this DLL (AndroDosArtVm*: exported, scripts/art-vm-windows-java-build.py).
extern "C" __attribute__((visibility("default"))) const AndroDosNativeWindowBridge* AndroDosArtVmNativeWindowBridge(){return &native_window_bridge;}
void AndroDosSetHardwareRendererInstalled(bool installed){hardware_renderer.store(installed);}
bool AndroDosHardwareRendererInstalled(){return hardware_renderer.load();}

bool AndroDosRegisterFrameworkSurface(JNIEnv* env) {
    if(env->GetJavaVM(&vm)!=JNI_OK || !vm)return false;
    if(!register_class(env,"android/view/SurfaceControl",surface_control_methods,sizeof(surface_control_methods)/sizeof(surface_control_methods[0])))return false;
    if(!register_class(env,"android/view/SurfaceSession",session_methods,sizeof(session_methods)/sizeof(session_methods[0])))return false;
    if(!register_class(env,"android/graphics/BLASTBufferQueue",queue_methods,sizeof(queue_methods)/sizeof(queue_methods[0])))return false;
    if(!register_class(env,"android/view/Surface",surface_methods,sizeof(surface_methods)/sizeof(surface_methods[0])))return false;
    if(!register_class(env,"android/view/TextureView",texture_view_methods,sizeof(texture_view_methods)/sizeof(texture_view_methods[0])))return false;
    if(!register_class(env,"android/hardware/SyncFence",fence_methods,sizeof(fence_methods)/sizeof(fence_methods[0])))return false;
    stats_class=global_class(env,"android/view/SurfaceControl$TransactionStats");if(!stats_class)return false;
    stats_ctor=env->GetMethodID(stats_class,"<init>","(JJ)V");if(!stats_ctor)return false;
    system_class=global_class(env,"java/lang/System");if(!system_class)return false;
    nano_time=env->GetStaticMethodID(system_class,"nanoTime","()J");if(!nano_time)return false;
    transaction_class=global_class(env,"android/view/SurfaceControl$Transaction");if(!transaction_class)return false;
    transaction_ctor=env->GetMethodID(transaction_class,"<init>","(J)V");if(!transaction_ctor)return false;
    surface_class=global_class(env,"android/view/Surface");if(!surface_class)return false;
    surface_ctor=env->GetMethodID(surface_class,"<init>","(J)V");if(!surface_ctor)return false;
    surface_native_object=env->GetFieldID(surface_class,"mNativeObject","J");if(!surface_native_object)return false;
    surface_lock_object=env->GetFieldID(surface_class,"mLock","Ljava/lang/Object;");if(!surface_lock_object)return false;
    auto rect=env->FindClass("android/graphics/Rect");if(!rect)return false;
    rect_left=env->GetFieldID(rect,"left","I");rect_top=env->GetFieldID(rect,"top","I");
    rect_right=env->GetFieldID(rect,"right","I");rect_bottom=env->GetFieldID(rect,"bottom","I");
    env->DeleteLocalRef(rect);
    auto control=env->FindClass("android/view/SurfaceControl");if(!control)return false;
    surface_control_native=env->GetFieldID(control,"mNativeObject","J");env->DeleteLocalRef(control);
    return rect_left && rect_top && rect_right && rect_bottom && surface_control_native && !env->ExceptionCheck();
}

// The WebView provider's commands run on the window thread, which owns the
// activity windows its WebView2 controllers are children of (an STA with a
// message loop, as WebView2 requires); started if needed (CookieManager
// before any window).
bool AndroDosWindowThreadPost(void (*fn)(void*),void* arg) {
    if(!fn || !start_window_thread())return false;
    return PostThreadMessageW(window_thread.id,kRunMessage,reinterpret_cast<WPARAM>(fn),reinterpret_cast<LPARAM>(arg))!=FALSE;
}
// The Win32 window that presents a layer (a view root's SurfaceControl): an
// activity window's own, or for a dialog its activity's window and the
// dialog's position in it.
bool AndroDosWindowOfLayer(JNIEnv* env,jobject surface_control,HWND* window,int* x,int* y) {
    if(!env || !surface_control || !window || !x || !y || !surface_control_native)return false;
    auto* layer=as<Layer>(env->GetLongField(surface_control,surface_control_native),kLayer);
    if(!layer)return false;
    *x=0;*y=0;
    if(HWND own=layer->state->window.load()){*window=own;return true;}
    HWND host=layer->state->host.load();if(!host)return false;
    POINT origin{0,0};
    if(!SendMessageW(host,kChildOriginMessage,reinterpret_cast<WPARAM>(&origin),reinterpret_cast<LPARAM>(layer->state.get())))return false;
    *window=host;*x=origin.x;*y=origin.y;return true;
}

// Host window manager natives; registered by the activity host (the host jar).
// Ends the window thread (destroying any window left) after VM shutdown.
void AndroDosShutdownFrameworkWindows() {
    std::lock_guard<std::mutex> hold(window_lock);
    if(!window_thread.thread)return;
    PostThreadMessageW(window_thread.id,WM_QUIT,0,0);
    WaitForSingleObject(window_thread.thread,INFINITE);
    CloseHandle(window_thread.thread);CloseHandle(window_thread.ready);window_thread=WindowThread{};
    if(const auto* gpu=gpu_bridge.load())gpu->shutdown();
}

// The display's DPI and the system languages from Windows (HostDisplayManager,
// HostLocaleManager): registered for every activity host mode, windows or not.
bool AndroDosRegisterHostDisplay(JNIEnv* env) {
    // The app process is per-monitor DPI aware (v2) before it has any window:
    // its windows (the window thread) and every thread that measures or
    // presents to them (HWUI's and ANGLE's) work in physical pixels.
    using SetProcessAwareness=BOOL (WINAPI*)(DPI_AWARENESS_CONTEXT);
    SetProcessAwareness set_process=nullptr;bind_function(set_process,GetModuleHandleW(L"user32.dll"),"SetProcessDpiAwarenessContext");
    const bool aware=set_process && set_process(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::fprintf(stderr,"ANDRODOS_DPI_AWARENESS=per-monitor-v2 process=%d error=%lu\n",aware?1:0,aware?0UL:static_cast<unsigned long>(GetLastError()));std::fflush(stderr);
    return register_class(env,"com/androdos/host/HostDisplayManager",display_methods,sizeof(display_methods)/sizeof(display_methods[0])) &&
        register_class(env,"com/androdos/host/HostLocaleManager",locale_methods,sizeof(locale_methods)/sizeof(locale_methods[0]));
}

bool AndroDosRegisterHostCompositor(JNIEnv* env) {
    auto ime=env->FindClass("com/androdos/host/HostInputMethodManager");if(!ime)return false;
    ime_class=static_cast<jclass>(env->NewGlobalRef(ime));env->DeleteLocalRef(ime);if(!ime_class)return false;
    ime_typed=env->GetStaticMethodID(ime_class,"typed","(Ljava/lang/String;)Z");if(!ime_typed)return false;
    ime_editor=env->GetStaticMethodID(ime_class,"hasEditor","()Z");if(!ime_editor)return false;
    auto launcher=env->FindClass("com/androdos/host/HostActivityLauncher");if(!launcher)return false;
    launcher_class=static_cast<jclass>(env->NewGlobalRef(launcher));env->DeleteLocalRef(launcher);if(!launcher_class)return false;
    launcher_close=env->GetStaticMethodID(launcher_class,"windowCloseRequested","()V");if(!launcher_close)return false;
    auto session=env->FindClass("com/androdos/host/HostWindowSession");if(!session)return false;
    session_class=static_cast<jclass>(env->NewGlobalRef(session));env->DeleteLocalRef(session);if(!session_class)return false;
    session_resized=env->GetStaticMethodID(session_class,"desktopResized","(III)V");if(!session_resized)return false;
    session_dpi=env->GetStaticMethodID(session_class,"desktopDpiChanged","(II)V");if(!session_dpi)return false;
    session_swipe=env->GetStaticMethodID(session_class,"desktopSwipe","(JIIZZZ)V");if(!session_swipe)return false;
    session_away=env->GetStaticMethodID(session_class,"desktopAway","(Z)V");if(!session_away)return false;
    if(!AndroDosInputSetKeypad(env))return false;
    return register_class(env,"com/androdos/host/HostCompositor",compositor_methods,sizeof(compositor_methods)/sizeof(compositor_methods[0]));
}
