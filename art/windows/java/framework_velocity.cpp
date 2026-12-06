// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.view.VelocityTracker natives: libinput's VelocityTracker
// (frameworks/native libs/input/VelocityTracker.cpp) over the engine's
// MotionEvent (framework_motion.h). Kept from the original: default
// strategies by axis (X/Y least squares of degree 2, SCROLL impulse over
// deltas), the 100 ms horizon and 20-sample history, the 40 ms
// assume-pointer-stopped rule on add and on lift-off, active pointer
// tracking, the unweighted quadratic fast path and the general QR solver,
// the impulse energy model, clamping to maxVelocity. Overriding strategies
// select LSQ1-3 or IMPULSE for X/Y; the other test-only strategies (weighted,
// integrating, legacy) use the default.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <vector>
#include "framework_motion.h"

namespace {
using androdos::input::MotionEvent;
constexpr int64_t kHorizon=100*1000000LL;
constexpr size_t kHistorySize=20;
constexpr int64_t kAssumeStopped=40*1000000LL;
constexpr float kSecondsPerNano=1e-9f;
constexpr int32_t kAxisX=0,kAxisY=1,kAxisScroll=26;
constexpr int32_t kActionDown=0,kActionUp=1,kActionMove=2,kActionCancel=3,kActionPointerDown=5,kActionPointerUp=6,
    kActionHoverMove=7,kActionScroll=8,kActionHoverEnter=9;
constexpr int32_t kFlagCanceled=0x20;
// VelocityTracker.Strategy values (IInputConstants).
constexpr int32_t kDefault=-1,kImpulse=0,kLsq1=1,kLsq2=2,kLsq3=3;

struct Movement{int64_t time;float position;};
struct Strategy {
    int kind;int degree;bool delta;
    std::map<int32_t,std::deque<Movement>> movements;
    void clear_pointer(int32_t id){movements.erase(id);}
    void add(int64_t time,int32_t id,float position) {
        auto& list=movements[id];
        if(!list.empty() && list.back().time==time)list.pop_back();
        list.push_back({time,position});
        if(list.size()>kHistorySize)list.pop_front();
        while(time-list.front().time>kHorizon)list.pop_front();
    }
    std::optional<float> velocity(int32_t id) const {
        auto it=movements.find(id);if(it==movements.end() || it->second.empty())return std::nullopt;
        return kind==kImpulse?impulse(it->second):least_squares(it->second);
    }
    static float energy_to_velocity(float work){return (work<0?-1.0f:1.0f)*std::sqrt(std::fabs(work))*1.41421356237f;}
    std::optional<float> impulse(const std::deque<Movement>& m) const {
        float work=0;
        for(size_t i=0;i+1<m.size();++i) {
            const float previous=energy_to_velocity(work);
            const float distance=delta?m[i+1].position:m[i+1].position-m[i].position;
            const float current=distance/(kSecondsPerNano*static_cast<float>(m[i+1].time-m[i].time));
            work+=(current-previous)*std::fabs(current);
            if(i==0)work*=0.5f;
        }
        return energy_to_velocity(work);
    }
    std::optional<float> least_squares(const std::deque<Movement>& m) const {
        size_t d=static_cast<size_t>(degree);if(d>m.size()-1)d=m.size()-1;
        if(d==0)return std::nullopt;
        const auto& newest=m.back();
        if(d==2) {  // unweighted quadratic fit
            float sxi=0,sxiyi=0,syi=0,sxi2=0,sxi3=0,sxi2yi=0,sxi4=0;const float count=static_cast<float>(m.size());
            for(const auto& mv:m) {
                const float xi=-static_cast<float>(newest.time-mv.time)*kSecondsPerNano,yi=mv.position;
                const float xi2=xi*xi,xi3=xi2*xi,xi4=xi3*xi;
                sxi+=xi;sxi2+=xi2;sxiyi+=xi*yi;sxi2yi+=xi2*yi;syi+=yi;sxi3+=xi3;sxi4+=xi4;
            }
            const float Sxx=sxi2-sxi*sxi/count,Sxy=sxiyi-sxi*syi/count,Sxx2=sxi3-sxi*sxi2/count,
                Sx2y=sxi2yi-sxi2*syi/count,Sx2x2=sxi4-sxi2*sxi2/count;
            const float denominator=Sxx*Sx2x2-Sxx2*Sxx2;
            if(denominator==0)return std::nullopt;
            return (Sxy*Sx2x2-Sx2y*Sxx2)/denominator;
        }
        // General least squares (QR by Gram-Schmidt), samples newest first, weights 1.
        std::vector<float> x,y;
        for(size_t i=m.size();i-->0;){x.push_back(-static_cast<float>(newest.time-m[i].time)*1e-9f);y.push_back(m[i].position);}
        const size_t rows=x.size(),n=d+1;
        std::vector<std::vector<float>> a(n,std::vector<float>(rows)),q(n,std::vector<float>(rows)),r(n,std::vector<float>(n));
        for(size_t h=0;h<rows;++h){a[0][h]=1;for(size_t i=1;i<n;++i)a[i][h]=a[i-1][h]*x[h];}
        auto dot=[&](const std::vector<float>& u,const std::vector<float>& v){float s=0;for(size_t h=0;h<rows;++h)s+=u[h]*v[h];return s;};
        for(size_t j=0;j<n;++j) {
            q[j]=a[j];
            for(size_t i=0;i<j;++i){const float p=dot(q[j],q[i]);for(size_t h=0;h<rows;++h)q[j][h]-=p*q[i][h];}
            const float norm=std::sqrt(dot(q[j],q[j]));if(norm<0.000001f)return std::nullopt;
            for(size_t h=0;h<rows;++h)q[j][h]/=norm;
            for(size_t i=0;i<n;++i)r[j][i]=i<j?0:dot(q[j],a[i]);
        }
        std::vector<float> b(n);
        for(size_t i=n;i-->0;) {
            b[i]=dot(q[i],y);
            for(size_t j=n-1;j>i;--j)b[i]-=r[i][j]*b[j];
            b[i]/=r[i][i];
        }
        return b[1];
    }
};
struct Tracker {
    int32_t override_strategy=kDefault;int64_t last_time=0;uint32_t pointers=0;std::optional<int32_t> active;
    std::map<int32_t,std::unique_ptr<Strategy>> strategies;
    std::map<std::pair<int32_t,int32_t>,float> computed;
    std::unique_ptr<Strategy> make(int32_t axis) const {
        const bool differential=axis==kAxisScroll;
        int kind=differential?kImpulse:kLsq2;
        if(!differential && override_strategy>=kImpulse && override_strategy<=kLsq3)kind=override_strategy;
        return std::unique_ptr<Strategy>(new Strategy{kind,kind==kImpulse?0:kind,differential,{}});
    }
    void clear(){pointers=0;active.reset();strategies.clear();}
    void clear_pointer(int32_t id) {
        pointers&=~(1u<<id);
        if(active && *active==id){active.reset();if(pointers){unsigned long first=0;_BitScanForward(&first,pointers);active=static_cast<int32_t>(first);}}
        for(auto& [axis,s]:strategies)s->clear_pointer(id);
    }
    void add(int64_t time,int32_t id,int32_t axis,float position) {
        if(id<0 || id>31)return;
        if((pointers&(1u<<id)) && time-last_time>kAssumeStopped)strategies.clear();
        last_time=time;pointers|=1u<<id;if(!active)active=id;
        auto& s=strategies[axis];if(!s)s=make(axis);
        s->add(time,id,position);
    }
    void add(const MotionEvent& e) {
        std::vector<int32_t> axes;const int32_t masked=e.action&0xff;
        const size_t index=static_cast<size_t>((e.action>>8)&0xff);
        switch(masked) {
        case kActionDown:case kActionHoverEnter:clear();axes={kAxisX,kAxisY};break;
        case kActionPointerDown:if(index<e.pointer_count())clear_pointer(e.pointers[index].id);axes={kAxisX,kAxisY};break;
        case kActionMove:case kActionHoverMove:axes={kAxisX,kAxisY};break;
        case kActionPointerUp:
            if(e.flags&kFlagCanceled){if(index<e.pointer_count())clear_pointer(e.pointers[index].id);return;}
            [[fallthrough]];
        case kActionUp:
            if(e.sample_times.back()-last_time>kAssumeStopped){strategies.erase(kAxisX);strategies.erase(kAxisY);}
            return;
        case kActionScroll:axes={kAxisScroll};break;
        case kActionCancel:clear();return;
        default:return;
        }
        for(size_t h=0;h<=e.history_size();++h)for(size_t i=0;i<e.pointer_count();++i) {
            if(e.samples[h*e.pointer_count()+i].resampled)continue;
            for(int32_t axis:axes)add(e.sample_times[h],e.pointers[i].id,axis,androdos::input::axis_value(e,axis,i,h));
        }
    }
    void compute(int32_t units,float max_velocity) {
        computed.clear();
        for(const auto& [axis,s]:strategies)for(int32_t id=0;id<32;++id) {
            if(!(pointers&(1u<<id)))continue;
            if(auto v=s->velocity(id))computed[{axis,id}]=std::clamp(*v*static_cast<float>(units)/1000.f,-max_velocity,max_velocity);
        }
    }
};
Tracker* tracker(jlong value){return reinterpret_cast<Tracker*>(static_cast<uintptr_t>(value));}
jlong vt_initialize(JNIEnv* env,jclass,jint strategy) {
    auto* t=new(std::nothrow) Tracker;
    if(!t){jclass e=env->FindClass("java/lang/OutOfMemoryError");if(e)env->ThrowNew(e,"VelocityTracker");return 0;}
    t->override_strategy=strategy;return static_cast<jlong>(reinterpret_cast<uintptr_t>(t));
}
void vt_dispose(JNIEnv*,jclass,jlong ptr){delete tracker(ptr);}
void vt_clear(JNIEnv*,jclass,jlong ptr){tracker(ptr)->clear();}
void vt_add(JNIEnv* env,jclass,jlong ptr,jobject event) {
    auto* e=androdos::input::native_event(env,event);if(!e)return;  // finalized event: ignored, as the original warns
    tracker(ptr)->add(*e);
}
void vt_compute(JNIEnv*,jclass,jlong ptr,jint units,jfloat max_velocity){tracker(ptr)->compute(units,max_velocity);}
jfloat vt_get(JNIEnv*,jclass,jlong ptr,jint axis,jint id) {
    auto* t=tracker(ptr);
    if(id==-1)id=t->active?*t->active:-1;  // ACTIVE_POINTER_ID
    auto it=t->computed.find({axis,id});return it!=t->computed.end()?it->second:0;
}
jboolean vt_supported(JNIEnv*,jclass,jint axis){return axis==kAxisX || axis==kAxisY || axis==kAxisScroll?JNI_TRUE:JNI_FALSE;}
JNINativeMethod methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeInitialize","(I)J",vt_initialize),
    MAKE_JNI_NATIVE_METHOD("nativeDispose","(J)V",vt_dispose),
    MAKE_JNI_NATIVE_METHOD("nativeClear","(J)V",vt_clear),
    MAKE_JNI_NATIVE_METHOD("nativeAddMovement","(JLandroid/view/MotionEvent;)V",vt_add),
    MAKE_JNI_NATIVE_METHOD("nativeComputeCurrentVelocity","(JIF)V",vt_compute),
    MAKE_JNI_NATIVE_METHOD("nativeGetVelocity","(JII)F",vt_get),
    MAKE_JNI_NATIVE_METHOD("nativeIsAxisSupported","(I)Z",vt_supported)
};
}

bool AndroDosRegisterFrameworkVelocity(JNIEnv* env) {
    auto type=env->FindClass("android/view/VelocityTracker");if(!type)return false;
    const bool okay=env->RegisterNatives(type,methods,sizeof(methods)/sizeof(methods[0]))==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
