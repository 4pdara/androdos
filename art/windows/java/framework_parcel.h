// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Plain values in a Java Parcel, for the natives of this module that write
// themselves to one (framework_parcel.cpp keeps the data).
#pragma once
#include <windows.h>
#include <jni.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <type_traits>
#include <utility>

extern "C" void* AndroDosParcelWriteInplace(jlong value,size_t length,int32_t* status);
extern "C" const void* AndroDosParcelReadInplace(jlong value,size_t length);

namespace androdos_parcel {
class Data {
public:
    Data(JNIEnv* env,jobject parcel) {
        jclass type=env->FindClass(parcel?"android/os/Parcel":"java/lang/NullPointerException");if(!type)return;
        if(!parcel)env->ThrowNew(type,"Parcel");
        else if(jfieldID field=env->GetFieldID(type,"mNativePtr","J"))native=env->GetLongField(parcel,field);
        env->DeleteLocalRef(type);
    }
    explicit operator bool() const {return native!=0;}
    // Multiples of four bytes, so nothing is padded.
    template<typename T> bool write(const T& value){return write(&value,1);}
    template<typename T> bool write(const T* values,size_t count) {
        static_assert(std::is_trivially_copyable_v<T> && sizeof(T)%4==0);
        if(!count)return true;
        void* at=AndroDosParcelWriteInplace(native,sizeof(T)*count,nullptr);if(at)std::memcpy(at,values,sizeof(T)*count);
        return at!=nullptr;
    }
    template<typename T> bool read(T& value){return read(&value,1);}
    template<typename T> bool read(T* values,size_t count) {
        static_assert(std::is_trivially_copyable_v<T> && sizeof(T)%4==0);
        if(!count)return true;
        const void* at=AndroDosParcelReadInplace(native,sizeof(T)*count);if(at)std::memcpy(values,at,sizeof(T)*count);
        return at!=nullptr;
    }
private:
    jlong native=0;
};
// An object that a Parcel refers to (a layer, a surface, a hardware buffer):
// the process and a number. As a parcel's binders and descriptors do, the
// newest few keep their object alive (Surface.writeToParcel may release the
// writer's at once); another process cannot have it and reads null.
template<typename T> class References {
public:
    void write(JNIEnv* env,jobject parcel,std::shared_ptr<T> object) {
        Data data(env,parcel);if(!data)return;
        uint64_t id=0;
        if(object) {
            std::lock_guard<std::mutex> hold(lock);
            id=++last;newest.emplace_back(id,object);if(newest.size()>8)newest.pop_front();
            objects.emplace_back(id,std::move(object));if(objects.size()>256)objects.pop_front();
        }
        data.write(process());data.write(id);
    }
    std::shared_ptr<T> read(JNIEnv* env,jobject parcel) {
        Data data(env,parcel);uint64_t owner=0,id=0;
        if(!data || !data.read(owner) || !data.read(id) || owner!=process() || !id)return nullptr;
        std::lock_guard<std::mutex> hold(lock);
        for(auto& entry:objects)if(entry.first==id)return entry.second.lock();
        return nullptr;
    }
private:
    static uint64_t process(){return GetCurrentProcessId();}
    std::mutex lock;uint64_t last=0;
    std::deque<std::pair<uint64_t,std::shared_ptr<T>>> newest;std::deque<std::pair<uint64_t,std::weak_ptr<T>>> objects;
};
template<typename T> References<T>& parceled(){static auto* objects=new References<T>;return *objects;}  // never destroyed: threads may outlive exit handlers
}
