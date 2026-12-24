// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.os.Parcel natives for the in-process Binder model (no driver; what
// goes to another process: HostRemote's natives below). The data layout is libbinder's: every write is padded to four
// bytes; strings are a 32-bit length then the characters and a terminator
// (UTF-16 for String16, modified UTF-8 for String8, as the original JNI
// converts them); byte arrays and blobs are a length then the bytes (blobs
// always in place: there is no ashmem); interface tokens carry the strict-mode
// policy, the work-source uid and the 'SYST' header. Binders are flattened as
// flat_binder_object records plus a stability word, indexing a per-Parcel
// table of global references, so a Parcel read back in this process returns
// the same objects. A file descriptor is such a record too, over a number of
// the Parcel's own in libjavacore's tables (owned_files.cpp), closed with it.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <algorithm>
#include <atomic>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>
#include <type_traits>
#include <vector>

int32_t AndroDosBinderStrictModePolicy();
void AndroDosSetBinderStrictModePolicy(int32_t);
int32_t AndroDosBinderWorkSourceUid();
void AndroDosSetBinderWorkSourceUid(int32_t);
void AndroDosBinderEnter(int32_t uid,int32_t pid);
void AndroDosBinderLeave();

namespace {
constexpr uint32_t kParcel=0x50524345;  // 'PRCE'
// status_t values (utils/Errors.h).
constexpr int32_t OK=0,NO_MEMORY=-12,INVALID_OPERATION=-38,BAD_VALUE=-22,BAD_INDEX=-75,NAME_NOT_FOUND=-2,
    PERMISSION_DENIED=-1,NOT_ENOUGH_DATA=-61,kBadDescriptor=-9,NO_INIT=-19,ALREADY_EXISTS=-17,DEAD_OBJECT=-32,
    BAD_TYPE=INT32_MIN+1,FAILED_TRANSACTION=INT32_MIN+2,FDS_NOT_ALLOWED=INT32_MIN+7,UNEXPECTED_NULL=INT32_MIN+8;
constexpr uint32_t kBinderType=0x73622a85;  // BINDER_TYPE_BINDER, B_PACK_CHARS('s','b','*',0x85)
constexpr uint32_t kFileType=0x66642a85;    // BINDER_TYPE_FD, B_PACK_CHARS('f','d','*',0x85)
constexpr size_t kFlatBinderSize=24;        // flat_binder_object
constexpr int32_t kSystemStability=0x0c;    // Stability::Level::SYSTEM
constexpr int32_t kHeader=('S'<<24)|('Y'<<16)|('S'<<8)|'T';
constexpr int32_t kPenaltyGather=INT32_MIN;  // STRICT_MODE_PENALTY_GATHER (1 << 31)
constexpr int32_t kBlobInplace=0;
std::atomic<int64_t> live_parcels{0},live_bytes{0};
JavaVM* vm=nullptr;

// libjavacore's tables of descriptors (owned_files.cpp).
struct Descriptors {
    jint (*dup)(jint)=nullptr;bool (*close)(jint)=nullptr;
    uint64_t (*send)(jint,int*)=nullptr;void (*close_sent)(uint64_t)=nullptr;jint (*receive)(uint64_t,int)=nullptr;
    bool ready() const {return dup && close && send && close_sent && receive;}
};
const Descriptors& descriptors() {
    static const Descriptors table=[] {
        Descriptors d;HMODULE javacore=GetModuleHandleW(L"libjavacore.so");if(!javacore)return d;
        const auto find=[&](auto& to,const char* name){to=reinterpret_cast<std::remove_reference_t<decltype(to)>>(reinterpret_cast<void*>(GetProcAddress(javacore,name)));};
        find(d.dup,"AndroDosGuestDupDescriptor");find(d.close,"AndroDosGuestCloseFile");find(d.send,"AndroDosGuestSendDescriptor");
        find(d.close_sent,"AndroDosGuestCloseSent");find(d.receive,"AndroDosGuestReceiveDescriptor");
        return d;
    }();
    return table;
}

size_t pad(size_t size){return (size+3)&~size_t{3};}
struct Parcel {
    uint32_t magic=kParcel;
    std::vector<uint8_t> data;size_t size=0,position=0;
    std::vector<size_t> objects;     // offsets of non-null binder records
    std::vector<jobject> binders;    // global references, indexed by the record
    std::vector<size_t> file_records;  // offsets of file descriptor records
    std::vector<jint> files;         // their numbers, this Parcel's own, indexed by the record
    bool allow_fds=true;bool header=false;size_t work_source_position=0;
    ~Parcel(){release_binders();live_bytes.fetch_sub(static_cast<int64_t>(data.capacity()));}
    void release_binders() {
        JNIEnv* env=nullptr;
        if(!binders.empty() && vm && vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)==JNI_OK && env)
            for(auto ref:binders)if(ref)env->DeleteGlobalRef(ref);
        binders.clear();objects.clear();
        for(const jint file:files)if(file>=0)descriptors().close(file);
        files.clear();file_records.clear();
    }
    int32_t reserve(size_t capacity) {
        if(capacity>static_cast<size_t>(INT32_MAX))return BAD_VALUE;
        if(capacity<=data.size())return OK;
        const auto before=data.capacity();
        try{data.resize(std::max(capacity,data.size()*3/2));}catch(const std::bad_alloc&){return NO_MEMORY;}
        live_bytes.fetch_add(static_cast<int64_t>(data.capacity())-static_cast<int64_t>(before));
        return OK;
    }
    // Space for length bytes at the position, padded with zeros.
    uint8_t* write_inplace(size_t length,int32_t* status) {
        const size_t padded=pad(length);
        if(padded<length || position>SIZE_MAX-padded){*status=BAD_VALUE;return nullptr;}
        if((*status=reserve(position+padded))!=OK)return nullptr;
        uint8_t* at=data.data()+position;
        if(padded>length)std::memset(at+length,0,padded-length);
        position+=padded;size=std::max(size,position);
        return at;
    }
    template<typename T> int32_t write(T value) {
        int32_t status=OK;auto* at=write_inplace(sizeof(T),&status);
        if(at)std::memcpy(at,&value,sizeof(T));
        return status;
    }
    const uint8_t* read_inplace(size_t length) {
        const size_t padded=pad(length);
        if(padded<length || position>SIZE_MAX-padded || position+padded>size)return nullptr;
        const uint8_t* at=data.data()+position;position+=padded;return at;
    }
    template<typename T> T read() {
        T value{};
        if(position+sizeof(T)<=size){std::memcpy(&value,data.data()+position,sizeof(T));position+=pad(sizeof(T));}
        return value;
    }
    int32_t set_size(size_t new_size) {
        if(new_size>static_cast<size_t>(INT32_MAX))return BAD_VALUE;
        if(auto status=reserve(new_size);status!=OK)return status;
        if(new_size>size)std::memset(data.data()+size,0,new_size-size);
        size=new_size;position=std::min(position,size);
        // Records past the end are gone (their references stay owned until reset).
        for(auto* records:{&objects,&file_records})
            records->erase(std::remove_if(records->begin(),records->end(),[&](size_t at){return at+kFlatBinderSize>size;}),records->end());
        return OK;
    }
    void reset() {
        release_binders();size=0;position=0;header=false;work_source_position=0;allow_fds=true;
        const auto before=data.capacity();std::vector<uint8_t>().swap(data);live_bytes.fetch_sub(static_cast<int64_t>(before));
    }
};
Parcel* parcel(jlong value) {
    auto* object=reinterpret_cast<Parcel*>(static_cast<uintptr_t>(value));
    return object && object->magic==kParcel ? object : nullptr;
}
void throw_new(JNIEnv* env,const char* type,const char* message) {
    auto klass=env->FindClass(type);if(klass){env->ThrowNew(klass,message);env->DeleteLocalRef(klass);}
}
// libbinder's signalExceptionForError for a Parcel (no RemoteException).
void signal_error(JNIEnv* env,int32_t error) {
    switch(error) {
    case OK:return;
    case NO_MEMORY:throw_new(env,"java/lang/OutOfMemoryError",nullptr);return;
    case INVALID_OPERATION:throw_new(env,"java/lang/UnsupportedOperationException",nullptr);return;
    case BAD_VALUE:case BAD_TYPE:throw_new(env,"java/lang/IllegalArgumentException",nullptr);return;
    case BAD_INDEX:throw_new(env,"java/lang/IndexOutOfBoundsException",nullptr);return;
    case NAME_NOT_FOUND:throw_new(env,"java/util/NoSuchElementException",nullptr);return;
    case PERMISSION_DENIED:throw_new(env,"java/lang/SecurityException",nullptr);return;
    case NOT_ENOUGH_DATA:throw_new(env,"android/os/ParcelFormatException","Not enough data");return;
    case NO_INIT:throw_new(env,"java/lang/RuntimeException","Not initialized");return;
    case ALREADY_EXISTS:throw_new(env,"java/lang/RuntimeException","Item already exists");return;
    case DEAD_OBJECT:throw_new(env,"java/lang/RuntimeException","Transaction failed because process died");return;
    case FAILED_TRANSACTION:throw_new(env,"java/lang/RuntimeException","Transaction failed");return;
    case FDS_NOT_ALLOWED:throw_new(env,"java/lang/RuntimeException","Not allowed to write file descriptors here");return;
    case UNEXPECTED_NULL:throw_new(env,"java/lang/NullPointerException",nullptr);return;
    default:{char text[64];std::snprintf(text,sizeof(text),"Unknown binder error code. 0x%x",static_cast<unsigned>(error));
        throw_new(env,"java/lang/RuntimeException",text);return;}
    }
}
Parcel* parcel_or_throw(JNIEnv* env,jlong value) {
    auto* p=parcel(value);if(!p)throw_new(env,"java/lang/IllegalArgumentException","Unknown Parcel");
    return p;
}

// Lifecycle and size.
jlong parcel_create(JNIEnv* env,jclass) {
    auto* p=new(std::nothrow) Parcel;
    if(!p){throw_new(env,"java/lang/OutOfMemoryError","Parcel");return 0;}
    live_parcels.fetch_add(1);return static_cast<jlong>(reinterpret_cast<uintptr_t>(p));
}
void parcel_destroy(JNIEnv*,jclass,jlong value){if(auto* p=parcel(value)){p->magic=0;delete p;live_parcels.fetch_sub(1);}}
void parcel_free_buffer(JNIEnv*,jclass,jlong value){if(auto* p=parcel(value))p->reset();}
jlong global_count(JNIEnv*,jclass){return live_parcels.load();}
jlong global_size(JNIEnv*,jclass){return live_bytes.load();}
jint data_size(jlong value){auto* p=parcel(value);return p?static_cast<jint>(p->size):0;}
jint data_avail(jlong value){auto* p=parcel(value);return p && p->position<p->size?static_cast<jint>(p->size-p->position):0;}
jint data_position(jlong value){auto* p=parcel(value);return p?static_cast<jint>(p->position):0;}
jint data_capacity(jlong value){auto* p=parcel(value);return p?static_cast<jint>(std::min(p->data.size(),static_cast<size_t>(INT32_MAX))):0;}
void set_data_position(jlong value,jint position){if(auto* p=parcel(value);p && position>=0)p->position=static_cast<size_t>(position);}
void set_data_size(JNIEnv* env,jclass,jlong value,jint size) {
    auto* p=parcel_or_throw(env,value);if(!p)return;
    signal_error(env,size<0?BAD_VALUE:p->set_size(static_cast<size_t>(size)));
}
void set_data_capacity(JNIEnv* env,jclass,jlong value,jint capacity) {
    auto* p=parcel_or_throw(env,value);if(!p)return;
    if(capacity<0){signal_error(env,BAD_VALUE);return;}
    signal_error(env,p->reserve(std::max(static_cast<size_t>(capacity),p->size)));
}
jboolean push_allow_fds(jlong value,jboolean allow) {
    auto* p=parcel(value);if(!p)return JNI_TRUE;
    const bool previous=p->allow_fds;p->allow_fds=previous && allow==JNI_TRUE;return previous?JNI_TRUE:JNI_FALSE;
}
void restore_allow_fds(jlong value,jboolean allow){if(auto* p=parcel(value))p->allow_fds=allow==JNI_TRUE;}
// Sensitive parcels are zeroed by libbinder when freed; RPC marking only
// matters across processes.
void mark_sensitive(jlong){}
void mark_for_binder(JNIEnv*,jclass,jlong,jobject){}
jboolean is_for_rpc(jlong){return JNI_FALSE;}
jlong open_ashmem_size(jlong){return 0;}

// Primitives (critical: status returned, Java signals it).
jint write_int(jlong value,jint v){auto* p=parcel(value);return p?p->write<int32_t>(v):NO_INIT;}
jint write_long(jlong value,jlong v){auto* p=parcel(value);return p?p->write<int64_t>(v):NO_INIT;}
jint write_float(jlong value,jfloat v){auto* p=parcel(value);return p?p->write<float>(v):NO_INIT;}
jint write_double(jlong value,jdouble v){auto* p=parcel(value);return p?p->write<double>(v):NO_INIT;}
jint read_int(jlong value){auto* p=parcel(value);return p?p->read<int32_t>():0;}
jlong read_long(jlong value){auto* p=parcel(value);return p?p->read<int64_t>():0;}
jfloat read_float(jlong value){auto* p=parcel(value);return p?p->read<float>():0;}
jdouble read_double(jlong value){auto* p=parcel(value);return p?p->read<double>():0;}

// Strings.
int32_t write_string16(Parcel& p,const jchar* text,jsize length) {
    if(!text)return p.write<int32_t>(-1);
    if(auto status=p.write<int32_t>(length);status!=OK)return status;
    int32_t status=OK;auto* at=p.write_inplace((static_cast<size_t>(length)+1)*sizeof(jchar),&status);
    if(!at)return status;
    std::memcpy(at,text,static_cast<size_t>(length)*sizeof(jchar));std::memset(at+static_cast<size_t>(length)*sizeof(jchar),0,sizeof(jchar));
    return OK;
}
void write_string16_java(JNIEnv* env,jclass,jlong value,jstring text) {
    auto* p=parcel_or_throw(env,value);if(!p)return;
    if(!text){signal_error(env,write_string16(*p,nullptr,0));return;}
    const jsize length=env->GetStringLength(text);const jchar* chars=env->GetStringChars(text,nullptr);
    if(!chars){signal_error(env,NO_MEMORY);return;}
    const auto status=write_string16(*p,chars,length);env->ReleaseStringChars(text,chars);signal_error(env,status);
}
jstring read_string16(JNIEnv* env,jclass,jlong value) {
    auto* p=parcel_or_throw(env,value);if(!p)return nullptr;
    const int32_t length=p->read<int32_t>();
    if(length>=0 && length<INT32_MAX/2) {
        if(const auto* at=p->read_inplace((static_cast<size_t>(length)+1)*sizeof(jchar))) {
            jchar terminator=1;std::memcpy(&terminator,at+static_cast<size_t>(length)*sizeof(jchar),sizeof(jchar));
            if(terminator==0) {
                std::vector<jchar> chars(static_cast<size_t>(length));
                if(length)std::memcpy(chars.data(),at,chars.size()*sizeof(jchar));
                return env->NewString(chars.data(),length);
            }
        }
    }
    return nullptr;
}
void write_string8(JNIEnv* env,jclass,jlong value,jstring text) {
    auto* p=parcel_or_throw(env,value);if(!p)return;
    if(!text){signal_error(env,p->write<int32_t>(-1));return;}
    const jsize length=env->GetStringUTFLength(text);const char* chars=env->GetStringUTFChars(text,nullptr);
    if(!chars){signal_error(env,NO_MEMORY);return;}
    int32_t status=p->write<int32_t>(length);
    if(status==OK) {
        auto* at=p->write_inplace(static_cast<size_t>(length)+1,&status);
        if(at){std::memcpy(at,chars,static_cast<size_t>(length));at[length]=0;}
    }
    env->ReleaseStringUTFChars(text,chars);signal_error(env,status);
}
jstring read_string8(JNIEnv* env,jclass,jlong value) {
    auto* p=parcel_or_throw(env,value);if(!p)return nullptr;
    const int32_t length=p->read<int32_t>();
    if(length<0 || length==INT32_MAX)return nullptr;
    const auto* at=p->read_inplace(static_cast<size_t>(length)+1);
    if(!at || at[length]!=0)return nullptr;
    std::vector<char> text(at,at+length+1);
    return env->NewStringUTF(text.data());
}

// Byte arrays and blobs.
bool array_range(JNIEnv* env,jbyteArray array,jint offset,jint length) {
    const jsize size=env->GetArrayLength(array);
    if(offset<0 || length<0 || offset>size || length>size-offset){throw_new(env,"java/lang/ArrayIndexOutOfBoundsException",nullptr);return false;}
    return true;
}
void write_byte_array(JNIEnv* env,jclass,jlong value,jbyteArray array,jint offset,jint length) {
    auto* p=parcel_or_throw(env,value);if(!p)return;
    if(!array){signal_error(env,p->write<int32_t>(-1));return;}
    if(!array_range(env,array,offset,length))return;
    int32_t status=p->write<int32_t>(length);
    if(status==OK){auto* at=p->write_inplace(static_cast<size_t>(length),&status);if(at)env->GetByteArrayRegion(array,offset,length,reinterpret_cast<jbyte*>(at));}
    signal_error(env,status);
}
void write_blob(JNIEnv* env,jclass,jlong value,jbyteArray array,jint offset,jint length) {
    auto* p=parcel_or_throw(env,value);if(!p)return;
    if(!array){signal_error(env,p->write<int32_t>(-1));return;}
    if(!array_range(env,array,offset,length))return;
    int32_t status=p->write<int32_t>(length);
    if(status==OK)status=p->write<int32_t>(kBlobInplace);
    if(status==OK){auto* at=p->write_inplace(static_cast<size_t>(length),&status);if(at)env->GetByteArrayRegion(array,offset,length,reinterpret_cast<jbyte*>(at));}
    signal_error(env,status);
}
jbyteArray create_byte_array(JNIEnv* env,jclass,jlong value) {
    auto* p=parcel_or_throw(env,value);if(!p)return nullptr;
    const int32_t length=p->read<int32_t>();
    if(length<0 || static_cast<size_t>(length)>p->size-std::min(p->size,p->position))return nullptr;
    const auto* at=p->read_inplace(static_cast<size_t>(length));if(!at)return nullptr;
    auto array=env->NewByteArray(length);
    if(array)env->SetByteArrayRegion(array,0,length,reinterpret_cast<const jbyte*>(at));
    return array;
}
jboolean read_byte_array(JNIEnv* env,jclass,jlong value,jbyteArray dest,jint dest_length) {
    auto* p=parcel_or_throw(env,value);if(!p || !dest)return JNI_FALSE;
    const int32_t length=p->read<int32_t>();
    if(length!=dest_length || length<0 || length>env->GetArrayLength(dest))return JNI_FALSE;
    const auto* at=p->read_inplace(static_cast<size_t>(length));if(!at)return JNI_FALSE;
    env->SetByteArrayRegion(dest,0,length,reinterpret_cast<const jbyte*>(at));
    return JNI_TRUE;
}
jbyteArray read_blob(JNIEnv* env,jclass,jlong value) {
    auto* p=parcel_or_throw(env,value);if(!p)return nullptr;
    const int32_t length=p->read<int32_t>();if(length<0)return nullptr;
    const int32_t type=p->read<int32_t>();
    const auto* at=type==kBlobInplace?p->read_inplace(static_cast<size_t>(length)):nullptr;
    if(!at){signal_error(env,BAD_VALUE);return nullptr;}
    auto array=env->NewByteArray(length);
    if(array)env->SetByteArrayRegion(array,0,length,reinterpret_cast<const jbyte*>(at));
    return array;
}

// Binders: a flat_binder_object whose handle field indexes the table, then the
// stability word. A null binder is a record with a zero binder and no entry.
void write_strong_binder(JNIEnv* env,jclass,jlong value,jobject binder) {
    auto* p=parcel_or_throw(env,value);if(!p)return;
    const size_t at=p->position;
    uint8_t record[kFlatBinderSize]{};std::memcpy(record,&kBinderType,4);
    jobject ref=nullptr;
    if(binder) {
        ref=env->NewGlobalRef(binder);if(!ref){signal_error(env,NO_MEMORY);return;}
        const uint64_t index=p->binders.size()+1;std::memcpy(record+8,&index,8);
    }
    int32_t status=OK;auto* out=p->write_inplace(kFlatBinderSize,&status);
    if(!out){if(ref)env->DeleteGlobalRef(ref);signal_error(env,status);return;}
    std::memcpy(out,record,kFlatBinderSize);
    if(ref) {
        try{p->binders.push_back(ref);p->objects.push_back(at);}catch(const std::bad_alloc&){env->DeleteGlobalRef(ref);signal_error(env,NO_MEMORY);return;}
    }
    signal_error(env,p->write<int32_t>(binder?kSystemStability:0));
}
jobject read_strong_binder(JNIEnv* env,jclass,jlong value) {
    auto* p=parcel_or_throw(env,value);if(!p)return nullptr;
    const size_t at=p->position;
    if(at+kFlatBinderSize>p->size)return nullptr;
    uint32_t type=0;uint64_t index=0;std::memcpy(&type,p->data.data()+at,4);std::memcpy(&index,p->data.data()+at+8,8);
    if(type!=kBinderType)return nullptr;
    jobject result=nullptr;
    if(index!=0) {
        // Only a record this Parcel wrote (or copied) at this offset is a binder.
        if(std::find(p->objects.begin(),p->objects.end(),at)==p->objects.end() || index>p->binders.size())return nullptr;
        result=env->NewLocalRef(p->binders[index-1]);
    }
    p->position=at+kFlatBinderSize;p->read<int32_t>();  // stability
    return result;
}
jboolean has_binders(JNIEnv* env,jclass,jlong value){auto* p=parcel_or_throw(env,value);return p && !p->objects.empty()?JNI_TRUE:JNI_FALSE;}
bool range_ok(const Parcel& p,jint offset,jint length){return offset>=0 && length>=0 && static_cast<size_t>(offset)<=p.size && static_cast<size_t>(length)<=p.size-offset;}
jboolean has_binders_in_range(JNIEnv* env,jclass,jlong value,jint offset,jint length) {
    auto* p=parcel_or_throw(env,value);if(!p)return JNI_FALSE;
    if(!range_ok(*p,offset,length)){signal_error(env,BAD_VALUE);return JNI_FALSE;}
    for(auto at:p->objects)if(at+kFlatBinderSize>static_cast<size_t>(offset) && at<static_cast<size_t>(offset)+length)return JNI_TRUE;
    return JNI_FALSE;
}
// File descriptors: a record as a binder's, whose handle indexes the Parcel's own numbers; no stability word.
bool has_record(const std::vector<size_t>& records,size_t from,size_t length) {
    return std::any_of(records.begin(),records.end(),[&](size_t at){return at+kFlatBinderSize>from && at<from+length;});
}
jboolean has_fds(jlong value){auto* p=parcel(value);return p && !p->file_records.empty()?JNI_TRUE:JNI_FALSE;}
jboolean has_fds_in_range(JNIEnv* env,jclass,jlong value,jint offset,jint length) {
    auto* p=parcel_or_throw(env,value);if(!p)return JNI_FALSE;
    if(!range_ok(*p,offset,length)){signal_error(env,BAD_VALUE);return JNI_FALSE;}
    return has_record(p->file_records,static_cast<size_t>(offset),static_cast<size_t>(length))?JNI_TRUE:JNI_FALSE;
}
// Takes `file`, a number of the Parcel's own from here on.
int32_t write_file(Parcel& p,jint file) {
    const size_t at=p.position;int32_t status=OK;
    try{p.files.reserve(p.files.size()+1);p.file_records.reserve(p.file_records.size()+1);}catch(const std::bad_alloc&){status=NO_MEMORY;}
    auto* out=status==OK?p.write_inplace(kFlatBinderSize,&status):nullptr;
    if(!out){descriptors().close(file);return status;}
    p.files.push_back(file);p.file_records.push_back(at);
    const uint64_t index=p.files.size();
    std::memset(out,0,kFlatBinderSize);std::memcpy(out,&kFileType,4);std::memcpy(out+8,&index,8);return OK;
}
// The Parcel's number that the record at `at` names, or -1. Only a record this Parcel wrote (or copied) there is one.
jint file_at(const Parcel& p,size_t at) {
    uint32_t type=0;uint64_t index=0;
    if(at+kFlatBinderSize>p.size || std::find(p.file_records.begin(),p.file_records.end(),at)==p.file_records.end())return -1;
    std::memcpy(&type,p.data.data()+at,4);std::memcpy(&index,p.data.data()+at+8,8);
    return type==kFileType && index && index<=p.files.size()?p.files[index-1]:-1;
}
void write_fd(JNIEnv* env,jclass,jlong value,jobject object) {
    auto* p=parcel_or_throw(env,value);if(!p)return;
    if(!object){throw_new(env,"java/lang/NullPointerException","FileDescriptor");return;}
    if(!p->allow_fds){signal_error(env,FDS_NOT_ALLOWED);return;}
    auto type=env->GetObjectClass(object);auto number=env->GetFieldID(type,"descriptor","I");env->DeleteLocalRef(type);if(!number)return;
    const jint copy=descriptors().ready()?descriptors().dup(env->GetIntField(object,number)):-1;
    signal_error(env,copy<0?kBadDescriptor:write_file(*p,copy));
}
jobject read_fd(JNIEnv* env,jclass,jlong value) {
    auto* p=parcel_or_throw(env,value);if(!p)return nullptr;
    const jint file=file_at(*p,p->position);if(file<0)return nullptr;
    p->position+=kFlatBinderSize;
    auto type=env->FindClass("java/io/FileDescriptor");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","()V");auto number=env->GetFieldID(type,"descriptor","I");
    auto result=constructor && number?env->NewObject(type,constructor):nullptr;env->DeleteLocalRef(type);if(!result)return nullptr;
    const jint copy=descriptors().dup(file);if(copy<0){env->DeleteLocalRef(result);return nullptr;}
    env->SetIntField(result,number,copy);return result;
}

// Interface tokens and work source.
void write_interface_token(JNIEnv* env,jclass,jlong value,jstring name) {
    auto* p=parcel_or_throw(env,value);if(!p)return;
    int32_t status=p->write<int32_t>(AndroDosBinderStrictModePolicy()|kPenaltyGather);
    if(status==OK){p->header=true;p->work_source_position=p->position;status=p->write<int32_t>(AndroDosBinderWorkSourceUid());}
    if(status==OK)status=p->write<int32_t>(kHeader);
    if(status!=OK){signal_error(env,status);return;}
    write_string16_java(env,nullptr,value,name);
}
void enforce_interface(JNIEnv* env,jclass,jlong value,jstring name) {
    auto* p=parcel_or_throw(env,value);if(!p)return;
    bool okay=false;
    const int32_t policy=p->read<int32_t>();AndroDosSetBinderStrictModePolicy(policy);
    p->header=true;p->work_source_position=p->position;AndroDosSetBinderWorkSourceUid(p->read<int32_t>());
    if(p->read<int32_t>()==kHeader && name) {
        const int32_t length=p->read<int32_t>();
        const auto* at=length>=0 && length<INT32_MAX/2?p->read_inplace((static_cast<size_t>(length)+1)*sizeof(jchar)):nullptr;
        if(at && length==env->GetStringLength(name)) {
            const jchar* expected=env->GetStringChars(name,nullptr);
            if(expected){okay=std::memcmp(at,expected,static_cast<size_t>(length)*sizeof(jchar))==0;env->ReleaseStringChars(name,expected);}
        }
    }
    if(!okay && !env->ExceptionCheck())throw_new(env,"java/lang/SecurityException","Binder invocation to an incorrect interface");
}
jint read_work_source(jlong value) {
    auto* p=parcel(value);if(!p || !p->header || p->work_source_position+4>p->size)return -1;  // UNSET_WORKSOURCE
    int32_t uid=0;std::memcpy(&uid,p->data.data()+p->work_source_position,4);return uid;
}
jboolean replace_work_source(jlong value,jint uid) {
    auto* p=parcel(value);if(!p || !p->header || p->work_source_position+4>p->size)return JNI_FALSE;
    std::memcpy(p->data.data()+p->work_source_position,&uid,4);return JNI_TRUE;
}

// Marshalling: only plain data leaves the Parcel as bytes.
bool plain(JNIEnv* env,const Parcel& p) {
    if(p.objects.empty() && p.file_records.empty())return true;
    throw_new(env,"java/lang/RuntimeException","Tried to marshall a Parcel that contains objects (binders or FDs).");
    return false;
}
jbyteArray marshall(JNIEnv* env,jclass,jlong value) {
    auto* p=parcel_or_throw(env,value);if(!p || !plain(env,*p))return nullptr;
    auto array=env->NewByteArray(static_cast<jsize>(p->size));
    if(array && p->size)env->SetByteArrayRegion(array,0,static_cast<jsize>(p->size),reinterpret_cast<const jbyte*>(p->data.data()));
    return array;
}
jint marshall_array(JNIEnv* env,jclass,jlong value,jbyteArray array,jint offset,jint length) {
    auto* p=parcel_or_throw(env,value);if(!p || !plain(env,*p) || !array_range(env,array,offset,length))return 0;
    if(p->size>static_cast<size_t>(length)){throw_new(env,"java/nio/BufferOverflowException",nullptr);return 0;}
    if(p->size)env->SetByteArrayRegion(array,offset,static_cast<jsize>(p->size),reinterpret_cast<const jbyte*>(p->data.data()));
    return static_cast<jint>(p->size);
}
jint marshall_buffer(JNIEnv* env,jclass,jlong value,jobject buffer,jint position,jint remaining) {
    auto* p=parcel_or_throw(env,value);if(!p || !plain(env,*p))return 0;
    auto* address=static_cast<uint8_t*>(env->GetDirectBufferAddress(buffer));const jlong capacity=env->GetDirectBufferCapacity(buffer);
    if(!address || position<0 || remaining<0 || position>capacity || remaining>capacity-position){throw_new(env,"java/lang/IllegalArgumentException",nullptr);return 0;}
    if(p->size>static_cast<size_t>(remaining)){throw_new(env,"java/nio/BufferOverflowException",nullptr);return 0;}
    if(p->size)std::memcpy(address+position,p->data.data(),p->size);
    return static_cast<jint>(p->size);
}
void unmarshall_bytes(JNIEnv* env,Parcel& p,const uint8_t* bytes,size_t length) {
    p.reset();
    if(auto status=p.set_size(length);status!=OK){signal_error(env,status);return;}
    if(length)std::memcpy(p.data.data(),bytes,length);
    p.position=0;
}
void unmarshall(JNIEnv* env,jclass,jlong value,jbyteArray array,jint offset,jint length) {
    auto* p=parcel_or_throw(env,value);if(!p || !array || !array_range(env,array,offset,length))return;
    std::vector<uint8_t> bytes(static_cast<size_t>(length));
    if(length)env->GetByteArrayRegion(array,offset,length,reinterpret_cast<jbyte*>(bytes.data()));
    unmarshall_bytes(env,*p,bytes.data(),bytes.size());
}
void unmarshall_buffer(JNIEnv* env,jclass,jlong value,jobject buffer,jint position,jint remaining) {
    auto* p=parcel_or_throw(env,value);if(!p)return;
    auto* address=static_cast<const uint8_t*>(env->GetDirectBufferAddress(buffer));const jlong capacity=env->GetDirectBufferCapacity(buffer);
    if(!address || position<0 || remaining<0 || position>capacity || remaining>capacity-position){throw_new(env,"java/lang/IllegalArgumentException",nullptr);return;}
    unmarshall_bytes(env,*p,address+position,static_cast<size_t>(remaining));
}
jint compare_data(JNIEnv* env,jclass,jlong a,jlong b) {
    auto* first=parcel_or_throw(env,a);if(!first)return -1;
    auto* second=parcel_or_throw(env,b);if(!second)return -1;
    if(first->size!=second->size)return first->size<second->size?-1:1;
    return first->size?std::memcmp(first->data.data(),second->data.data(),first->size):0;
}
jboolean compare_data_in_range(JNIEnv* env,jclass,jlong a,jint a_offset,jlong b,jint b_offset,jint length) {
    auto* first=parcel_or_throw(env,a);if(!first)return JNI_FALSE;
    auto* second=parcel_or_throw(env,b);if(!second)return JNI_FALSE;
    if(!range_ok(*first,a_offset,length) || !range_ok(*second,b_offset,length)){signal_error(env,BAD_VALUE);return JNI_FALSE;}
    return length==0 || std::memcmp(first->data.data()+a_offset,second->data.data()+b_offset,static_cast<size_t>(length))==0?JNI_TRUE:JNI_FALSE;
}
// Copies a range of another Parcel at this position, with its binder records.
void append_from(JNIEnv* env,jclass,jlong value,jlong other_value,jint offset,jint length) {
    auto* p=parcel_or_throw(env,value);if(!p)return;
    auto* other=parcel_or_throw(env,other_value);if(!other)return;
    if(!range_ok(*other,offset,length)){signal_error(env,BAD_VALUE);return;}
    std::vector<uint8_t> bytes(other->data.begin()+offset,other->data.begin()+offset+length);
    std::vector<std::pair<size_t,jobject>> records;
    for(auto at:other->objects) {
        if(at<static_cast<size_t>(offset) || at+kFlatBinderSize>static_cast<size_t>(offset)+length)continue;
        uint64_t index=0;std::memcpy(&index,other->data.data()+at+8,8);
        if(index==0 || index>other->binders.size())continue;
        records.emplace_back(at-offset,other->binders[index-1]);
    }
    std::vector<std::pair<size_t,jint>> files;
    for(auto at:other->file_records) {
        if(at<static_cast<size_t>(offset) || at+kFlatBinderSize>static_cast<size_t>(offset)+length)continue;
        if(const jint file=file_at(*other,at);file>=0)files.emplace_back(at-offset,file);
    }
    if(!files.empty() && !p->allow_fds){signal_error(env,FDS_NOT_ALLOWED);return;}
    const size_t base=p->position;
    if(auto status=p->reserve(base+bytes.size());status!=OK){signal_error(env,status);return;}
    for(auto& record:records) {
        auto ref=env->NewGlobalRef(record.second);if(!ref){signal_error(env,NO_MEMORY);return;}
        p->binders.push_back(ref);const uint64_t index=p->binders.size();
        std::memcpy(bytes.data()+record.first+8,&index,8);
    }
    for(auto& file:files) {
        file.second=descriptors().dup(file.second);if(file.second<0){signal_error(env,kBadDescriptor);return;}
        p->files.push_back(file.second);const uint64_t index=p->files.size();
        std::memcpy(bytes.data()+file.first+8,&index,8);
    }
    if(!bytes.empty())std::memcpy(p->data.data()+base,bytes.data(),bytes.size());
    p->position=base+bytes.size();p->size=std::max(p->size,p->position);
    for(auto& record:records)p->objects.push_back(base+record.first);
    for(auto& file:files)p->file_records.push_back(base+file.first);
}
void signal_exception(JNIEnv* env,jclass,jint error){signal_error(env,error);}

JNINativeMethod methods[]={
    MAKE_JNI_NATIVE_METHOD("getGlobalAllocCount","()J",global_count),
    MAKE_JNI_NATIVE_METHOD("getGlobalAllocSize","()J",global_size),
    MAKE_JNI_NATIVE_METHOD("nativeAppendFrom","(JJII)V",append_from),
    MAKE_JNI_NATIVE_METHOD("nativeCompareData","(JJ)I",compare_data),
    MAKE_JNI_NATIVE_METHOD("nativeCompareDataInRange","(JIJII)Z",compare_data_in_range),
    MAKE_JNI_NATIVE_METHOD("nativeCreate","()J",parcel_create),
    MAKE_JNI_NATIVE_METHOD("nativeCreateByteArray","(J)[B",create_byte_array),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeDataAvail","(J)I",data_avail),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeDataCapacity","(J)I",data_capacity),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeDataPosition","(J)I",data_position),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeDataSize","(J)I",data_size),
    MAKE_JNI_NATIVE_METHOD("nativeDestroy","(J)V",parcel_destroy),
    MAKE_JNI_NATIVE_METHOD("nativeEnforceInterface","(JLjava/lang/String;)V",enforce_interface),
    MAKE_JNI_NATIVE_METHOD("nativeFreeBuffer","(J)V",parcel_free_buffer),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeGetOpenAshmemSize","(J)J",open_ashmem_size),
    MAKE_JNI_NATIVE_METHOD("nativeHasBinders","(J)Z",has_binders),
    MAKE_JNI_NATIVE_METHOD("nativeHasBindersInRange","(JII)Z",has_binders_in_range),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeHasFileDescriptors","(J)Z",has_fds),
    MAKE_JNI_NATIVE_METHOD("nativeHasFileDescriptorsInRange","(JII)Z",has_fds_in_range),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeIsForRpc","(J)Z",is_for_rpc),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeMarkForBinder","(JLandroid/os/IBinder;)V",mark_for_binder),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeMarkSensitive","(J)V",mark_sensitive),
    MAKE_JNI_NATIVE_METHOD("nativeMarshall","(J)[B",marshall),
    MAKE_JNI_NATIVE_METHOD("nativeMarshallArray","(J[BII)I",marshall_array),
    MAKE_JNI_NATIVE_METHOD("nativeMarshallBuffer","(JLjava/nio/ByteBuffer;II)I",marshall_buffer),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativePushAllowFds","(JZ)Z",push_allow_fds),
    MAKE_JNI_NATIVE_METHOD("nativeReadBlob","(J)[B",read_blob),
    MAKE_JNI_NATIVE_METHOD("nativeReadByteArray","(J[BI)Z",read_byte_array),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeReadCallingWorkSourceUid","(J)I",read_work_source),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeReadDouble","(J)D",read_double),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeReadFileDescriptor","(J)Ljava/io/FileDescriptor;",read_fd),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeReadFloat","(J)F",read_float),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeReadInt","(J)I",read_int),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeReadLong","(J)J",read_long),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeReadString16","(J)Ljava/lang/String;",read_string16),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeReadString8","(J)Ljava/lang/String;",read_string8),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeReadStrongBinder","(J)Landroid/os/IBinder;",read_strong_binder),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeReplaceCallingWorkSourceUid","(JI)Z",replace_work_source),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeRestoreAllowFds","(JZ)V",restore_allow_fds),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeSetDataCapacity","(JI)V",set_data_capacity),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeSetDataPosition","(JI)V",set_data_position),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeSetDataSize","(JI)V",set_data_size),
    MAKE_JNI_NATIVE_METHOD("nativeSignalExceptionForError","(I)V",signal_exception),
    MAKE_JNI_NATIVE_METHOD("nativeUnmarshall","(J[BII)V",unmarshall),
    MAKE_JNI_NATIVE_METHOD("nativeUnmarshallBuffer","(JLjava/nio/ByteBuffer;II)V",unmarshall_buffer),
    MAKE_JNI_NATIVE_METHOD("nativeWriteBlob","(J[BII)V",write_blob),
    MAKE_JNI_NATIVE_METHOD("nativeWriteByteArray","(J[BII)V",write_byte_array),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeWriteDouble","(JD)I",write_double),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeWriteFileDescriptor","(JLjava/io/FileDescriptor;)V",write_fd),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeWriteFloat","(JF)I",write_float),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeWriteInt","(JI)I",write_int),
    MAKE_JNI_NATIVE_METHOD("nativeWriteInterfaceToken","(JLjava/lang/String;)V",write_interface_token),
    MAKE_JNI_CRITICAL_NATIVE_METHOD("nativeWriteLong","(JJ)I",write_long),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeWriteString16","(JLjava/lang/String;)V",write_string16_java),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeWriteString8","(JLjava/lang/String;)V",write_string8),
    MAKE_JNI_FAST_NATIVE_METHOD("nativeWriteStrongBinder","(JLandroid/os/IBinder;)V",write_strong_binder)
};
}

// Native access for original C++ users of android::Parcel in the resource
// provider (CursorWindow; art/framework/windows/sqlite/binder/Parcel.h): the
// same buffer and layout as the Java natives. value is Parcel.mNativePtr.
extern "C" __declspec(dllexport) void* AndroDosParcelWriteInplace(jlong value,size_t length,int32_t* status) {
    auto* p=parcel(value);if(!p){if(status)*status=NO_INIT;return nullptr;}
    int32_t result=OK;auto* at=p->write_inplace(length,&result);if(status)*status=result;return at;
}
extern "C" __declspec(dllexport) const void* AndroDosParcelReadInplace(jlong value,size_t length) {
    auto* p=parcel(value);return p?p->read_inplace(length):nullptr;
}
// Parcel::setDataPosition (Parcel.setDataPosition's native): a request handed
// to an in-process service is read from its start, as a transaction's is.
extern "C" __declspec(dllexport) int AndroDosParcelSetDataPosition(jlong value,size_t position) {
    auto* p=parcel(value);if(!p || position>p->size)return 0;
    p->position=position;return 1;
}

// com.androdos.host.HostRemote's natives: a Parcel's data, binders and descriptors apart,
// for a transaction with another process (art/framework/SYSTEM-APPS.md
// "Processes of their own"), and the identity of a call from one.
namespace {
Parcel* native_parcel(JNIEnv* env,jobject java) {
    if(!java){throw_new(env,"java/lang/NullPointerException","Parcel");return nullptr;}
    auto type=env->GetObjectClass(java);auto field=env->GetFieldID(type,"mNativePtr","J");env->DeleteLocalRef(type);
    return field?parcel_or_throw(env,env->GetLongField(java,field)):nullptr;
}
// The index of the binder a record names, or 0. Data written over a record
// after it was made (setDataPosition) is data again.
uint64_t record_index(const Parcel& p,size_t at) {
    uint32_t type=0;uint64_t index=0;if(at+kFlatBinderSize>p.size)return 0;
    std::memcpy(&type,p.data.data()+at,4);std::memcpy(&index,p.data.data()+at+8,8);
    return type==kBinderType && index<=p.binders.size()?index:0;
}
// static native int[] binders(Parcel p): the offsets of its binders and file descriptors, in order.
jintArray remote_binders(JNIEnv* env,jclass,jobject java) {
    auto* p=native_parcel(env,java);if(!p)return nullptr;
    std::vector<jint> offsets;
    for(auto at:p->objects)if(record_index(*p,at))offsets.push_back(static_cast<jint>(at));
    for(auto at:p->file_records)if(file_at(*p,at)>=0)offsets.push_back(static_cast<jint>(at));
    std::sort(offsets.begin(),offsets.end());offsets.erase(std::unique(offsets.begin(),offsets.end()),offsets.end());
    auto result=env->NewIntArray(static_cast<jsize>(offsets.size()));
    if(result && !offsets.empty())env->SetIntArrayRegion(result,0,static_cast<jsize>(offsets.size()),offsets.data());
    return result;
}
// static native IBinder binder(Parcel p, int offset)
jobject remote_binder(JNIEnv* env,jclass,jobject java,jint offset) {
    auto* p=native_parcel(env,java);if(!p)return nullptr;
    const uint64_t index=offset>=0?record_index(*p,static_cast<size_t>(offset)):0;
    return index?env->NewLocalRef(p->binders[index-1]):nullptr;
}
// static native long share(Parcel p, int offset): the Windows handles of a file
// descriptor for the process this goes to (AndroDosGuestSendDescriptor); 0 for
// one that cannot go. What it may do there is written into its record, which goes with the data.
jlong remote_share(JNIEnv* env,jclass,jobject java,jint offset) {
    auto* p=native_parcel(env,java);if(!p)return 0;
    const jint file=offset>=0?file_at(*p,static_cast<size_t>(offset)):-1;if(file<0)return 0;
    int kind=0;const uint64_t handles=descriptors().send(file,&kind);if(!handles)return 0;
    const int64_t written=kind;std::memcpy(p->data.data()+static_cast<size_t>(offset)+16,&written,8);
    return static_cast<jlong>(handles);
}
// static native void unshare(long handles): of a message that was not sent, or not read.
void remote_unshare(JNIEnv*,jclass,jlong handles){if(handles && descriptors().ready())descriptors().close_sent(static_cast<uint64_t>(handles));}
// static native int data(Parcel p, byte[] out, int at): its size; copied when
// out is given. A record holds nothing of this process.
jint remote_data(JNIEnv* env,jclass,jobject java,jbyteArray out,jint at) {
    auto* p=native_parcel(env,java);if(!p)return -1;
    const auto size=static_cast<jint>(p->size);
    if(!out)return size;
    if(!array_range(env,out,at,size))return -1;
    std::vector<uint8_t> bytes(p->data.begin(),p->data.begin()+size);
    const uint64_t none=0;
    for(auto offset:p->objects)if(record_index(*p,offset))std::memcpy(bytes.data()+offset+8,&none,8);
    for(auto offset:p->file_records)if(file_at(*p,offset)>=0)std::memcpy(bytes.data()+offset+8,&none,8);
    if(size)env->SetByteArrayRegion(out,at,size,reinterpret_cast<const jbyte*>(bytes.data()));
    return size;
}
// static native boolean fill(Parcel p, byte[] in, int at, int length, int[] offsets, Object[] binders):
// what another process sent. Its data alone never makes a binder or a descriptor: only the
// offsets of the message do, with the objects HostRemote resolved. A descriptor's is a Long,
// the handles the engine put into this process: taken here, and its place in the array is null then.
jboolean remote_fill(JNIEnv* env,jclass,jobject java,jbyteArray in,jint at,jint length,jintArray offsets,jobjectArray binders) {
    auto* p=native_parcel(env,java);if(!p || !in || !array_range(env,in,at,length))return JNI_FALSE;
    std::vector<uint8_t> bytes(static_cast<size_t>(length));
    if(length)env->GetByteArrayRegion(in,at,length,reinterpret_cast<jbyte*>(bytes.data()));
    unmarshall_bytes(env,*p,bytes.data(),bytes.size());if(env->ExceptionCheck())return JNI_FALSE;
    const jsize count=offsets?env->GetArrayLength(offsets):0;
    if(count && (!binders || env->GetArrayLength(binders)!=count))return JNI_FALSE;
    std::vector<jint> places(static_cast<size_t>(count));if(count)env->GetIntArrayRegion(offsets,0,count,places.data());
    size_t end=0;
    for(jsize i=0;i<count;++i) {
        const jint given=places[static_cast<size_t>(i)];const auto place=static_cast<size_t>(given);uint32_t type=0;
        if(given<0 || place%4 || place<end || place+kFlatBinderSize>p->size)return JNI_FALSE;
        std::memcpy(&type,p->data.data()+place,4);if(type!=kBinderType && type!=kFileType)return JNI_FALSE;
        end=place+kFlatBinderSize;
        auto local=env->GetObjectArrayElement(binders,i);uint64_t index=0;
        auto number=env->FindClass("java/lang/Long");if(!number)return JNI_FALSE;
        const bool handles=local && env->IsInstanceOf(local,number);
        if(local && handles!=(type==kFileType))return JNI_FALSE;
        if(handles) {
            const jlong sent=env->CallLongMethod(local,env->GetMethodID(number,"longValue","()J"));env->DeleteLocalRef(local);local=nullptr;
            env->SetObjectArrayElement(binders,i,nullptr);
            int64_t kind=0;std::memcpy(&kind,p->data.data()+place+16,8);
            const jint file=descriptors().ready()?descriptors().receive(static_cast<uint64_t>(sent),static_cast<int>(kind)):-1;
            if(file>=0){p->files.push_back(file);p->file_records.push_back(place);index=p->files.size();}
        }
        env->DeleteLocalRef(number);
        if(local) {  // null: the object died on the way
            auto ref=env->NewGlobalRef(local);env->DeleteLocalRef(local);if(!ref)return JNI_FALSE;
            p->binders.push_back(ref);index=p->binders.size();p->objects.push_back(place);
        }
        std::memcpy(p->data.data()+place+8,&index,8);
    }
    return JNI_TRUE;
}
void remote_enter(JNIEnv*,jclass,jint uid,jint pid){AndroDosBinderEnter(uid,pid);}
void remote_leave(JNIEnv*,jclass){AndroDosBinderLeave();}
// static native String channel(): the pipes to the hub (ANDRODOS_BINDER), or null.
jstring remote_channel(JNIEnv* env,jclass) {
    char text[64]{};const DWORD length=GetEnvironmentVariableA("ANDRODOS_BINDER",text,sizeof(text));
    return length && length<sizeof(text)?env->NewStringUTF(text):nullptr;
}
JNINativeMethod remote_methods[]={
    MAKE_JNI_NATIVE_METHOD("binders","(Landroid/os/Parcel;)[I",remote_binders),
    MAKE_JNI_NATIVE_METHOD("binder","(Landroid/os/Parcel;I)Landroid/os/IBinder;",remote_binder),
    MAKE_JNI_NATIVE_METHOD("share","(Landroid/os/Parcel;I)J",remote_share),
    MAKE_JNI_NATIVE_METHOD("unshare","(J)V",remote_unshare),
    MAKE_JNI_NATIVE_METHOD("data","(Landroid/os/Parcel;[BI)I",remote_data),
    MAKE_JNI_NATIVE_METHOD("fill","(Landroid/os/Parcel;[BII[I[Ljava/lang/Object;)Z",remote_fill),
    MAKE_JNI_NATIVE_METHOD("enter","(II)V",remote_enter),
    MAKE_JNI_NATIVE_METHOD("leave","()V",remote_leave),
    MAKE_JNI_NATIVE_METHOD("channel","()Ljava/lang/String;",remote_channel)
};
}
bool AndroDosRegisterHostRemote(JNIEnv* env) {
    auto type=env->FindClass("com/androdos/host/HostRemote");if(!type)return false;
    const bool okay=env->RegisterNatives(type,remote_methods,sizeof(remote_methods)/sizeof(remote_methods[0]))==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}

bool AndroDosRegisterFrameworkParcel(JNIEnv* env) {
    if(env->GetJavaVM(&vm)!=JNI_OK || !vm)return false;
    auto type=env->FindClass("android/os/Parcel");if(!type)return false;
    const bool okay=env->RegisterNatives(type,methods,sizeof(methods)/sizeof(methods[0]))==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}

// Windows-test proof: the original Parcel Java API over these natives round-
// trips primitives, both string encodings (with Hebrew), byte arrays, blobs,
// a local binder (the same object comes back), an interface token checked by
// enforceInterface, and plain-data marshalling; a Parcel holding a binder
// refuses to marshall and a wrong interface is refused.
bool AndroDosCheckFrameworkParcel(JNIEnv* env) {
#define PARCEL_CHECK(value) do {if(!(value) || env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();std::fprintf(stderr,"ANDRODOS_PARCEL_FAILURE_LINE=%d\n",__LINE__);std::fflush(stderr);return false;}}while(false)
    auto type=env->FindClass("android/os/Parcel");PARCEL_CHECK(type);
    auto obtain=env->GetStaticMethodID(type,"obtain","()Landroid/os/Parcel;");PARCEL_CHECK(obtain);
    auto method=[&](const char* name,const char* signature){return env->GetMethodID(type,name,signature);};
    auto write_int_m=method("writeInt","(I)V"),write_long_m=method("writeLong","(J)V"),write_double_m=method("writeDouble","(D)V");
    auto write_string_m=method("writeString","(Ljava/lang/String;)V"),write_string8_m=method("writeString8","(Ljava/lang/String;)V");
    auto write_bytes_m=method("writeByteArray","([B)V"),write_blob_m=method("writeBlob","([B)V");
    auto write_binder_m=method("writeStrongBinder","(Landroid/os/IBinder;)V"),write_token_m=method("writeInterfaceToken","(Ljava/lang/String;)V");
    auto read_int_m=method("readInt","()I"),read_long_m=method("readLong","()J"),read_double_m=method("readDouble","()D");
    auto read_string_m=method("readString","()Ljava/lang/String;"),read_string8_m=method("readString8","()Ljava/lang/String;");
    auto create_bytes_m=method("createByteArray","()[B"),read_blob_m=method("readBlob","()[B");
    auto read_binder_m=method("readStrongBinder","()Landroid/os/IBinder;"),enforce_m=method("enforceInterface","(Ljava/lang/String;)V");
    auto position_m=method("setDataPosition","(I)V"),marshall_m=method("marshall","()[B"),unmarshall_m=method("unmarshall","([BII)V");
    auto size_m=method("dataSize","()I"),recycle_m=method("recycle","()V");
    PARCEL_CHECK(write_int_m && write_long_m && write_double_m && write_string_m && write_string8_m && write_bytes_m && write_blob_m && write_binder_m && write_token_m);
    PARCEL_CHECK(read_int_m && read_long_m && read_double_m && read_string_m && read_string8_m && create_bytes_m && read_blob_m && read_binder_m && enforce_m);
    PARCEL_CHECK(position_m && marshall_m && unmarshall_m && size_m && recycle_m);
    auto binder_type=env->FindClass("android/os/Binder");PARCEL_CHECK(binder_type);
    auto binder_ctor=env->GetMethodID(binder_type,"<init>","()V");PARCEL_CHECK(binder_ctor);
    auto binder=env->NewObject(binder_type,binder_ctor);PARCEL_CHECK(binder);
    const jchar hebrew[]={0x05e9,0x05dc,0x05d5,0x05dd,' ','A','n','d','r','o','D','o','s'};
    auto text16=env->NewString(hebrew,13);auto text8=env->NewStringUTF("AndroDos-8");auto token=env->NewStringUTF("android.os.IAndroDosCheck");
    auto wrong=env->NewStringUTF("android.os.IOther");PARCEL_CHECK(text16 && text8 && token && wrong);
    const jbyte raw[]={1,2,3,4,5};auto bytes=env->NewByteArray(5);PARCEL_CHECK(bytes);env->SetByteArrayRegion(bytes,0,5,raw);
    auto equal_bytes=[&](jbyteArray array){
        if(!array || env->GetArrayLength(array)!=5)return false;
        jbyte read[5]{};env->GetByteArrayRegion(array,0,5,read);return std::memcmp(read,raw,5)==0;};
    auto equal_string=[&](jstring a,jstring b){
        if(!a || !b || env->GetStringLength(a)!=env->GetStringLength(b))return false;
        const jchar* x=env->GetStringChars(a,nullptr);const jchar* y=env->GetStringChars(b,nullptr);
        const bool same=x && y && std::memcmp(x,y,static_cast<size_t>(env->GetStringLength(a))*sizeof(jchar))==0;
        if(x)env->ReleaseStringChars(a,x);
        if(y)env->ReleaseStringChars(b,y);
        return same;};
    auto parcel=env->CallStaticObjectMethod(type,obtain);PARCEL_CHECK(parcel);
    env->CallVoidMethod(parcel,write_token_m,token);env->CallVoidMethod(parcel,write_int_m,static_cast<jint>(-42));
    env->CallVoidMethod(parcel,write_long_m,static_cast<jlong>(0x123456789abcLL));env->CallVoidMethod(parcel,write_double_m,2.5);
    env->CallVoidMethod(parcel,write_string_m,text16);env->CallVoidMethod(parcel,write_string_m,static_cast<jstring>(nullptr));
    env->CallVoidMethod(parcel,write_string8_m,text8);env->CallVoidMethod(parcel,write_bytes_m,bytes);
    env->CallVoidMethod(parcel,write_blob_m,bytes);env->CallVoidMethod(parcel,write_binder_m,binder);
    env->CallVoidMethod(parcel,write_binder_m,static_cast<jobject>(nullptr));env->CallVoidMethod(parcel,write_int_m,static_cast<jint>(7));
    PARCEL_CHECK(true);
    env->CallVoidMethod(parcel,position_m,0);env->CallVoidMethod(parcel,enforce_m,token);PARCEL_CHECK(true);
    PARCEL_CHECK(env->CallIntMethod(parcel,read_int_m)==-42);
    PARCEL_CHECK(env->CallLongMethod(parcel,read_long_m)==0x123456789abcLL);
    PARCEL_CHECK(env->CallDoubleMethod(parcel,read_double_m)==2.5);
    PARCEL_CHECK(equal_string(static_cast<jstring>(env->CallObjectMethod(parcel,read_string_m)),text16));
    PARCEL_CHECK(env->CallObjectMethod(parcel,read_string_m)==nullptr && !env->ExceptionCheck());
    PARCEL_CHECK(equal_string(static_cast<jstring>(env->CallObjectMethod(parcel,read_string8_m)),text8));
    PARCEL_CHECK(equal_bytes(static_cast<jbyteArray>(env->CallObjectMethod(parcel,create_bytes_m))));
    PARCEL_CHECK(equal_bytes(static_cast<jbyteArray>(env->CallObjectMethod(parcel,read_blob_m))));
    auto same=env->CallObjectMethod(parcel,read_binder_m);PARCEL_CHECK(same && env->IsSameObject(same,binder));
    PARCEL_CHECK(env->CallObjectMethod(parcel,read_binder_m)==nullptr && !env->ExceptionCheck());
    PARCEL_CHECK(env->CallIntMethod(parcel,read_int_m)==7);
    // A wrong interface is refused; a Parcel with a binder does not marshall.
    auto threw=[&]{const bool pending=env->ExceptionCheck();env->ExceptionClear();return pending;};
    env->CallVoidMethod(parcel,position_m,0);env->CallVoidMethod(parcel,enforce_m,wrong);
    const bool wrong_refused=threw();PARCEL_CHECK(wrong_refused);
    env->CallObjectMethod(parcel,marshall_m);
    const bool binder_refused=threw();PARCEL_CHECK(binder_refused);
    env->CallVoidMethod(parcel,recycle_m);PARCEL_CHECK(true);
    // Plain data marshalls and unmarshalls byte for byte.
    auto plain_parcel=env->CallStaticObjectMethod(type,obtain);PARCEL_CHECK(plain_parcel);
    env->CallVoidMethod(plain_parcel,write_string_m,text16);env->CallVoidMethod(plain_parcel,write_int_m,static_cast<jint>(99));
    auto marshalled=static_cast<jbyteArray>(env->CallObjectMethod(plain_parcel,marshall_m));PARCEL_CHECK(marshalled);
    const jint size=env->CallIntMethod(plain_parcel,size_m);PARCEL_CHECK(size==env->GetArrayLength(marshalled) && size%4==0);
    auto copy=env->CallStaticObjectMethod(type,obtain);PARCEL_CHECK(copy);
    env->CallVoidMethod(copy,unmarshall_m,marshalled,0,size);env->CallVoidMethod(copy,position_m,0);PARCEL_CHECK(true);
    PARCEL_CHECK(equal_string(static_cast<jstring>(env->CallObjectMethod(copy,read_string_m)),text16));
    PARCEL_CHECK(env->CallIntMethod(copy,read_int_m)==99);
    env->CallVoidMethod(plain_parcel,recycle_m);env->CallVoidMethod(copy,recycle_m);PARCEL_CHECK(true);
    std::fputs("ANDRODOS_FRAMEWORK_PARCEL=primitives-strings-arrays-blob-binder-token-marshall-and-rejections\n",stderr);std::fflush(stderr);
    return true;
#undef PARCEL_CHECK
}
