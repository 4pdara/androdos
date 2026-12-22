// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The natives of android.hardware.camera2.impl.CameraMetadataNative
// (android_hardware_camera2_CameraMetadata.cpp over libcamera_client's
// CameraMetadata): an ordered table of tag -> bytes, as the Java side marshals
// them. There are no vendor tags. Also CameraDeviceImpl's reader of the result
// queue: the camera service here (HostCameraService) is in this process and
// hands every result over as an object, so its queue stays empty.
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace {
enum Type:uint8_t {kByte,kInt32,kFloat,kInt64,kDouble,kRational};
constexpr size_t kSizes[]={1,4,4,8,8,8};
struct Tag {uint32_t number;Type type;const char* name;};
constexpr Tag kTags[]={
#include "camera_metadata_tags.inc"
};
using Values=std::map<uint32_t,std::vector<uint8_t>>;

void throw_new(JNIEnv* env,const char* type,const std::string& message) {
    if(jclass c=env->FindClass(type)){env->ThrowNew(c,message.c_str());env->DeleteLocalRef(c);}
}
void throw_argument(JNIEnv* env,const std::string& message){throw_new(env,"java/lang/IllegalArgumentException",message);}
const Tag* find(uint32_t number) {
    const Tag* end=std::end(kTags);
    const Tag* at=std::lower_bound(std::begin(kTags),end,number,[](const Tag& tag,uint32_t wanted){return tag.number<wanted;});
    return at!=end && at->number==number?at:nullptr;
}
Values* values_of(JNIEnv* env,jlong pointer) {
    auto* values=reinterpret_cast<Values*>(pointer);
    if(!values)throw_new(env,"java/lang/IllegalStateException","Metadata object was already closed");
    return values;
}

jlong allocate(JNIEnv*,jclass){return reinterpret_cast<jlong>(new Values);}
jlong allocate_copy(JNIEnv* env,jclass,jlong pointer){const Values* from=values_of(env,pointer);return from?reinterpret_cast<jlong>(new Values(*from)):0;}
void update(JNIEnv* env,jclass,jlong to,jlong from) {
    Values* target=values_of(env,to);const Values* source=target?values_of(env,from):nullptr;if(!source)return;
    for(const auto& [tag,bytes]:*source)(*target)[tag]=bytes;
}
void close(JNIEnv*,jclass,jlong pointer){delete reinterpret_cast<Values*>(pointer);}
void swap(JNIEnv* env,jclass,jlong one,jlong other) {
    Values* a=values_of(env,one);Values* b=a?values_of(env,other):nullptr;if(b)a->swap(*b);
}
void set_vendor(JNIEnv*,jclass,jlong,jlong){}
jboolean is_empty(JNIEnv* env,jclass,jlong pointer){const Values* values=values_of(env,pointer);return !values || values->empty()?JNI_TRUE:JNI_FALSE;}
jint entry_count(JNIEnv* env,jclass,jlong pointer){const Values* values=values_of(env,pointer);return values?static_cast<jint>(values->size()):0;}
jlong buffer_size(JNIEnv* env,jclass,jlong pointer) {
    const Values* values=values_of(env,pointer);if(!values)return 0;
    size_t size=0;for(const auto& [tag,bytes]:*values)size+=16+bytes.size();
    return static_cast<jlong>(size);
}
jbyteArray read_values(JNIEnv* env,jclass,jint tag,jlong pointer) {
    const Values* values=values_of(env,pointer);if(!values)return nullptr;
    if(!find(static_cast<uint32_t>(tag))){throw_argument(env,"Tag ("+std::to_string(tag)+") did not have a type");return nullptr;}
    const auto at=values->find(static_cast<uint32_t>(tag));if(at==values->end())return nullptr;
    const auto size=static_cast<jsize>(at->second.size());jbyteArray out=env->NewByteArray(size);
    if(out)env->SetByteArrayRegion(out,0,size,reinterpret_cast<const jbyte*>(at->second.data()));
    return out;
}
void write_values(JNIEnv* env,jclass,jint tag,jbyteArray source,jlong pointer) {
    Values* values=values_of(env,pointer);if(!values)return;
    const Tag* known=find(static_cast<uint32_t>(tag));
    if(!known){throw_argument(env,"Tag ("+std::to_string(tag)+") did not have a type");return;}
    if(!source){values->erase(known->number);return;}
    std::vector<uint8_t> bytes(static_cast<size_t>(env->GetArrayLength(source)));
    if(bytes.size()%kSizes[known->type]){throw_argument(env,"Expected byte array size to be divisible by "+std::to_string(kSizes[known->type]));return;}
    env->GetByteArrayRegion(source,0,static_cast<jsize>(bytes.size()),reinterpret_cast<jbyte*>(bytes.data()));
    (*values)[known->number]=std::move(bytes);
}
void dump(JNIEnv*,jclass,jlong){}  // what a camera sees is not logged
jobject vendor_keys(JNIEnv*,jclass,jlong,jclass){return nullptr;}  // as without a vendor's tag descriptor
jint setup_vendor_tags(JNIEnv*,jclass){return 0;}
jint tag_of(JNIEnv* env,jstring name) {
    if(!name){throw_new(env,"java/lang/NullPointerException","keyName");return 0;}
    const char* text=env->GetStringUTFChars(name,nullptr);if(!text)return 0;
    const std::string wanted=text;env->ReleaseStringUTFChars(name,text);
    static const auto& names=*new std::map<std::string_view,uint32_t>([]{std::map<std::string_view,uint32_t> all;for(const Tag& tag:kTags)all.emplace(tag.name,tag.number);return all;}());
    const auto at=names.find(wanted);if(at!=names.end())return static_cast<jint>(at->second);
    throw_argument(env,"Could not find tag for key '"+wanted+"')");return 0;
}
jint type_of(JNIEnv* env,jint tag) {
    if(const Tag* known=find(static_cast<uint32_t>(tag)))return known->type;
    throw_argument(env,"Could not get type for tag "+std::to_string(tag));return -1;
}
jint tag_from_key(JNIEnv* env,jclass,jstring name,jlong){return tag_of(env,name);}
jint tag_from_key_local(JNIEnv* env,jclass,jlong,jstring name){return tag_of(env,name);}
jint type_from_tag(JNIEnv* env,jclass,jint tag,jlong){return type_of(env,tag);}
jint type_from_tag_local(JNIEnv* env,jclass,jlong,jint tag){return type_of(env,tag);}

// A parcel holds one byte array: tag, length and bytes of every entry.
void write_to_parcel(JNIEnv* env,jclass,jobject parcel,jlong pointer) {
    const Values* values=parcel?values_of(env,pointer):nullptr;if(!values)return;
    std::vector<uint8_t> all;
    const auto number=[&](uint32_t value){for(int i=0;i<4;++i)all.push_back(static_cast<uint8_t>(value>>(8*i)));};
    for(const auto& [tag,bytes]:*values){number(tag);number(static_cast<uint32_t>(bytes.size()));all.insert(all.end(),bytes.begin(),bytes.end());}
    jbyteArray out=env->NewByteArray(static_cast<jsize>(all.size()));if(!out)return;
    env->SetByteArrayRegion(out,0,static_cast<jsize>(all.size()),reinterpret_cast<const jbyte*>(all.data()));
    jclass type=env->GetObjectClass(parcel);jmethodID write=env->GetMethodID(type,"writeByteArray","([B)V");
    if(write)env->CallVoidMethod(parcel,write,out);
    env->DeleteLocalRef(type);env->DeleteLocalRef(out);
}
void read_from_parcel(JNIEnv* env,jclass,jobject parcel,jlong pointer) {
    Values* values=parcel?values_of(env,pointer):nullptr;if(!values)return;
    jclass type=env->GetObjectClass(parcel);jmethodID read=env->GetMethodID(type,"createByteArray","()[B");env->DeleteLocalRef(type);
    auto in=read?static_cast<jbyteArray>(env->CallObjectMethod(parcel,read)):nullptr;if(env->ExceptionCheck())return;
    std::vector<uint8_t> all(in?static_cast<size_t>(env->GetArrayLength(in)):0);
    if(in)env->GetByteArrayRegion(in,0,static_cast<jsize>(all.size()),reinterpret_cast<jbyte*>(all.data()));
    Values made;size_t at=0;
    const auto number=[&]{uint32_t value=0;for(int i=0;i<4;++i)value|=static_cast<uint32_t>(all[at++])<<(8*i);return value;};
    while(at<all.size()) {
        const uint32_t tag=all.size()-at>=8?number():0xFFFFFFFFu;const Tag* known=find(tag);
        const size_t size=known?number():0;
        if(!known || size>all.size()-at || size%kSizes[known->type]){throw_new(env,"android/os/BadParcelableException","Not camera metadata");return;}
        made[tag].assign(all.begin()+static_cast<ptrdiff_t>(at),all.begin()+static_cast<ptrdiff_t>(at+size));at+=size;
    }
    values->swap(made);
}
const JNINativeMethod metadata_methods[]={
    MAKE_JNI_FAST_NATIVE_METHOD("nativeAllocate","()J",allocate),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeAllocateCopy","(J)J",allocate_copy),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeUpdate","(JJ)V",update),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeWriteToParcel","(Landroid/os/Parcel;J)V",write_to_parcel),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeReadFromParcel","(Landroid/os/Parcel;J)V",read_from_parcel),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeSwap","(JJ)V",swap),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeSetVendorId","(JJ)V",set_vendor),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeClose","(J)V",close),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeIsEmpty","(J)Z",is_empty),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetEntryCount","(J)I",entry_count),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetBufferSize","(J)J",buffer_size),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeReadValues","(IJ)[B",read_values),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeWriteValues","(I[BJ)V",write_values),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeDump","(J)V",dump),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetAllVendorKeys","(JLjava/lang/Class;)Ljava/util/ArrayList;",vendor_keys),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetTagFromKeyLocal","(JLjava/lang/String;)I",tag_from_key_local),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetTypeFromTagLocal","(JI)I",type_from_tag_local),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetTagFromKey","(Ljava/lang/String;J)I",tag_from_key),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeGetTypeFromTag","(IJ)I",type_from_tag),
    MAKE_JNI_NATIVE_METHOD("nativeSetupGlobalVendorTagDescriptor","()I",setup_vendor_tags),
};

jlong create_queue(JNIEnv*,jclass,jobject){return 1;}  // nothing is ever read through it
jlong read_result(JNIEnv* env,jclass,jlong,jlong){throw_new(env,"java/lang/IllegalStateException","No result queue");return 0;}
void close_queue(JNIEnv*,jclass,jlong){}
const JNINativeMethod device_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeCreateFMQReader","(Landroid/os/Parcel;)J",create_queue),
    MAKE_JNI_NATIVE_METHOD("nativeReadResultMetadata","(JJ)J",read_result),
    MAKE_JNI_NATIVE_METHOD("nativeClose","(J)V",close_queue),
};
template<size_t N> bool bind(JNIEnv* env,const char* name,const JNINativeMethod (&methods)[N]) {
    jclass type=env->FindClass(name);if(!type)return false;
    const bool bound=env->RegisterNatives(type,methods,static_cast<jint>(N))==JNI_OK;
    env->DeleteLocalRef(type);return bound && !env->ExceptionCheck();
}
}  // namespace

bool AndroDosRegisterCameraMetadata(JNIEnv* env) {
    return bind(env,"android/hardware/camera2/impl/CameraMetadataNative",metadata_methods) &&
        bind(env,"android/hardware/camera2/impl/CameraDeviceImpl",device_methods);
}
