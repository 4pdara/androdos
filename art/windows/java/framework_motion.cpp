// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.view.MotionEvent and KeyEvent natives. The original JNI
// (core/jni/android_view_MotionEvent.cpp) wraps libinput's MotionEvent, which
// on Android also links libbinder and AIDL-generated input headers. AndroDos
// implements the same natives over the same data model and rules
// (framework_motion.h): coordinates are stored raw and transformed on read
// (pointer sources take the whole transform, other sources no translation;
// joystick, position and relative-mouse sources none), values are rounded to
// 1/1024 after a transform, axes are packed by bit as in BitSet64, split and
// copy keep libinput's action and history semantics.
#define _CRT_RAND_S  // rand_s: event ids are random, as libinput's IdGenerator
#include <stdlib.h>
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include "framework_motion.h"
#include "framework_parcel.h"

const char* AndroDosKeyCodeLabel(int32_t);
int32_t AndroDosKeyCodeFromLabel(const char*);
namespace androdos::input {
namespace {
constexpr uint32_t kSourceClassPosition=0x8,kSourceClassJoystick=0x10,kSourceMouseRelative=0x00020004;
constexpr int32_t kAxisX=0,kAxisY=1,kAxisPressure=2,kAxisSize=3,kAxisTouchMajor=4,kAxisTouchMinor=5,
    kAxisToolMajor=6,kAxisToolMinor=7,kAxisOrientation=8,kAxisRelativeX=27,kAxisRelativeY=28;
constexpr int32_t kActionMask=0xff,kActionPointerDown=5,kActionPointerUp=6,kActionPointerIndexShift=8,kActionOutside=4;
constexpr int32_t kFlagCanceled=0x20;
constexpr int32_t kPrivateFlagSupportsOrientation=0x80,kPrivateFlagSupportsDirectionalOrientation=0x100;
constexpr int32_t kPrivateFlagMask=kPrivateFlagSupportsOrientation|kPrivateFlagSupportsDirectionalOrientation;
constexpr int32_t kHistoryCurrent=INT32_MIN;
constexpr int kMaxPointerId=31;
uint64_t bit(int32_t axis){return 0x8000000000000000ULL>>axis;}
int index_of(uint64_t bits,int32_t axis){return std::popcount(bits&~(0xffffffffffffffffULL>>axis));}
bool from_source(uint32_t source,uint32_t test){return (source&test)==test;}
bool disregard_transformation(uint32_t source) {
    return from_source(source,kSourceClassJoystick) || from_source(source,kSourceClassPosition) || from_source(source,kSourceMouseRelative);
}
bool disregard_offset(uint32_t source){return !from_source(source,kSourceClassPointer);}
float round_coordinate(float value){return std::round(value*1024.f)/1024.f;}
struct Vec{float x,y;};
Vec apply(const Transform& t,float x,float y) {
    const auto& m=t.m;
    float rx=m[0]*x+m[1]*y+m[2],ry=m[3]*x+m[4]*y+m[5];const float w=m[6]*x+m[7]*y+m[8];
    if(w!=0 && w!=1){rx/=w;ry/=w;}
    return {rx,ry};
}
Transform multiply(const Transform& a,const Transform& b) {
    Transform r;
    for(int i=0;i<3;++i)for(int j=0;j<3;++j){float v=0;for(int k=0;k<3;++k)v+=a.m[i*3+k]*b.m[k*3+j];r.m[i*3+j]=v;}
    return r;
}
Transform inverse(const Transform& t) {
    const auto& m=t.m;
    const float c00=m[4]*m[8]-m[5]*m[7],c01=m[5]*m[6]-m[3]*m[8],c02=m[3]*m[7]-m[4]*m[6];
    const float det=m[0]*c00+m[1]*c01+m[2]*c02;
    Transform r;if(det==0)return r;
    const float d=1.f/det;
    r.m={c00*d,(m[2]*m[7]-m[1]*m[8])*d,(m[1]*m[5]-m[2]*m[4])*d,
         c01*d,(m[0]*m[8]-m[2]*m[6])*d,(m[2]*m[3]-m[0]*m[5])*d,
         c02*d,(m[1]*m[6]-m[0]*m[7])*d,(m[0]*m[4]-m[1]*m[3])*d};
    return r;
}
Vec without_translation(const Transform& t,Vec v) {
    const Vec moved=apply(t,v.x,v.y),origin=apply(t,0,0);
    return {round_coordinate(moved.x-origin.x),round_coordinate(moved.y-origin.y)};
}
float transform_angle(const Transform& t,float radians,bool directional) {
    Vec p=apply(t,std::sin(radians),-std::cos(radians));const Vec origin=apply(t,0,0);
    p.x-=origin.x;p.y-=origin.y;
    if(!directional && p.y>0){p.x=-p.x;p.y=-p.y;}
    return std::atan2(p.x,-p.y);
}
float transform_orientation(const Transform& t,const PointerCoords& c,int32_t flags) {
    if(!(flags&kPrivateFlagSupportsOrientation))return 0;
    return transform_angle(t,c.get(kAxisOrientation),(flags&kPrivateFlagSupportsDirectionalOrientation)!=0);
}
Vec transformed_xy_unchecked(uint32_t source,const Transform& t,Vec xy) {
    if(disregard_offset(source))return without_translation(t,xy);
    const Vec r=apply(t,xy.x,xy.y);return {round_coordinate(r.x),round_coordinate(r.y)};
}
float transformed_axis(int32_t axis,uint32_t source,int32_t flags,const Transform& t,const PointerCoords& c) {
    if(disregard_transformation(source))return c.get(axis);
    if(axis==kAxisX || axis==kAxisY){const Vec xy=transformed_xy_unchecked(source,t,{c.get(kAxisX),c.get(kAxisY)});return axis==kAxisX?xy.x:xy.y;}
    if(axis==kAxisRelativeX || axis==kAxisRelativeY){const Vec r=without_translation(t,{c.get(kAxisRelativeX),c.get(kAxisRelativeY)});return axis==kAxisRelativeX?r.x:r.y;}
    if(axis==kAxisOrientation)return transform_orientation(t,c,flags);
    return c.get(axis);
}
void transform_coords_in_place(PointerCoords& c,uint32_t source,int32_t flags,const Transform& t) {
    if(disregard_transformation(source))return;
    const Vec xy=transformed_xy_unchecked(source,t,{c.get(kAxisX),c.get(kAxisY)});
    c.set(kAxisX,xy.x);c.set(kAxisY,xy.y);
    const Vec r=without_translation(t,{c.get(kAxisRelativeX),c.get(kAxisRelativeY)});
    c.set(kAxisRelativeX,r.x);c.set(kAxisRelativeY,r.y);
    c.set(kAxisOrientation,transform_orientation(t,c,flags));
}
void scale_axis(PointerCoords& c,int32_t axis,float factor){const float v=c.get(axis);if(v!=0)c.set(axis,v*factor);}
}

float PointerCoords::get(int32_t axis) const {
    if(axis<0 || axis>63 || !(bits&bit(axis)))return 0;
    return values[index_of(bits,axis)];
}
void PointerCoords::set(int32_t axis,float value) {
    if(axis<0 || axis>63)return;
    const int index=index_of(bits,axis);
    if(!(bits&bit(axis))) {
        if(value==0)return;  // zero axes are not stored
        const int count=std::popcount(bits);
        if(count>=kMaxAxes)return;  // libinput logs "too many axes" and drops the value
        bits|=bit(axis);
        for(int i=count;i>index;--i)values[i]=values[i-1];
    }
    values[index]=value;
}
MotionEvent::MotionEvent():raw_x_cursor(std::numeric_limits<float>::quiet_NaN()),raw_y_cursor(std::numeric_limits<float>::quiet_NaN()){}

// IdGenerator(Source::OTHER): random sequence bits under the source bits.
int32_t next_event_id() {
    constexpr uint32_t kSourceMask=0xc0000000u,kOther=0xc0000000u;
    unsigned int value=0;
    if(rand_s(&value)!=0){static std::atomic<uint32_t> counter{1};value=counter.fetch_add(1);}
    return static_cast<int32_t>((value&~kSourceMask)|kOther);
}
std::unique_ptr<MotionEvent> make_pointer_event(int32_t device_id,uint32_t source,int32_t action,int32_t action_button,
        int32_t button_state,int32_t tool_type,int64_t down_time,int64_t event_time,float x,float y,float pressure) {
    auto event=std::make_unique<MotionEvent>();
    event->id=next_event_id();event->device_id=device_id;event->source=source;event->action=action;
    event->action_button=action_button;event->button_state=button_state;event->down_time=down_time;
    event->pointers.push_back(PointerProperties{0,tool_type});
    PointerCoords c;c.set(kAxisX,x);c.set(kAxisY,y);c.set(kAxisPressure,pressure);c.set(kAxisSize,pressure>0?0.05f:0);
    event->sample_times.push_back(event_time);event->samples.push_back(c);
    if(source==kSourceMouse){event->raw_x_cursor=x;event->raw_y_cursor=y;}
    return event;
}

namespace {
struct {jclass type=nullptr;jmethodID obtain=nullptr;jfieldID native_ptr=nullptr;} motion;
struct {jfieldID packed_bits,packed_values,x,y,pressure,size,touch_major,touch_minor,tool_major,tool_minor,orientation,relative_x,relative_y,resampled;} coords_class{};
struct {jfieldID id,tool_type;} properties_class{};
jmethodID matrix_get_values=nullptr;
MotionEvent* ev(jlong value){return reinterpret_cast<MotionEvent*>(static_cast<uintptr_t>(value));}
jlong handle(MotionEvent* e){return static_cast<jlong>(reinterpret_cast<uintptr_t>(e));}
void throw_new(JNIEnv* env,const char* type,const char* message) {
    auto klass=env->FindClass(type);if(klass){env->ThrowNew(klass,message);env->DeleteLocalRef(klass);}
}
bool valid_pointer_index(JNIEnv* env,jint index,const MotionEvent& e) {
    if(index<0 || static_cast<size_t>(index)>=e.pointer_count()) {
        const std::string message="invalid pointerIndex "+std::to_string(index)+" for MotionEvent with "+std::to_string(e.pointer_count())+" pointers";
        throw_new(env,"java/lang/IllegalArgumentException",message.c_str());return false;
    }
    return true;
}
bool valid_history(JNIEnv* env,jint position,const MotionEvent& e) {
    if(position<0 || static_cast<size_t>(position)>=e.history_size()) {
        const std::string message="historyPos "+std::to_string(position)+" out of range for MotionEvent with history "+std::to_string(e.history_size());
        throw_new(env,"java/lang/IllegalArgumentException",message.c_str());return false;
    }
    return true;
}
bool valid_array(JNIEnv* env,jobjectArray array,size_t count,const char* null_message,const char* small_message) {
    if(!array){throw_new(env,"java/lang/IllegalArgumentException",null_message);return false;}
    if(static_cast<size_t>(env->GetArrayLength(array))<count){throw_new(env,"java/lang/IllegalArgumentException",small_message);return false;}
    return true;
}
const PointerCoords& sample(const MotionEvent& e,size_t pointer,size_t history){return e.samples[history*e.pointer_count()+pointer];}
float axis_value(const MotionEvent& e,int32_t axis,size_t pointer,size_t history,bool raw) {
    return transformed_axis(axis,e.source,e.flags,raw?e.raw_transform:e.transform,sample(e,pointer,history));
}
PointerCoords coords_from_java(JNIEnv* env,jobject object) {
    PointerCoords out;
    out.set(kAxisX,env->GetFloatField(object,coords_class.x));out.set(kAxisY,env->GetFloatField(object,coords_class.y));
    out.set(kAxisPressure,env->GetFloatField(object,coords_class.pressure));out.set(kAxisSize,env->GetFloatField(object,coords_class.size));
    out.set(kAxisTouchMajor,env->GetFloatField(object,coords_class.touch_major));out.set(kAxisTouchMinor,env->GetFloatField(object,coords_class.touch_minor));
    out.set(kAxisToolMajor,env->GetFloatField(object,coords_class.tool_major));out.set(kAxisToolMinor,env->GetFloatField(object,coords_class.tool_minor));
    out.set(kAxisOrientation,env->GetFloatField(object,coords_class.orientation));
    out.set(kAxisRelativeX,env->GetFloatField(object,coords_class.relative_x));out.set(kAxisRelativeY,env->GetFloatField(object,coords_class.relative_y));
    out.resampled=env->GetBooleanField(object,coords_class.resampled)==JNI_TRUE;
    uint64_t bits=static_cast<uint64_t>(env->GetLongField(object,coords_class.packed_bits));
    if(bits) {
        auto values=static_cast<jfloatArray>(env->GetObjectField(object,coords_class.packed_values));
        if(values) {
            const jsize length=env->GetArrayLength(values);std::vector<jfloat> data(static_cast<size_t>(length));
            if(length)env->GetFloatArrayRegion(values,0,length,data.data());
            for(jsize index=0;bits && index<length;++index){const int axis=std::countl_zero(bits);bits&=~bit(axis);out.set(axis,data[static_cast<size_t>(index)]);}
            env->DeleteLocalRef(values);
        }
    }
    return out;
}
// The packed (non-standard) axes back to the Java PointerCoords.
void packed_to_java(JNIEnv* env,const PointerCoords& raw,uint64_t bits,jobject out) {
    uint64_t out_bits=0;
    if(bits) {
        const int count=std::popcount(bits);
        auto values=static_cast<jfloatArray>(env->GetObjectField(out,coords_class.packed_values));
        if(!values || env->GetArrayLength(values)<count) {
            if(values)env->DeleteLocalRef(values);
            int size=8;while(size<count)size*=2;
            values=env->NewFloatArray(size);if(!values)return;
            env->SetObjectField(out,coords_class.packed_values,values);
        }
        std::vector<jfloat> data;data.reserve(static_cast<size_t>(count));
        while(bits){const int axis=std::countl_zero(bits);bits&=~bit(axis);out_bits|=bit(axis);data.push_back(raw.get(axis));}
        env->SetFloatArrayRegion(values,0,static_cast<jsize>(data.size()),data.data());
        env->DeleteLocalRef(values);
    }
    env->SetLongField(out,coords_class.packed_bits,static_cast<jlong>(out_bits));
}
void add_sample(MotionEvent& e,int64_t time,const PointerCoords* coords) {
    e.sample_times.push_back(time);e.samples.insert(e.samples.end(),coords,coords+e.pointer_count());
}

jlong motion_initialize(JNIEnv* env,jclass,jlong native_ptr,jint device_id,jint source,jint display_id,jint action,jint flags,
        jint edge_flags,jint meta_state,jint button_state,jint classification,jfloat x_offset,jfloat y_offset,jfloat x_precision,
        jfloat y_precision,jlong down_time,jlong event_time,jint pointer_count,jobjectArray properties_array,jobjectArray coords_array) {
    if(pointer_count<1){throw_new(env,"java/lang/IllegalArgumentException","pointerCount must be at least 1");return 0;}
    if(!valid_array(env,properties_array,static_cast<size_t>(pointer_count),"pointerProperties array must not be null","pointerProperties array must be large enough to hold all pointers"))return 0;
    if(!valid_array(env,coords_array,static_cast<size_t>(pointer_count),"pointerCoords array must not be null","pointerCoords array must be large enough to hold all pointers"))return 0;
    Transform transform;transform.set_translation(x_offset,y_offset);
    const Transform inverse_transform=inverse(transform);
    std::vector<PointerProperties> properties;std::vector<PointerCoords> coords;
    for(jint i=0;i<pointer_count;++i) {
        auto p=env->GetObjectArrayElement(properties_array,i);if(!p)return 0;
        properties.push_back(PointerProperties{env->GetIntField(p,properties_class.id),env->GetIntField(p,properties_class.tool_type)});
        env->DeleteLocalRef(p);
        auto c=env->GetObjectArrayElement(coords_array,i);
        if(!c){throw_new(env,"java/lang/NullPointerException","pointerCoords");return 0;}
        coords.push_back(coords_from_java(env,c));env->DeleteLocalRef(c);
        if(coords.back().get(kAxisOrientation)!=0.f)flags|=kPrivateFlagSupportsOrientation|kPrivateFlagSupportsDirectionalOrientation;
        transform_coords_in_place(coords.back(),static_cast<uint32_t>(source),flags,inverse_transform);
    }
    MotionEvent* event=native_ptr?ev(native_ptr):new(std::nothrow) MotionEvent;
    if(!event){throw_new(env,"java/lang/OutOfMemoryError","MotionEvent");return 0;}
    event->id=next_event_id();event->device_id=device_id;event->source=static_cast<uint32_t>(source);event->display_id=display_id;
    event->action=action;event->action_button=0;event->flags=flags;event->edge_flags=edge_flags;event->meta_state=meta_state;
    event->button_state=button_state;event->classification=classification;event->transform=transform;event->raw_transform=Transform{};
    event->x_precision=x_precision;event->y_precision=y_precision;
    event->raw_x_cursor=event->raw_y_cursor=std::numeric_limits<float>::quiet_NaN();
    event->down_time=down_time;event->pointers=std::move(properties);event->sample_times.clear();event->samples.clear();
    add_sample(*event,event_time,coords.data());
    return handle(event);
}
void motion_dispose(JNIEnv*,jclass,jlong native_ptr){delete ev(native_ptr);}
void motion_add_batch(JNIEnv* env,jclass,jlong native_ptr,jlong event_time,jobjectArray coords_array,jint meta_state) {
    auto* e=ev(native_ptr);const size_t count=e->pointer_count();
    if(!valid_array(env,coords_array,count,"pointerCoords array must not be null","pointerCoords array must be large enough to hold all pointers"))return;
    const Transform inverse_transform=inverse(e->transform);
    std::vector<PointerCoords> coords;
    for(size_t i=0;i<count;++i) {
        auto c=env->GetObjectArrayElement(coords_array,static_cast<jsize>(i));
        if(!c){throw_new(env,"java/lang/NullPointerException","pointerCoords");return;}
        coords.push_back(coords_from_java(env,c));env->DeleteLocalRef(c);
        transform_coords_in_place(coords.back(),e->source,e->flags,inverse_transform);
    }
    add_sample(*e,event_time,coords.data());e->meta_state|=meta_state;
}
void motion_get_pointer_coords(JNIEnv* env,jclass,jlong native_ptr,jint pointer,jint history,jobject out) {
    auto* e=ev(native_ptr);
    if(!valid_pointer_index(env,pointer,*e))return;
    if(!out){throw_new(env,"java/lang/IllegalArgumentException","pointerCoords must not be null");return;}
    if(history!=kHistoryCurrent && !valid_history(env,history,*e))return;
    const size_t h=history==kHistoryCurrent?e->history_size():static_cast<size_t>(history);
    const std::pair<int32_t,jfieldID> standard[]={{kAxisX,coords_class.x},{kAxisY,coords_class.y},{kAxisPressure,coords_class.pressure},
        {kAxisSize,coords_class.size},{kAxisTouchMajor,coords_class.touch_major},{kAxisTouchMinor,coords_class.touch_minor},
        {kAxisToolMajor,coords_class.tool_major},{kAxisToolMinor,coords_class.tool_minor},{kAxisOrientation,coords_class.orientation},
        {kAxisRelativeX,coords_class.relative_x},{kAxisRelativeY,coords_class.relative_y}};
    uint64_t rest=sample(*e,static_cast<size_t>(pointer),h).bits;
    for(const auto& [axis,field]:standard){env->SetFloatField(out,field,axis_value(*e,axis,static_cast<size_t>(pointer),h,false));rest&=~bit(axis);}
    packed_to_java(env,sample(*e,static_cast<size_t>(pointer),h),rest,out);
    env->SetBooleanField(out,coords_class.resampled,sample(*e,static_cast<size_t>(pointer),h).resampled?JNI_TRUE:JNI_FALSE);
}
void motion_get_pointer_properties(JNIEnv* env,jclass,jlong native_ptr,jint pointer,jobject out) {
    auto* e=ev(native_ptr);
    if(!valid_pointer_index(env,pointer,*e))return;
    if(!out){throw_new(env,"java/lang/IllegalArgumentException","pointerProperties must not be null");return;}
    env->SetIntField(out,properties_class.id,e->pointers[static_cast<size_t>(pointer)].id);
    env->SetIntField(out,properties_class.tool_type,e->pointers[static_cast<size_t>(pointer)].tool_type);
}
const char* const kAxisLabels[64]={"X","Y","PRESSURE","SIZE","TOUCH_MAJOR","TOUCH_MINOR","TOOL_MAJOR","TOOL_MINOR","ORIENTATION",
    "VSCROLL","HSCROLL","Z","RX","RY","RZ","HAT_X","HAT_Y","LTRIGGER","RTRIGGER","THROTTLE","RUDDER","WHEEL","GAS","BRAKE",
    "DISTANCE","TILT","SCROLL","RELATIVE_X","RELATIVE_Y",nullptr,nullptr,nullptr,"GENERIC_1","GENERIC_2","GENERIC_3","GENERIC_4",
    "GENERIC_5","GENERIC_6","GENERIC_7","GENERIC_8","GENERIC_9","GENERIC_10","GENERIC_11","GENERIC_12","GENERIC_13","GENERIC_14",
    "GENERIC_15","GENERIC_16","GESTURE_X_OFFSET","GESTURE_Y_OFFSET","GESTURE_SCROLL_X_DISTANCE","GESTURE_SCROLL_Y_DISTANCE",
    "GESTURE_PINCH_SCALE_FACTOR","GESTURE_SWIPE_FINGER_COUNT"};
jstring motion_axis_to_string(JNIEnv* env,jclass,jint axis) {
    return axis>=0 && axis<64 && kAxisLabels[axis]?env->NewStringUTF(kAxisLabels[axis]):nullptr;
}
jint motion_axis_from_string(JNIEnv* env,jclass,jstring label) {
    if(!label){throw_new(env,"java/lang/NullPointerException","label");return -1;}
    const char* text=env->GetStringUTFChars(label,nullptr);if(!text)return -1;
    jint result=-1;
    for(int axis=0;axis<64;++axis)if(kAxisLabels[axis] && std::strcmp(kAxisLabels[axis],text)==0){result=axis;break;}
    env->ReleaseStringUTFChars(label,text);return result;
}
jint motion_get_pointer_id(JNIEnv* env,jclass,jlong native_ptr,jint pointer) {
    auto* e=ev(native_ptr);return valid_pointer_index(env,pointer,*e)?e->pointers[static_cast<size_t>(pointer)].id:-1;
}
jint motion_get_tool_type(JNIEnv* env,jclass,jlong native_ptr,jint pointer) {
    auto* e=ev(native_ptr);return valid_pointer_index(env,pointer,*e)?e->pointers[static_cast<size_t>(pointer)].tool_type:-1;
}
jlong motion_get_event_time(JNIEnv* env,jclass,jlong native_ptr,jint history) {
    auto* e=ev(native_ptr);
    if(history==kHistoryCurrent)return e->sample_times.back();
    return valid_history(env,history,*e)?e->sample_times[static_cast<size_t>(history)]:0;
}
jfloat axis_common(JNIEnv* env,jlong native_ptr,jint axis,jint pointer,jint history,bool raw) {
    auto* e=ev(native_ptr);
    if(!valid_pointer_index(env,pointer,*e))return 0;
    if(history==kHistoryCurrent)return axis_value(*e,axis,static_cast<size_t>(pointer),e->history_size(),raw);
    return valid_history(env,history,*e)?axis_value(*e,axis,static_cast<size_t>(pointer),static_cast<size_t>(history),raw):0;
}
jfloat motion_get_raw_axis(JNIEnv* env,jclass,jlong p,jint axis,jint pointer,jint history){return axis_common(env,p,axis,pointer,history,true);}
jfloat motion_get_axis(JNIEnv* env,jclass,jlong p,jint axis,jint pointer,jint history){return axis_common(env,p,axis,pointer,history,false);}
bool matrix_values(JNIEnv* env,jobject matrix,Transform& out) {
    if(!matrix){throw_new(env,"java/lang/NullPointerException","matrix");return false;}
    // Resolved on first use: looking the method up initializes Matrix, whose
    // natives the resource module registers after the engine's.
    if(!matrix_get_values) {
        auto type=env->GetObjectClass(matrix);if(!type)return false;
        matrix_get_values=env->GetMethodID(type,"getValues","([F)V");env->DeleteLocalRef(type);
        if(!matrix_get_values)return false;
    }
    auto values=env->NewFloatArray(9);if(!values)return false;
    env->CallVoidMethod(matrix,matrix_get_values,values);
    if(!env->ExceptionCheck())env->GetFloatArrayRegion(values,0,9,out.m.data());
    env->DeleteLocalRef(values);return !env->ExceptionCheck();
}
// transform: keep raw values, compose the event transform.
void motion_transform(JNIEnv* env,jclass,jlong native_ptr,jobject matrix) {
    Transform t;if(!matrix_values(env,matrix,t))return;
    auto* e=ev(native_ptr);e->transform=multiply(t,e->transform);
}
// applyTransform: transform every stored sample and the cursor.
void motion_apply_transform(JNIEnv* env,jclass,jlong native_ptr,jobject matrix) {
    Transform t;if(!matrix_values(env,matrix,t))return;
    auto* e=ev(native_ptr);
    for(auto& c:e->samples)transform_coords_in_place(c,e->source,e->flags,t);
    if(!std::isnan(e->raw_x_cursor) && !std::isnan(e->raw_y_cursor)){const Vec v=apply(t,e->raw_x_cursor,e->raw_y_cursor);e->raw_x_cursor=v.x;e->raw_y_cursor=v.y;}
}
void copy_from(MotionEvent& dest,const MotionEvent& source,bool keep_history) {
    if(&dest==&source)return;
    auto pointers=source.pointers;
    std::vector<int64_t> times;std::vector<PointerCoords> samples;
    if(keep_history){times=source.sample_times;samples=source.samples;}
    else {
        times.push_back(source.sample_times.back());
        const size_t start=source.history_size()*source.pointer_count();
        samples.assign(source.samples.begin()+static_cast<ptrdiff_t>(start),source.samples.begin()+static_cast<ptrdiff_t>(start+source.pointer_count()));
    }
    dest=source;dest.pointers=std::move(pointers);dest.sample_times=std::move(times);dest.samples=std::move(samples);
}
jlong motion_copy(jlong dest_ptr,jlong source_ptr,jboolean keep_history) {
    MotionEvent* dest=dest_ptr?ev(dest_ptr):new(std::nothrow) MotionEvent;
    if(!dest)return 0;
    copy_from(*dest,*ev(source_ptr),keep_history==JNI_TRUE);return handle(dest);
}
// libinput's MotionEvent::split and resolveActionForSplitMotionEvent.
jlong motion_split(jlong dest_ptr,jlong source_ptr,jint id_bits) {
    const MotionEvent& source=*ev(source_ptr);
    auto selected=[&](int32_t id){return id>=0 && id<=kMaxPointerId && (static_cast<uint32_t>(id_bits)>>id)&1u;};
    std::vector<PointerProperties> pointers;std::vector<PointerCoords> samples;
    for(const auto& p:source.pointers)if(selected(p.id))pointers.push_back(p);
    for(size_t i=0;i<source.samples.size();++i)if(selected(source.pointers[i%source.pointer_count()].id))samples.push_back(source.samples[i]);
    int32_t action=source.action;const int32_t masked=action&kActionMask;
    if(!pointers.empty() && (masked==kActionPointerDown || masked==kActionPointerUp)) {
        const size_t action_index=static_cast<size_t>((action>>kActionPointerIndexShift)&0xff);
        const int32_t affected=action_index<source.pointer_count()?source.pointers[action_index].id:-1;
        int split_index=-1;
        for(size_t i=0;i<pointers.size();++i)if(pointers[i].id==affected){split_index=static_cast<int>(i);break;}
        if(split_index<0)action=kActionMove;
        else if(pointers.size()>1)action=masked|(split_index<<kActionPointerIndexShift);
        else if(masked==kActionPointerUp)action=(source.flags&kFlagCanceled)?kActionCancel:kActionUp;
        else action=kActionDown;
    }
    MotionEvent* dest=dest_ptr?ev(dest_ptr):new(std::nothrow) MotionEvent;
    if(!dest)return 0;
    if(dest!=&source)*dest=source;
    dest->id=next_event_id();dest->action=action;dest->pointers=std::move(pointers);dest->samples=std::move(samples);
    dest->sample_times=source.sample_times;
    return handle(dest);
}
jint motion_get_id(jlong p){return ev(p)->id;}
jint motion_get_device_id(jlong p){return ev(p)->device_id;}
jint motion_get_source(jlong p){return static_cast<jint>(ev(p)->source);}
void motion_set_source(jlong p,jint source){ev(p)->source=static_cast<uint32_t>(source);}
jint motion_get_display_id(jlong p){return ev(p)->display_id;}
void motion_set_display_id(jlong p,jint id){ev(p)->display_id=id;}
jint motion_get_action(jlong p){return ev(p)->action;}
void motion_set_action(jlong p,jint action){ev(p)->action=action;}
jint motion_get_action_button(jlong p){return ev(p)->action_button;}
void motion_set_action_button(jlong p,jint button){ev(p)->action_button=button;}
jboolean motion_is_touch(jlong p) {
    const auto* e=ev(p);
    if(!from_source(e->source,kSourceClassPointer))return JNI_FALSE;
    switch(e->action&kActionMask) {
    case kActionDown:case kActionMove:case kActionUp:case kActionPointerDown:case kActionPointerUp:case kActionCancel:case kActionOutside:return JNI_TRUE;
    default:return JNI_FALSE;
    }
}
jint motion_get_flags(jlong p){return ev(p)->flags&~kPrivateFlagMask;}
void motion_set_flags(jlong p,jint flags){auto* e=ev(p);e->flags=(flags&~kPrivateFlagMask)|(e->flags&kPrivateFlagMask);}
jint motion_get_edge_flags(jlong p){return ev(p)->edge_flags;}
void motion_set_edge_flags(jlong p,jint flags){ev(p)->edge_flags=flags;}
jint motion_get_meta_state(jlong p){return ev(p)->meta_state;}
jint motion_get_button_state(jlong p){return ev(p)->button_state;}
void motion_set_button_state(jlong p,jint state){ev(p)->button_state=state;}
jint motion_get_classification(jlong p){return ev(p)->classification;}
void motion_offset_location(jlong p,jfloat dx,jfloat dy){auto* e=ev(p);e->transform.set_translation(e->transform.tx()+dx,e->transform.ty()+dy);}
jfloat motion_get_raw_x_offset(jlong p){auto* e=ev(p);return multiply(e->transform,inverse(e->raw_transform)).tx();}
jfloat motion_get_raw_y_offset(jlong p){auto* e=ev(p);return multiply(e->transform,inverse(e->raw_transform)).ty();}
jfloat motion_get_x_precision(jlong p){return ev(p)->x_precision;}
jfloat motion_get_y_precision(jlong p){return ev(p)->y_precision;}
jfloat motion_get_x_cursor(jlong p){auto* e=ev(p);return round_coordinate(apply(e->transform,e->raw_x_cursor,e->raw_y_cursor).x);}
jfloat motion_get_y_cursor(jlong p){auto* e=ev(p);return round_coordinate(apply(e->transform,e->raw_x_cursor,e->raw_y_cursor).y);}
void motion_set_cursor(jlong p,jfloat x,jfloat y){auto* e=ev(p);const Vec v=apply(inverse(e->transform),x,y);e->raw_x_cursor=v.x;e->raw_y_cursor=v.y;}
jlong motion_get_down_time(jlong p){return ev(p)->down_time;}
void motion_set_down_time(jlong p,jlong time){ev(p)->down_time=time;}
jint motion_get_pointer_count(jlong p){return static_cast<jint>(ev(p)->pointer_count());}
jint motion_find_pointer_index(jlong p,jint id) {
    const auto* e=ev(p);
    for(size_t i=0;i<e->pointers.size();++i)if(e->pointers[i].id==id)return static_cast<jint>(i);
    return -1;
}
jint motion_get_history_size(jlong p){return static_cast<jint>(ev(p)->history_size());}
void motion_scale(jlong p,jfloat factor) {
    auto* e=ev(p);
    e->transform.set_translation(e->transform.tx()*factor,e->transform.ty()*factor);
    e->raw_transform.set_translation(e->raw_transform.tx()*factor,e->raw_transform.ty()*factor);
    e->x_precision*=factor;e->y_precision*=factor;
    for(auto& c:e->samples) {
        for(int32_t axis:{kAxisX,kAxisY,kAxisTouchMajor,kAxisTouchMinor,kAxisToolMajor,kAxisToolMinor,kAxisRelativeX,kAxisRelativeY})scale_axis(c,axis,factor);
    }
}
// ui::Transform orientation of the event transform, inverted (window to display).
jint motion_get_surface_rotation(jlong p) {
    const auto& m=ev(p)->transform.m;const float a=m[0],b=m[1],c=m[3],d=m[4];
    if(b==0 && c==0){if(a>0 && d>0)return 0;if(a<0 && d<0)return 2;return -1;}
    if(a==0 && d==0){if(b<0 && c>0)return 3;if(b>0 && c<0)return 1;}
    return -1;
}
// KeyEvent: ids come from the same generator; key-code labels from the
// original InputEventLabels table (framework_keys.cpp). An unknown label is
// KEYCODE_UNKNOWN (0), as the original JNI returns.
jint key_next_id(JNIEnv*,jclass){return next_event_id();}
jstring key_code_to_string(JNIEnv* env,jclass,jint code){const char* label=AndroDosKeyCodeLabel(code);return label?env->NewStringUTF(label):nullptr;}
jint key_code_from_string(JNIEnv* env,jclass,jstring label) {
    if(!label){throw_new(env,"java/lang/NullPointerException","label");return 0;}
    const char* text=env->GetStringUTFChars(label,nullptr);if(!text)return 0;
    const int32_t code=AndroDosKeyCodeFromLabel(text);env->ReleaseStringUTFChars(label,text);
    return code<0?0:code;
}

// Parcels: every field in the order of the struct, so an event read back is
// the event written (the byte layout is this engine's, not libinput's).
void motion_write(JNIEnv* env,jclass,jlong p,jobject parcel) {
    androdos_parcel::Data data(env,parcel);if(!data)return;
    const auto* e=ev(p);
    if(!e){throw_new(env,"java/lang/RuntimeException","Failed to write MotionEvent parcel.");return;}
    const int32_t numbers[]={static_cast<int32_t>(e->pointers.size()),static_cast<int32_t>(e->sample_times.size()),e->id,e->device_id,static_cast<int32_t>(e->source),
        e->display_id,e->action,e->action_button,e->flags,e->edge_flags,e->meta_state,e->button_state,e->classification};
    const float positions[]={e->x_precision,e->y_precision,e->raw_x_cursor,e->raw_y_cursor};
    data.write(numbers);data.write(e->transform);data.write(e->raw_transform);data.write(positions);data.write(e->down_time);
    data.write(e->pointers.data(),e->pointers.size());data.write(e->sample_times.data(),e->sample_times.size());
    for(const auto& s:e->samples){data.write(s.bits);data.write(s.values);data.write(int32_t{s.resampled});}
}
bool motion_read_fields(androdos_parcel::Data& data,MotionEvent& e) {
    int32_t numbers[13]{};float positions[4]{};
    if(!data.read(numbers) || numbers[0]<1 || numbers[0]>16 || numbers[1]<1 || numbers[1]>65536)return false;  // MAX_POINTERS, MAX_SAMPLES
    const auto pointers=static_cast<size_t>(numbers[0]),times=static_cast<size_t>(numbers[1]);
    e.id=numbers[2];e.device_id=numbers[3];e.source=static_cast<uint32_t>(numbers[4]);e.display_id=numbers[5];e.action=numbers[6];e.action_button=numbers[7];
    e.flags=numbers[8];e.edge_flags=numbers[9];e.meta_state=numbers[10];e.button_state=numbers[11];e.classification=numbers[12];
    if(!data.read(e.transform) || !data.read(e.raw_transform) || !data.read(positions) || !data.read(e.down_time))return false;
    e.x_precision=positions[0];e.y_precision=positions[1];e.raw_x_cursor=positions[2];e.raw_y_cursor=positions[3];
    e.pointers.resize(pointers);if(!data.read(e.pointers.data(),pointers))return false;
    e.sample_times.resize(times);if(!data.read(e.sample_times.data(),times))return false;
    e.samples.clear();
    for(size_t i=0;i<pointers*times;++i) {  // grown as they are read: a short parcel ends it
        PointerCoords s;int32_t resampled=0;if(!data.read(s.bits) || !data.read(s.values) || !data.read(resampled))return false;
        s.resampled=resampled!=0;e.samples.push_back(s);
    }
    return true;
}
jlong motion_read(JNIEnv* env,jclass,jlong p,jobject parcel) {
    androdos_parcel::Data data(env,parcel);if(!data)return 0;
    auto* e=p?ev(p):new MotionEvent;
    if(motion_read_fields(data,*e))return handle(e);
    if(!p)delete e;
    throw_new(env,"java/lang/RuntimeException","Failed to read MotionEvent parcel.");return 0;
}

JNINativeMethod motion_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeWriteToParcel","(JLandroid/os/Parcel;)V",motion_write),
    MAKE_JNI_NATIVE_METHOD("nativeReadFromParcel","(JLandroid/os/Parcel;)J",motion_read),
    MAKE_JNI_NATIVE_METHOD("nativeInitialize","(JIIIIIIIIIFFFFJJI[Landroid/view/MotionEvent$PointerProperties;[Landroid/view/MotionEvent$PointerCoords;)J",motion_initialize),
    MAKE_JNI_NATIVE_METHOD("nativeDispose","(J)V",motion_dispose),
    MAKE_JNI_NATIVE_METHOD("nativeAddBatch","(JJ[Landroid/view/MotionEvent$PointerCoords;I)V",motion_add_batch),
    MAKE_JNI_NATIVE_METHOD("nativeAxisToString","(I)Ljava/lang/String;",motion_axis_to_string),
    MAKE_JNI_NATIVE_METHOD("nativeAxisFromString","(Ljava/lang/String;)I",motion_axis_from_string),
    MAKE_JNI_NATIVE_METHOD("nativeGetPointerProperties","(JILandroid/view/MotionEvent$PointerProperties;)V",motion_get_pointer_properties),
    MAKE_JNI_NATIVE_METHOD("nativeGetPointerCoords","(JIILandroid/view/MotionEvent$PointerCoords;)V",motion_get_pointer_coords),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetPointerId","(JI)I",motion_get_pointer_id),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetToolType","(JI)I",motion_get_tool_type),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetEventTimeNanos","(JI)J",motion_get_event_time),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetRawAxisValue","(JIII)F",motion_get_raw_axis),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetAxisValue","(JIII)F",motion_get_axis),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeTransform","(JLandroid/graphics/Matrix;)V",motion_transform),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeApplyTransform","(JLandroid/graphics/Matrix;)V",motion_apply_transform),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeCopy","(JJZ)J",motion_copy),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeSplit","(JJI)J",motion_split),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetId","(J)I",motion_get_id),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetDeviceId","(J)I",motion_get_device_id),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetSource","(J)I",motion_get_source),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeSetSource","(JI)V",motion_set_source),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetDisplayId","(J)I",motion_get_display_id),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeSetDisplayId","(JI)V",motion_set_display_id),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetAction","(J)I",motion_get_action),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeSetAction","(JI)V",motion_set_action),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetActionButton","(J)I",motion_get_action_button),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeSetActionButton","(JI)V",motion_set_action_button),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeIsTouchEvent","(J)Z",motion_is_touch),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetFlags","(J)I",motion_get_flags),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeSetFlags","(JI)V",motion_set_flags),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetEdgeFlags","(J)I",motion_get_edge_flags),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeSetEdgeFlags","(JI)V",motion_set_edge_flags),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetMetaState","(J)I",motion_get_meta_state),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetButtonState","(J)I",motion_get_button_state),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeSetButtonState","(JI)V",motion_set_button_state),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetClassification","(J)I",motion_get_classification),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeOffsetLocation","(JFF)V",motion_offset_location),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetRawXOffset","(J)F",motion_get_raw_x_offset),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetRawYOffset","(J)F",motion_get_raw_y_offset),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetXPrecision","(J)F",motion_get_x_precision),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetYPrecision","(J)F",motion_get_y_precision),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetXCursorPosition","(J)F",motion_get_x_cursor),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetYCursorPosition","(J)F",motion_get_y_cursor),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeSetCursorPosition","(JFF)V",motion_set_cursor),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetDownTimeNanos","(J)J",motion_get_down_time),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeSetDownTimeNanos","(JJ)V",motion_set_down_time),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetPointerCount","(J)I",motion_get_pointer_count),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeFindPointerIndex","(JI)I",motion_find_pointer_index),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetHistorySize","(J)I",motion_get_history_size),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeScale","(JF)V",motion_scale),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetSurfaceRotation","(J)I",motion_get_surface_rotation)
};
JNINativeMethod key_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeNextId","()I",key_next_id),
    MAKE_JNI_NATIVE_METHOD("nativeKeyCodeToString","(I)Ljava/lang/String;",key_code_to_string),
    MAKE_JNI_NATIVE_METHOD("nativeKeyCodeFromString","(Ljava/lang/String;)I",key_code_from_string)
};
bool bind(JNIEnv* env,const char* name,const JNINativeMethod* methods,size_t count) {
    auto type=env->FindClass(name);if(!type)return false;
    const bool okay=env->RegisterNatives(type,methods,static_cast<jint>(count))==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
}

float axis_value(const MotionEvent& event,int32_t axis,size_t pointer,size_t history) {
    return transformed_axis(axis,event.source,event.flags,event.transform,event.samples[history*event.pointer_count()+pointer]);
}
float raw_axis_value(const MotionEvent& event,int32_t axis,size_t pointer,size_t history) {
    return transformed_axis(axis,event.source,event.flags,event.raw_transform,event.samples[history*event.pointer_count()+pointer]);
}
MotionEvent* native_event(JNIEnv* env,jobject event) {
    return event && motion.native_ptr?ev(env->GetLongField(event,motion.native_ptr)):nullptr;
}
jobject obtain_java_event(JNIEnv* env,std::unique_ptr<MotionEvent> event) {
    if(!event)return nullptr;
    auto object=env->CallStaticObjectMethod(motion.type,motion.obtain);
    if(env->ExceptionCheck() || !object)return nullptr;
    delete ev(env->GetLongField(object,motion.native_ptr));
    env->SetLongField(object,motion.native_ptr,handle(event.release()));
    return object;
}
}

bool AndroDosRegisterFrameworkMotion(JNIEnv* env) {
    using namespace androdos::input;
    if(!bind(env,"android/view/MotionEvent",motion_methods,sizeof(motion_methods)/sizeof(motion_methods[0])))return false;
    if(!bind(env,"android/view/KeyEvent",key_methods,sizeof(key_methods)/sizeof(key_methods[0])))return false;
    auto type=env->FindClass("android/view/MotionEvent");if(!type)return false;
    motion.type=static_cast<jclass>(env->NewGlobalRef(type));env->DeleteLocalRef(type);if(!motion.type)return false;
    motion.obtain=env->GetStaticMethodID(motion.type,"obtain","()Landroid/view/MotionEvent;");
    motion.native_ptr=env->GetFieldID(motion.type,"mNativePtr","J");
    auto coords=env->FindClass("android/view/MotionEvent$PointerCoords");if(!coords)return false;
    coords_class={env->GetFieldID(coords,"mPackedAxisBits","J"),env->GetFieldID(coords,"mPackedAxisValues","[F"),
        env->GetFieldID(coords,"x","F"),env->GetFieldID(coords,"y","F"),env->GetFieldID(coords,"pressure","F"),
        env->GetFieldID(coords,"size","F"),env->GetFieldID(coords,"touchMajor","F"),env->GetFieldID(coords,"touchMinor","F"),
        env->GetFieldID(coords,"toolMajor","F"),env->GetFieldID(coords,"toolMinor","F"),env->GetFieldID(coords,"orientation","F"),
        env->GetFieldID(coords,"relativeX","F"),env->GetFieldID(coords,"relativeY","F"),env->GetFieldID(coords,"isResampled","Z")};
    env->DeleteLocalRef(coords);
    auto properties=env->FindClass("android/view/MotionEvent$PointerProperties");if(!properties)return false;
    properties_class={env->GetFieldID(properties,"id","I"),env->GetFieldID(properties,"toolType","I")};
    env->DeleteLocalRef(properties);
    return motion.obtain && motion.native_ptr && coords_class.resampled && properties_class.tool_type && !env->ExceptionCheck();
}
