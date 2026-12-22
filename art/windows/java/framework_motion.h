// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The native MotionEvent behind android.view.MotionEvent (framework_motion.cpp),
// shared with the input dispatcher (framework_input.cpp). The data model is
// libinput's: pointer properties, per-sample pointer coordinates with packed
// axes, the event transform (display to window) and the raw transform.
#pragma once
#include <jni.h>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace androdos::input {
// AINPUT_SOURCE_* and AMOTION_EVENT_* values used by the host.
constexpr uint32_t kSourceClassPointer=0x2,kSourceTouchscreen=0x1002,kSourceMouse=0x2002;
constexpr int32_t kActionDown=0,kActionUp=1,kActionMove=2,kActionCancel=3,kActionHoverMove=7,
    kActionHoverEnter=9,kActionHoverExit=10,kActionButtonPress=11,kActionButtonRelease=12;
constexpr int32_t kToolTypeFinger=1,kToolTypeMouse=3;
constexpr int32_t kButtonPrimary=1;
constexpr int kMaxAxes=30;
// A 3x3 row-major matrix (Skia/android.graphics.Matrix order), as ui::Transform.
struct Transform {
    std::array<float,9> m{1,0,0,0,1,0,0,0,1};
    float tx() const {return m[2];}
    float ty() const {return m[5];}
    void set_translation(float x,float y){m[2]=x;m[5]=y;}
};
struct PointerCoords {
    uint64_t bits=0;std::array<float,kMaxAxes> values{};bool resampled=false;
    float get(int32_t axis) const;
    void set(int32_t axis,float value);
};
struct PointerProperties{int32_t id=0;int32_t tool_type=0;};
struct MotionEvent {
    int32_t id=0,device_id=0;uint32_t source=0;int32_t display_id=0;
    int32_t action=0,action_button=0,flags=0,edge_flags=0,meta_state=0,button_state=0,classification=0;
    Transform transform,raw_transform;float x_precision=1,y_precision=1;
    float raw_x_cursor,raw_y_cursor;  // NaN when the event has no cursor
    int64_t down_time=0;
    std::vector<PointerProperties> pointers;std::vector<int64_t> sample_times;std::vector<PointerCoords> samples;
    MotionEvent();
    size_t pointer_count() const {return pointers.size();}
    size_t history_size() const {return sample_times.empty()?0:sample_times.size()-1;}
};
int32_t next_event_id();
// One-pointer event in window coordinates (identity transforms), as the input
// dispatcher sends to a window at the display origin.
std::unique_ptr<MotionEvent> make_pointer_event(int32_t device_id,uint32_t source,int32_t action,int32_t action_button,
    int32_t button_state,int32_t tool_type,int64_t down_time,int64_t event_time,float x,float y,float pressure);
// The axis value of a pointer in a sample (history index; history_size() is
// the current sample), through the event transform as getHistoricalAxisValue.
float axis_value(const MotionEvent& event,int32_t axis,size_t pointer,size_t history);
// The same through the raw transform, as getHistoricalRawAxisValue.
float raw_axis_value(const MotionEvent& event,int32_t axis,size_t pointer,size_t history);
// The native MotionEvent of a Java MotionEvent (null when disposed).
MotionEvent* native_event(JNIEnv* env,jobject event);
// android_view_MotionEvent_obtainFromNative: a Java MotionEvent owning event.
jobject obtain_java_event(JNIEnv* env,std::unique_ptr<MotionEvent> event);
}
