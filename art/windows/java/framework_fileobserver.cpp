// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.os.FileObserver$ObserverThread natives: what inotify gives the
// original android_util_FileObserver.cpp on Linux, from Windows directory
// change notifications (ReadDirectoryChangesW on an I/O completion port).
//
// init() makes one completion port (the "inotify fd"); startWatching opens
// each path (a directory, or a file through its directory, filtered to its
// name) for change notifications and returns a watch descriptor per path;
// observe() is the observer thread's loop and calls ObserverThread.onEvent
// (wd, mask, name) as the original does with inotify events; stopWatching
// cancels the watches. Windows names the change, not the kind of handle use,
// so actions map to inotify events as: added -> CREATE, removed -> DELETE,
// modified -> MODIFY then CLOSE_WRITE (the write is complete when Windows
// reports it), renamed -> MOVED_FROM/MOVED_TO with a shared cookie. Only
// events in the watch's mask are delivered. Paths resolve like every file
// operation (guest mounts, Windows ACLs of the AppContainer).
//
// ObserverThread is not a daemon thread, so the process stops it at
// shutdown: AndroDosShutdownFileObservers ends every observe() loop.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "windows_path.hpp"

namespace {
constexpr jint kModify=0x2,kCloseWrite=0x8,kMovedFrom=0x40,kMovedTo=0x80,kCreate=0x100,kDelete=0x200;
constexpr ULONG_PTR kQuit=~static_cast<ULONG_PTR>(0);
struct Watch {
    OVERLAPPED overlapped{};HANDLE directory=INVALID_HANDLE_VALUE;jint wd=0,mask=0;std::wstring file;
    alignas(DWORD) unsigned char buffer[32768];bool cancelled=false;
};
struct Observer {
    HANDLE port=nullptr;std::mutex lock;std::map<jint,std::shared_ptr<Watch>> watches;jint next_wd=1;
};
std::mutex observers_lock;std::map<jint,std::shared_ptr<Observer>> observers;jint next_fd=1;std::atomic<bool> stopping{false};
std::shared_ptr<Observer> observer(jint fd) {
    std::lock_guard<std::mutex> guard(observers_lock);auto it=observers.find(fd);return it==observers.end()?nullptr:it->second;
}
bool arm(Watch& w) {
    constexpr DWORD filter=FILE_NOTIFY_CHANGE_FILE_NAME|FILE_NOTIFY_CHANGE_DIR_NAME|FILE_NOTIFY_CHANGE_LAST_WRITE|FILE_NOTIFY_CHANGE_SIZE|FILE_NOTIFY_CHANGE_ATTRIBUTES;
    w.overlapped={};
    return ReadDirectoryChangesW(w.directory,w.buffer,sizeof(w.buffer),FALSE,filter,nullptr,&w.overlapped,nullptr)!=FALSE;
}
jint ot_init(JNIEnv*,jobject) {
    auto o=std::make_shared<Observer>();
    o->port=CreateIoCompletionPort(INVALID_HANDLE_VALUE,nullptr,0,1);if(!o->port)return -1;
    std::lock_guard<std::mutex> guard(observers_lock);const jint fd=next_fd++;observers[fd]=o;return fd;
}
void ot_start(JNIEnv* env,jobject,jint fd,jobjectArray paths,jint mask,jintArray wfds) {
    auto o=observer(fd);if(!o || !paths || !wfds)return;
    const jsize count=env->GetArrayLength(paths);std::vector<jint> result(static_cast<size_t>(count),-1);
    for(jsize i=0;i<count;++i) {
        auto value=static_cast<jstring>(env->GetObjectArrayElement(paths,i));if(!value)continue;
        std::wstring path;const bool okay=adr_java::path(env,value,path);env->DeleteLocalRef(value);
        if(!okay){env->ExceptionClear();continue;}
        if(adr_java::absolute_path(path))continue;
        auto w=std::make_shared<Watch>();w->mask=mask;
        const DWORD attributes=GetFileAttributesW(path.c_str());if(attributes==INVALID_FILE_ATTRIBUTES)continue;
        if(!(attributes&FILE_ATTRIBUTE_DIRECTORY)) {
            // inotify on a file: its own changes, reported without a name.
            const auto slash=path.find_last_of(L'\\');if(slash==std::wstring::npos)continue;
            w->file=path.substr(slash+1);path.resize(slash);
        }
        w->directory=CreateFileW(path.c_str(),FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,
            OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OVERLAPPED,nullptr);
        if(w->directory==INVALID_HANDLE_VALUE)continue;
        std::lock_guard<std::mutex> guard(o->lock);
        w->wd=o->next_wd++;
        if(!CreateIoCompletionPort(w->directory,o->port,static_cast<ULONG_PTR>(w->wd),0) || !arm(*w)){CloseHandle(w->directory);continue;}
        o->watches[w->wd]=w;result[static_cast<size_t>(i)]=w->wd;
    }
    env->SetIntArrayRegion(wfds,0,count,result.data());
}
void ot_stop(JNIEnv* env,jobject,jint fd,jintArray wfds) {
    auto o=observer(fd);if(!o || !wfds)return;
    const jsize count=env->GetArrayLength(wfds);std::vector<jint> ids(static_cast<size_t>(count));
    env->GetIntArrayRegion(wfds,0,count,ids.data());
    std::lock_guard<std::mutex> guard(o->lock);
    for(jint wd:ids) {
        auto it=o->watches.find(wd);if(it==o->watches.end())continue;
        // The cancelled read completes on the port; observe() releases it.
        it->second->cancelled=true;CancelIoEx(it->second->directory,&it->second->overlapped);
    }
}
void deliver(JNIEnv* env,jobject thread,jmethodID on_event,jint wd,jint mask,const std::wstring* name) {
    jstring path=nullptr;
    if(name){path=env->NewString(reinterpret_cast<const jchar*>(name->data()),static_cast<jsize>(name->size()));if(!path){env->ExceptionClear();return;}}
    env->CallVoidMethod(thread,on_event,wd,mask,path);
    if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}
    if(path)env->DeleteLocalRef(path);
}
void ot_observe(JNIEnv* env,jobject thread,jint fd) {
    auto o=observer(fd);if(!o)return;
    auto type=env->GetObjectClass(thread);auto on_event=env->GetMethodID(type,"onEvent","(IILjava/lang/String;)V");env->DeleteLocalRef(type);
    if(!on_event){env->ExceptionClear();return;}
    jint cookie=0;
    while(!stopping.load()) {
        DWORD bytes=0;ULONG_PTR key=0;OVERLAPPED* overlapped=nullptr;
        const BOOL done=GetQueuedCompletionStatus(o->port,&bytes,&key,&overlapped,INFINITE);
        if(key==kQuit || stopping.load())break;
        if(!overlapped)continue;
        std::shared_ptr<Watch> w;
        {std::lock_guard<std::mutex> guard(o->lock);auto it=o->watches.find(static_cast<jint>(key));if(it!=o->watches.end())w=it->second;}
        if(!w)continue;
        if(!done || w->cancelled) {
            std::lock_guard<std::mutex> guard(o->lock);CloseHandle(w->directory);o->watches.erase(w->wd);continue;
        }
        // Copy the batch, then re-arm before calling into Java.
        std::vector<unsigned char> batch(w->buffer,w->buffer+bytes);
        {std::lock_guard<std::mutex> guard(o->lock);if(!arm(*w)){CloseHandle(w->directory);o->watches.erase(w->wd);}}
        for(size_t offset=0;bytes && offset+sizeof(FILE_NOTIFY_INFORMATION)<=batch.size();) {
            const auto* info=reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(batch.data()+offset);
            std::wstring name(info->FileName,info->FileNameLength/sizeof(wchar_t));
            const bool file_watch=!w->file.empty();
            if(!file_watch || CompareStringOrdinal(name.c_str(),-1,w->file.c_str(),-1,TRUE)==CSTR_EQUAL) {
                adr_system_path::guest_characters(name);  // stand-ins of ':', '?', '|' and others; the watched file's own name is Windows' one
                const std::wstring* reported=file_watch?nullptr:&name;
                std::vector<jint> masks;
                switch(info->Action) {
                case FILE_ACTION_ADDED:masks={kCreate};break;
                case FILE_ACTION_REMOVED:masks={kDelete};break;
                case FILE_ACTION_MODIFIED:masks={kModify,kCloseWrite};break;
                case FILE_ACTION_RENAMED_OLD_NAME:++cookie;masks={kMovedFrom};break;
                case FILE_ACTION_RENAMED_NEW_NAME:masks={kMovedTo};break;
                default:break;
                }
                for(jint event:masks)if(event&w->mask)deliver(env,thread,on_event,w->wd,event,reported);
            }
            if(!info->NextEntryOffset)break;
            offset+=info->NextEntryOffset;
        }
    }
}
JNINativeMethod methods[]={
    MAKE_JNI_NATIVE_METHOD("init","()I",ot_init),
    MAKE_JNI_NATIVE_METHOD("observe","(I)V",ot_observe),
    MAKE_JNI_NATIVE_METHOD("startWatching","(I[Ljava/lang/String;I[I)V",ot_start),
    MAKE_JNI_NATIVE_METHOD("stopWatching","(I[I)V",ot_stop)
};
}

// Ends every observer thread's observe() loop (process shutdown).
void AndroDosShutdownFileObservers() {
    stopping.store(true);
    std::lock_guard<std::mutex> guard(observers_lock);
    for(auto& [fd,o]:observers)PostQueuedCompletionStatus(o->port,0,kQuit,nullptr);
}

bool AndroDosRegisterFrameworkFileObserver(JNIEnv* env) {
    // FindClass does not initialize the class (its initializer starts the thread).
    auto type=env->FindClass("android/os/FileObserver$ObserverThread");if(!type)return false;
    const bool okay=env->RegisterNatives(type,methods,sizeof(methods)/sizeof(methods[0]))==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
