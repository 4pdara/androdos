// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
//
// EGL fences (EGL_KHR_fence_sync, EGL_KHR_wait_sync and EGL 1.5's own sync
// functions) for apps, over OpenGL ES 3's fences.
//
// Every Android device has them, but ANGLE's Direct3D 11 back end does not
// offer EGL_KHR_fence_sync, although its EGL says 1.5, where fences are core.
// Chromium's own ANGLE, which runs over the device's EGL, takes 1.5 to mean
// fences, asks for the functions only when the extension is listed, and called
// an empty pointer (art/framework/BROWSERS.md, the eighth run).
//
// An EGL fence is a GL fence of the context that made it. EGL lets any thread
// wait for it, with another context or none: each share group that makes a
// fence therefore gets one context more, which such a thread borrows for the
// question. Where no GL fence can be had (an ES 2 context, no such context),
// the commands are finished as the fence is made, and the fence is signalled.
//
// The names of the functions are the callers' (app_gl.cpp); this file has no
// Windows in it, so tests/egl-fences runs it with ANGLE on Linux as well.
#pragma once
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace androdos_fences {
struct Functions {
    decltype(&::eglGetCurrentContext) getCurrentContext=nullptr;decltype(&::eglGetCurrentDisplay) getCurrentDisplay=nullptr;
    decltype(&::eglGetCurrentSurface) getCurrentSurface=nullptr;decltype(&::eglMakeCurrent) makeCurrent=nullptr;
    decltype(&::eglCreateContext) createContext=nullptr;decltype(&::eglDestroyContext) destroyContext=nullptr;
    decltype(&::glFenceSync) fenceSync=nullptr;decltype(&::glClientWaitSync) clientWaitSync=nullptr;decltype(&::glDeleteSync) deleteSync=nullptr;
    decltype(&::glFinish) finish=nullptr;decltype(&::glGetString) getString=nullptr;
    bool complete() const {
        return getCurrentContext && getCurrentDisplay && getCurrentSurface && makeCurrent && createContext && destroyContext &&
            fenceSync && clientWaitSync && deleteSync && finish && getString;
    }
};
class Fences {
    // The contexts that share objects, and the context threads outside them borrow.
    struct Group {
        std::mutex helper_lock;                          // held while the helper is current somewhere
        EGLDisplay display=EGL_NO_DISPLAY;EGLConfig config=nullptr;std::vector<EGLint> attributes;  // of its first context
        EGLContext helper=EGL_NO_CONTEXT;bool tried=false,ended=false;
        int contexts=0;                                  // under Fences::lock_
    };
    struct Fence {
        std::mutex lock;GLsync sync=nullptr;std::atomic<bool> signaled{false};
        EGLDisplay display=EGL_NO_DISPLAY;std::shared_ptr<Group> group;
    };
    using GroupRef=std::shared_ptr<Group>;using FenceRef=std::shared_ptr<Fence>;

    Functions f_;std::mutex lock_;
    std::unordered_map<EGLContext,GroupRef> groups_;std::unordered_map<EGLSync,FenceRef> fences_;
    std::atomic<int> finished_{0},made_{0};

    GroupRef group_of(EGLContext context) {
        std::lock_guard<std::mutex> hold(lock_);
        const auto found=groups_.find(context);return found==groups_.end()?nullptr:found->second;
    }
    FenceRef fence_of(EGLSync sync) {
        std::lock_guard<std::mutex> hold(lock_);
        const auto found=fences_.find(sync);return found==fences_.end()?nullptr:found->second;
    }
    bool current_is_es3() const {
        const char* version=reinterpret_cast<const char*>(f_.getString(GL_VERSION));
        return version && std::strncmp(version,"OpenGL ES 3",11)==0;
    }
    // The group's helper, current on this thread for as long as this lives; what was current comes back.
    class Borrowed {
        const Functions& f_;EGLDisplay own_,display_;EGLContext context_;EGLSurface draw_,read_;
    public:
        bool ok=false;
        Borrowed(const Functions& f,const Group& g):f_(f),own_(g.display),display_(f.getCurrentDisplay()),context_(f.getCurrentContext()),
            draw_(f.getCurrentSurface(EGL_DRAW)),read_(f.getCurrentSurface(EGL_READ)) {
            ok=g.helper!=EGL_NO_CONTEXT && f_.makeCurrent(own_,EGL_NO_SURFACE,EGL_NO_SURFACE,g.helper);
        }
        ~Borrowed() {
            if(!ok)return;
            f_.makeCurrent(own_,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
            if(context_!=EGL_NO_CONTEXT)f_.makeCurrent(display_,draw_,read_,context_);
        }
        Borrowed(const Borrowed&)=delete;Borrowed& operator=(const Borrowed&)=delete;
    };
    // One question, with a context of the fence's group current. Whatever is
    // not "not yet" ends the fence: after a lost device nothing is left to wait for.
    bool ask(Fence& fence) {
        std::lock_guard<std::mutex> hold(fence.lock);
        if(fence.signaled)return true;
        if(fence.sync && f_.clientWaitSync(fence.sync,GL_SYNC_FLUSH_COMMANDS_BIT,0)==GL_TIMEOUT_EXPIRED)return false;
        if(fence.sync)f_.deleteSync(fence.sync);
        fence.sync=nullptr;fence.signaled=true;return true;
    }
    using Clock=std::chrono::steady_clock;
    // Asks until the fence is signalled or the time is over (at least once).
    bool ask_until(Fence& fence,Clock::time_point end) {
        const auto asking=[&]{while(!ask(fence)){if(Clock::now()>=end)return false;std::this_thread::yield();}return true;};
        if(fence.signaled)return true;
        const EGLContext current=f_.getCurrentContext();
        if(current!=EGL_NO_CONTEXT && group_of(current)==fence.group && current_is_es3())return asking();
        std::lock_guard<std::mutex> hold(fence.group->helper_lock);
        if(fence.signaled)return true;
        Borrowed borrowed(f_,*fence.group);
        if(!borrowed.ok){fence.signaled=true;return true;}  // the display is gone or lost
        return asking();
    }
    // The group's last context went, or the display ends: its fences are
    // answered for good, and the helper no longer keeps the group's objects.
    void end(const GroupRef& group,const std::vector<FenceRef>& left) {
        std::lock_guard<std::mutex> hold(group->helper_lock);
        if(group->ended)return;
        group->ended=true;
        if(group->helper==EGL_NO_CONTEXT){for(const auto& fence:left)fence->signaled=true;return;}
        {
            Borrowed borrowed(f_,*group);const auto limit=Clock::now()+std::chrono::seconds(1);
            for(const auto& fence:left) {
                while(borrowed.ok && !ask(*fence) && Clock::now()<limit)std::this_thread::yield();
                std::lock_guard<std::mutex> own(fence->lock);
                if(borrowed.ok && fence->sync)f_.deleteSync(fence->sync);
                fence->sync=nullptr;fence->signaled=true;
            }
        }
        f_.destroyContext(group->display,group->helper);group->helper=EGL_NO_CONTEXT;
    }
    std::vector<FenceRef> fences_of(const GroupRef& group) {  // under lock_
        std::vector<FenceRef> left;for(const auto& f:fences_)if(f.second->group==group)left.push_back(f.second);
        return left;
    }
    bool helper_for(const GroupRef& group) {
        std::lock_guard<std::mutex> hold(group->helper_lock);
        if(group->ended)return false;
        if(!group->tried) {
            group->tried=true;
            group->helper=f_.createContext(group->display,group->config,f_.getCurrentContext(),group->attributes.data());
        }
        return group->helper!=EGL_NO_CONTEXT;
    }
public:
    void use(const Functions& functions){f_=functions;}
    bool usable() const {return f_.complete();}
    // How many fences were GL fences, and how many had to finish the commands.
    int made() const {return made_;}
    int finished() const {return finished_;}

    // A context was made with these attributes (as they reached the driver).
    void context_made(EGLDisplay display,EGLConfig config,EGLContext context,EGLContext share,const EGLint* attributes) {
        if(context==EGL_NO_CONTEXT || !usable())return;
        std::lock_guard<std::mutex> hold(lock_);
        GroupRef group;
        if(share!=EGL_NO_CONTEXT){const auto found=groups_.find(share);if(found!=groups_.end())group=found->second;}
        if(!group || group->ended) {
            group=std::make_shared<Group>();group->display=display;group->config=config;
            for(const EGLint* p=attributes;p && *p!=EGL_NONE;p+=2)group->attributes.insert(group->attributes.end(),{p[0],p[1]});
            group->attributes.push_back(EGL_NONE);
        }
        ++group->contexts;groups_[context]=group;
    }
    // Before the driver destroys the context. It may stay current on its
    // thread, so it stays known until its handle is used again.
    void context_ends(EGLContext context) {
        GroupRef group;std::vector<FenceRef> left;
        {
            std::lock_guard<std::mutex> hold(lock_);
            const auto found=groups_.find(context);if(found==groups_.end() || --found->second->contexts>0)return;
            group=found->second;left=fences_of(group);
        }
        end(group,left);
    }
    // Before the display's last eglTerminate.
    void display_ends() {
        std::vector<std::pair<GroupRef,std::vector<FenceRef>>> all;
        {
            std::lock_guard<std::mutex> hold(lock_);
            for(const auto& g:groups_)all.emplace_back(g.second,fences_of(g.second));
            groups_.clear();fences_.clear();
        }
        for(const auto& g:all)end(g.first,g.second);
    }
    bool known(EGLSync sync){return fence_of(sync)!=nullptr;}

    // The functions; `error` is what eglGetError then answers.
    EGLSync create(EGLDisplay display,bool attributes,EGLint* error) {
        *error=EGL_BAD_ATTRIBUTE;if(attributes)return EGL_NO_SYNC;
        const EGLContext context=f_.getCurrentContext();
        *error=EGL_BAD_MATCH;if(context==EGL_NO_CONTEXT || f_.getCurrentDisplay()!=display)return EGL_NO_SYNC;
        auto fence=std::make_shared<Fence>();fence->display=display;fence->group=group_of(context);
        if(fence->group && current_is_es3() && helper_for(fence->group))fence->sync=f_.fenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
        if(fence->sync)++made_;
        else {f_.finish();fence->signaled=true;++finished_;}
        const EGLSync handle=static_cast<EGLSync>(fence.get());
        std::lock_guard<std::mutex> hold(lock_);fences_[handle]=std::move(fence);
        *error=EGL_SUCCESS;return handle;
    }
    EGLBoolean destroy(EGLDisplay display,EGLSync sync,EGLint* error) {
        FenceRef fence;
        {
            std::lock_guard<std::mutex> hold(lock_);
            const auto found=fences_.find(sync);
            if(found!=fences_.end() && found->second->display==display){fence=std::move(found->second);fences_.erase(found);}
        }
        *error=EGL_BAD_PARAMETER;if(!fence)return EGL_FALSE;
        *error=EGL_SUCCESS;
        // A thread that waits for it still has it, and its question deletes the GL fence.
        if(fence.use_count()>1 || fence->signaled)return EGL_TRUE;
        const auto drop=[&]{std::lock_guard<std::mutex> hold(fence->lock);if(fence->sync)f_.deleteSync(fence->sync);fence->sync=nullptr;};
        const EGLContext current=f_.getCurrentContext();
        if(current!=EGL_NO_CONTEXT && group_of(current)==fence->group && current_is_es3()){drop();return EGL_TRUE;}
        std::lock_guard<std::mutex> hold(fence->group->helper_lock);
        Borrowed borrowed(f_,*fence->group);if(borrowed.ok)drop();
        return EGL_TRUE;
    }
    EGLint client_wait(EGLDisplay display,EGLSync sync,EGLTime timeout,EGLint* error) {
        const FenceRef fence=fence_of(sync);
        *error=EGL_BAD_PARAMETER;if(!fence || fence->display!=display)return EGL_FALSE;
        *error=EGL_SUCCESS;
        const auto start=Clock::now();
        // A year stands for ever, and for what a clock's sum would overflow with.
        const auto limit=start+std::chrono::nanoseconds(timeout<31536000000000000ull?static_cast<int64_t>(timeout):INT64_C(31536000000000000));
        for(;;) {
            // Two milliseconds of asking, then a pause without the helper.
            const auto now=Clock::now();
            if(ask_until(*fence,std::min(limit,now+std::chrono::milliseconds(2))))return EGL_CONDITION_SATISFIED;
            if(Clock::now()>=limit) {
                if(timeout<31536000000000000ull)return EGL_TIMEOUT_EXPIRED;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    // The commands of all contexts of a display reach Direct3D in the order in
    // which they are given (ANGLE has one immediate context for them), so what
    // follows the wait runs after what came before the fence.
    EGLBoolean server_wait(EGLDisplay display,EGLSync sync,EGLint flags,EGLint* error) {
        const FenceRef fence=fence_of(sync);
        *error=EGL_BAD_PARAMETER;if(!fence || fence->display!=display || flags)return EGL_FALSE;
        *error=EGL_BAD_MATCH;if(f_.getCurrentContext()==EGL_NO_CONTEXT)return EGL_FALSE;
        *error=EGL_SUCCESS;return EGL_TRUE;
    }
    template<typename Value> EGLBoolean attribute(EGLDisplay display,EGLSync sync,EGLint name,Value* value,EGLint* error) {
        const FenceRef fence=fence_of(sync);
        *error=EGL_BAD_PARAMETER;if(!fence || fence->display!=display || !value)return EGL_FALSE;
        *error=EGL_SUCCESS;
        switch(name) {
        case EGL_SYNC_TYPE:*value=EGL_SYNC_FENCE;return EGL_TRUE;
        case EGL_SYNC_STATUS:*value=ask_until(*fence,Clock::now())?EGL_SIGNALED:EGL_UNSIGNALED;return EGL_TRUE;
        case EGL_SYNC_CONDITION:*value=EGL_SYNC_PRIOR_COMMANDS_COMPLETE;return EGL_TRUE;
        default:*error=EGL_BAD_ATTRIBUTE;return EGL_FALSE;
        }
    }
};
}  // namespace androdos_fences
