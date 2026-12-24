// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// WebView on Windows (art/framework/WEBVIEW-HOST.md), the engine's part:
//
// 1. android.webkit.WebViewLibraryLoader's natives (Android's
//    frameworks/base/native/webview/loader), registered with the Framework's
//    other natives. The zygote's WebViewFactory.prepareWebViewInZygote calls
//    nativeReserveAddressSpace; the original WebViewFactory.getProvider calls
//    nativeLoadWithRelroFile with the provider's library name (its meta-data
//    com.android.webview.WebViewLibrary) and the provider's class loader. On
//    Android that dlopens the library in the class loader's linker namespace
//    with a shared RELRO; here it loads the provider's Windows library from
//    the class loader's library directories (no RELRO sharing: one app per
//    process, nothing to share) and binds the provider's Java natives.
// 2. The provider's natives (com.androdos.webview.WebView2Native). JNI on
//    Windows ART uses the System V convention: every native is registered here
//    through the MAKE_JNI_* macros. They hand commands to the provider's
//    library (AndroDosWebView2.dll, WebView2, androdos_webview2_abi.h) on the
//    engine's window thread and deliver its events to Java.
// 3. The job request: before the first WebView2 process starts, the app asks
//    the engine (outside the AppContainer) to admit WebView2 children
//    (engine/src/webview_job.cpp): one event signalled, one awaited.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include "guest_system_mount.hpp"
#include "../../framework/webview/bridge/androdos_webview2_abi.h"

bool AndroDosWindowThreadPost(void (*fn)(void*),void* arg);
bool AndroDosWindowOfLayer(JNIEnv* env,jobject surface_control,HWND* window,int* x,int* y);

namespace {
// WebViewFactory's library load results.
constexpr jint kLibloadSuccess=0,kLibloadFailedToLoadLibrary=6,kLibloadFailedJniCall=7,kLibloadFailedToFindNamespace=10;
JavaVM* vm=nullptr;
std::atomic<const AdwBridge*> bridge{nullptr};
std::mutex lock;
jclass native_class=nullptr;jmethodID on_event=nullptr;
std::atomic<bool> java_open{false},started{false},closing{false};
HANDLE shutdown_done=nullptr;
std::atomic<int32_t> shutdown_exited{-1},shutdown_ms{-1};

std::string utf8(JNIEnv* env,jstring text) {
    if(!text)return {};
    const char* chars=env->GetStringUTFChars(text,nullptr);if(!chars)return {};
    std::string value(chars);env->ReleaseStringUTFChars(text,chars);return value;
}
std::wstring wide(JNIEnv* env,jstring text) {
    if(!text)return {};
    const jchar* chars=env->GetStringChars(text,nullptr);if(!chars)return {};
    std::wstring value(reinterpret_cast<const wchar_t*>(chars),static_cast<size_t>(env->GetStringLength(text)));
    env->ReleaseStringChars(text,chars);return value;
}
std::string narrow(const std::wstring& text) {
    if(text.empty())return {};
    const int n=WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);
    std::string out(static_cast<size_t>(n),'\0');
    WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),out.data(),n,nullptr,nullptr);return out;
}
std::wstring widen(const std::string& text) {
    if(text.empty())return {};
    const int n=MultiByteToWideChar(CP_UTF8,0,text.data(),static_cast<int>(text.size()),nullptr,0);
    std::wstring out(static_cast<size_t>(n),L'\0');MultiByteToWideChar(CP_UTF8,0,text.data(),static_cast<int>(text.size()),out.data(),n);return out;
}
jstring java_string(JNIEnv* env,const wchar_t* text) {
    return text?env->NewString(reinterpret_cast<const jchar*>(text),static_cast<jsize>(wcslen(text))):nullptr;
}

// ------------------------------------------------- bridge events -> Java
// On the window thread: attached to the VM for the call only (as the window
// thread's other calls into Java), never waiting for a Java thread.
void sink(void*,const AdwMessage* event) {
    if(!event)return;
    if(event->kind==ADW_EVENT_SHUTDOWN) {
        shutdown_exited=event->int_count>0?event->ints[0]:-1;shutdown_ms=event->int_count>1?event->ints[1]:-1;
        if(shutdown_done)SetEvent(shutdown_done);
        return;
    }
    if(event->kind==ADW_EVENT_TEST && event->s1) {
        // The engine's job test: printed for the gate as it came.
        std::fprintf(stderr,"ANDRODOS_WEBVIEW_TEST %s\n",narrow(event->s1).c_str());std::fflush(stderr);
    }
    if(!java_open.load() || !vm || !native_class || !on_event)return;
    // A thread already attached (an event raised while this thread is inside
    // Java) keeps its attachment: detaching it here would pull the VM's
    // thread out from under the caller.
    JNIEnv* env=nullptr;JavaVMAttachArgs args{JNI_VERSION_1_6,const_cast<char*>("AndroDosWebView2"),nullptr};
    const bool attached=vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)==JNI_OK && env;
    if(!attached && (vm->AttachCurrentThreadAsDaemon(&env,&args)!=JNI_OK || !env))return;
    jstring s1=java_string(env,event->s1),s2=java_string(env,event->s2),s3=java_string(env,event->s3);
    jintArray ints=nullptr;jbyteArray bytes=nullptr;
    if(event->ints && event->int_count>0) {
        ints=env->NewIntArray(event->int_count);
        if(ints)env->SetIntArrayRegion(ints,0,event->int_count,reinterpret_cast<const jint*>(event->ints));
    }
    if(event->bytes && event->byte_count) {
        bytes=env->NewByteArray(static_cast<jsize>(event->byte_count));
        if(bytes)env->SetByteArrayRegion(bytes,0,static_cast<jsize>(event->byte_count),reinterpret_cast<const jbyte*>(event->bytes));
    }
    jvalue values[8]{};values[0].i=event->view;values[1].i=event->kind;values[2].j=event->id;
    values[3].l=s1;values[4].l=s2;values[5].l=s3;values[6].l=ints;values[7].l=bytes;
    env->CallStaticVoidMethodA(native_class,on_event,values);
    if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}
    for(jobject local:{static_cast<jobject>(s1),static_cast<jobject>(s2),static_cast<jobject>(s3),static_cast<jobject>(ints),static_cast<jobject>(bytes)})
        if(local)env->DeleteLocalRef(local);
    if(!attached)vm->DetachCurrentThread();
}

// ------------------------------------------------ Java -> bridge commands
// An owned copy of one command, run on the window thread.
struct Command {
    AdwMessage message{};
    std::wstring s1,s2,s3;bool has1=false,has2=false,has3=false;
    std::vector<int32_t> ints;std::vector<uint8_t> bytes;
};
void run_command(void* value) {
    Command* command=static_cast<Command*>(value);
    if(const AdwBridge* b=bridge.load()) {
        AdwMessage& m=command->message;
        m.s1=command->has1?command->s1.c_str():nullptr;m.s2=command->has2?command->s2.c_str():nullptr;m.s3=command->has3?command->s3.c_str():nullptr;
        m.ints=command->ints.empty()?nullptr:command->ints.data();m.int_count=static_cast<int32_t>(command->ints.size());
        m.bytes=command->bytes.empty()?nullptr:command->bytes.data();m.byte_count=static_cast<uint32_t>(command->bytes.size());
        b->command(&m);
    }
    delete command;
}
bool post(Command* command) {
    if(!bridge.load() || !AndroDosWindowThreadPost(run_command,command)){delete command;return false;}
    return true;
}
Command* simple(int32_t view,int32_t kind) {
    auto* command=new Command();command->message.view=view;command->message.kind=kind;return command;
}

// ------------------------------------------ WebViewLibraryLoader natives
// static boolean nativeReserveAddressSpace(long): the zygote reserves address
// space for the provider's RELRO sharing. Nothing is shared between apps here
// (one app per process): accepted, nothing reserved.
jboolean reserve_address_space(JNIEnv*,jclass,jlong size) {
    std::fprintf(stderr,"ANDRODOS_WEBVIEW_LOADER nativeReserveAddressSpace bytes=%lld reserved=0 shared_relro=none\n",static_cast<long long>(size));
    std::fflush(stderr);
    return size>0?JNI_TRUE:JNI_FALSE;
}
// static boolean nativeCreateRelroFile(String, String, ClassLoader): run by
// the system server's isolated RELRO creator, never in an app.
jboolean create_relro_file(JNIEnv*,jclass,jstring,jstring,jobject) {return JNI_FALSE;}

// The provider's natives, bound when its library loads (as Chromium binds its
// own when its library loads into the WebView class loader's namespace).
jint native_start(JNIEnv* env,jclass,jstring runtime,jstring user_data,jstring package_and_language);
void native_command(JNIEnv* env,jclass,jint view,jint kind,jlong id,jstring s1,jstring s2,jstring s3,jintArray ints,jbyteArray bytes,jlong window);
jlongArray native_window(JNIEnv* env,jclass,jobject surface_control);
JNINativeMethod provider_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeStart","(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)I",native_start),
    MAKE_JNI_NATIVE_METHOD("nativeCommand","(IIJLjava/lang/String;Ljava/lang/String;Ljava/lang/String;[I[BJ)V",native_command),
    MAKE_JNI_NATIVE_METHOD("nativeWindow","(Landroid/view/SurfaceControl;)[J",native_window),
};

// static int nativeLoadWithRelroFile(String lib, String relro, ClassLoader loader)
jint load_with_relro_file(JNIEnv* env,jclass,jstring lib,jstring relro,jobject loader) {
    const std::string name=utf8(env,lib),relro_path=utf8(env,relro);
    auto fail=[&](jint code,const char* why){
        if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}
        std::fprintf(stderr,"ANDRODOS_WEBVIEW_LOADER nativeLoadWithRelroFile lib=%s relro=%s result=%d error=%s\n",name.c_str(),relro_path.c_str(),static_cast<int>(code),why);
        std::fflush(stderr);return code;
    };
    if(name.empty() || name.find_first_of("/\\:")!=std::string::npos || name==".." || !loader)return fail(kLibloadFailedToLoadLibrary,"invalid-library-name");
    // The provider class loader's native library directories (its linker
    // namespace on Android): guest paths such as /system/app/<pkg>/lib/x86_64.
    auto loader_class=env->GetObjectClass(loader);
    auto get_path=loader_class?env->GetMethodID(loader_class,"getLdLibraryPath","()Ljava/lang/String;"):nullptr;
    if(!get_path)return fail(kLibloadFailedToFindNamespace,"no-library-path");
    auto path_value=static_cast<jstring>(env->CallObjectMethodA(loader,get_path,nullptr));
    if(env->ExceptionCheck() || !path_value)return fail(kLibloadFailedToFindNamespace,"no-library-path");
    const std::string search=utf8(env,path_value);env->DeleteLocalRef(path_value);
    HMODULE module=nullptr;std::string found;
    for(size_t at=0;at<=search.size() && !module;) {
        size_t end=search.find(':',at);if(end==std::string::npos)end=search.size();
        const std::string directory=search.substr(at,end-at);at=end+1;
        if(directory.empty() || directory[0]!='/')continue;
        std::wstring path=widen(directory+"/"+name);
        bool mounted=false;
        if(adr_system_mount::translate(path,&mounted)!=ERROR_SUCCESS || !mounted)continue;
        const DWORD attributes=GetFileAttributesW(path.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES || (attributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))continue;
        module=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(module)found=directory+"/"+name;
        else std::fprintf(stderr,"ANDRODOS_WEBVIEW_LOADER load %s/%s error=%lu\n",directory.c_str(),name.c_str(),GetLastError());
    }
    if(!module)return fail(kLibloadFailedToLoadLibrary,"library-not-loaded");
    auto entry=reinterpret_cast<AdwBridgeEntry>(reinterpret_cast<void*>(GetProcAddress(module,ADW_BRIDGE_ENTRY)));
    const AdwBridge* loaded=entry?entry(ADW_ABI_VERSION,sink,nullptr):nullptr;
    if(!loaded || loaded->abi_version!=ADW_ABI_VERSION || !loaded->command)return fail(kLibloadFailedJniCall,"bridge-entry");
    // The provider's native class, through the provider's own class loader.
    auto class_loader=env->FindClass("java/lang/ClassLoader");
    auto load_class=class_loader?env->GetMethodID(class_loader,"loadClass","(Ljava/lang/String;)Ljava/lang/Class;"):nullptr;
    auto class_name=env->NewStringUTF("com.androdos.webview.WebView2Native");
    jvalue name_arg[1]{};name_arg[0].l=class_name;
    auto type=load_class && class_name?static_cast<jclass>(env->CallObjectMethodA(loader,load_class,name_arg)):nullptr;
    if(env->ExceptionCheck() || !type)return fail(kLibloadFailedJniCall,"provider-native-class");
    const jint count=static_cast<jint>(sizeof(provider_methods)/sizeof(provider_methods[0]));
    if(env->RegisterNatives(type,provider_methods,count)!=JNI_OK || env->ExceptionCheck())return fail(kLibloadFailedJniCall,"register-natives");
    auto method=env->GetStaticMethodID(type,"onEvent","(IIJLjava/lang/String;Ljava/lang/String;Ljava/lang/String;[I[B)V");
    if(!method || env->ExceptionCheck())return fail(kLibloadFailedJniCall,"event-method");
    {
        std::lock_guard<std::mutex> hold(lock);
        if(native_class)env->DeleteGlobalRef(native_class);
        native_class=static_cast<jclass>(env->NewGlobalRef(type));on_event=method;
    }
    bridge=loaded;
    std::fprintf(stderr,"ANDRODOS_WEBVIEW_LOADER nativeLoadWithRelroFile lib=%s path=%s relro=%s natives=%d result=0\n",name.c_str(),found.c_str(),
        relro_path.c_str(),static_cast<int>(count));
    std::fflush(stderr);
    env->DeleteLocalRef(type);env->DeleteLocalRef(class_name);env->DeleteLocalRef(class_loader);env->DeleteLocalRef(loader_class);
    return kLibloadSuccess;
}
JNINativeMethod loader_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeReserveAddressSpace","(J)Z",reserve_address_space),
    MAKE_JNI_NATIVE_METHOD("nativeCreateRelroFile","(Ljava/lang/String;Ljava/lang/String;Ljava/lang/ClassLoader;)Z",create_relro_file),
    MAKE_JNI_NATIVE_METHOD("nativeLoadWithRelroFile","(Ljava/lang/String;Ljava/lang/String;Ljava/lang/ClassLoader;)I",load_with_relro_file),
};

// ----------------------------------------------------- provider natives
// The engine's decision on WebView2 for this process (ANDRODOS_WEBVIEW_RUNTIME
// in the Windows environment: "ok|<version>|<folder>" or
// "unavailable|<reason>|<version>"), empty when there is none.
std::wstring admitted_runtime() {
    const DWORD size=GetEnvironmentVariableW(L"ANDRODOS_WEBVIEW_RUNTIME",nullptr,0);
    if(!size || size>32768)return {};
    std::wstring value(size,L'\0');
    const DWORD length=GetEnvironmentVariableW(L"ANDRODOS_WEBVIEW_RUNTIME",value.data(),size);
    if(!length || length>=size)return {};
    value.resize(length);return value;
}
// static String HostWebViewRuntime.admitted(): the decision as the provider
// reads it, without the runtime's folder, a host path that stays here
// (native_start starts WebView2 from it). The app's environment never holds
// it (art/windows/java/guest_environment.hpp).
jstring webview_admitted(JNIEnv* env,jclass) {
    std::wstring value=admitted_runtime();
    if(value.empty())return nullptr;
    if(value.rfind(L"ok|",0)==0) {
        const size_t bar=value.find(L'|',3);
        value=value.substr(0,bar==std::wstring::npos?value.size():bar)+L"|";
    }
    return java_string(env,value.c_str());
}
JNINativeMethod runtime_methods[]={
    MAKE_JNI_NATIVE_METHOD("admitted","()Ljava/lang/String;",webview_admitted),
};
// The engine's answer to the job request (ANDRODOS_WEBVIEW_JOB=request,granted:
// two event handles it gave this process).
bool request_job(DWORD& waited_ms) {
    wchar_t value[64]{};
    const DWORD length=GetEnvironmentVariableW(L"ANDRODOS_WEBVIEW_JOB",value,64);
    if(!length || length>=64)return false;
    const std::wstring text(value,length);const size_t comma=text.find(L',');
    if(comma==std::wstring::npos)return false;
    auto handle=[](const std::wstring& digits)->HANDLE {
        if(digits.empty() || digits.size()>20)return nullptr;
        for(wchar_t c:digits)if(c<L'0' || c>L'9')return nullptr;
        return reinterpret_cast<HANDLE>(static_cast<uintptr_t>(_wcstoui64(digits.c_str(),nullptr,10)));
    };
    HANDLE request=handle(text.substr(0,comma)),granted=handle(text.substr(comma+1));
    DWORD flags=0;
    if(!request || !granted || !GetHandleInformation(request,&flags) || !GetHandleInformation(granted,&flags))return false;
    const ULONGLONG begin=GetTickCount64();
    if(!SetEvent(request))return false;
    const DWORD wait=WaitForSingleObject(granted,15000);
    waited_ms=static_cast<DWORD>(GetTickCount64()-begin);
    return wait==WAIT_OBJECT_0;
}

// static int nativeStart(String runtimeFolder, String userDataFolder, String packageAndLanguage)
// 0: the environment is being created (ADW_EVENT_READY follows);
// -1 no provider library, -2 the engine admitted no WebView2 processes, -3 no window thread.
jint native_start(JNIEnv* env,jclass,jstring runtime,jstring user_data,jstring package_and_language) {
    if(!bridge.load())return -1;
    if(started.exchange(true))return 0;
    DWORD waited=0;
    const bool granted=request_job(waited);
    std::fprintf(stderr,"ANDRODOS_WEBVIEW_JOB_REQUEST granted=%d ms=%lu\n",granted?1:0,static_cast<unsigned long>(waited));std::fflush(stderr);
    if(!granted){started=false;return -2;}
    {
        std::lock_guard<std::mutex> hold(lock);
        if(!shutdown_done)shutdown_done=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    }
    java_open=true;
    // The user data folder under the app's data directory, as an absolute
    // Windows path (WebView2 runs its processes in it).
    std::wstring data=wide(env,user_data);
    if(!data.empty() && data[0]==L'/')adr_system_mount::translate(data);
    for(auto& c:data)if(c==L'/')c=L'\\';
    wchar_t full[MAX_PATH*2]{};
    const DWORD n=GetFullPathNameW(data.c_str(),MAX_PATH*2,full,nullptr);
    if(n>0 && n<MAX_PATH*2)data.assign(full,n);
    auto* command=simple(0,ADW_OP_INIT);
    // The runtime's folder as the engine admitted it (never from the app).
    (void)runtime;
    const std::wstring admitted=admitted_runtime();
    if(admitted.rfind(L"ok|",0)==0) {
        const size_t bar=admitted.find(L'|',3);
        if(bar!=std::wstring::npos){command->s1=admitted.substr(bar+1);command->has1=true;}
    }
    command->s2=data;command->has2=true;
    command->s3=wide(env,package_and_language);command->has3=package_and_language!=nullptr;
    // Logged as the app names it (a guest path): the host path of the app's
    // data names the Windows user. A runtime installed for the user alone
    // (under the profile) is not named either.
    std::wstring shown_runtime=command->s1;
    for(const wchar_t* marker:{L"\\Users\\",L"/Users/"})if(shown_runtime.find(marker)!=std::wstring::npos)shown_runtime=L"(per-user installation)";
    std::fprintf(stderr,"ANDRODOS_WEBVIEW_START runtime=%s user_data=%s\n",narrow(shown_runtime).c_str(),narrow(wide(env,user_data)).c_str());std::fflush(stderr);
    if(!post(command)){started=false;return -3;}
    // Tests only: a child that is not WebView2, started from this process
    // once the job admits WebView2 (the engine must end it).
    wchar_t test[16]{};
    if(GetEnvironmentVariableW(L"ANDRODOS_WEBVIEW_TEST",test,16)==13 && std::wstring(test)==L"spawn-foreign")post(simple(0,ADW_OP_TEST_SPAWN));
    return 0;
}

// static void nativeCommand(int view, int kind, long id, String s1, String s2, String s3, int[] ints, byte[] bytes, long window)
void native_command(JNIEnv* env,jclass,jint view,jint kind,jlong id,jstring s1,jstring s2,jstring s3,jintArray ints,jbyteArray bytes,jlong window) {
    if(!started.load() || closing.load() || kind==ADW_OP_INIT || kind==ADW_OP_SHUTDOWN || kind==ADW_OP_TEST_SPAWN)return;
    auto* command=simple(view,kind);
    command->message.id=id;command->message.window=reinterpret_cast<void*>(static_cast<uintptr_t>(window));
    if(s1){command->s1=wide(env,s1);command->has1=true;}
    if(s2){command->s2=wide(env,s2);command->has2=true;}
    if(s3){command->s3=wide(env,s3);command->has3=true;}
    if(ints) {
        const jsize n=env->GetArrayLength(ints);
        if(n>0 && n<=1024){command->ints.resize(static_cast<size_t>(n));env->GetIntArrayRegion(ints,0,n,reinterpret_cast<jint*>(command->ints.data()));}
    }
    if(bytes) {
        const jsize n=env->GetArrayLength(bytes);
        if(n>0){command->bytes.resize(static_cast<size_t>(n));env->GetByteArrayRegion(bytes,0,n,reinterpret_cast<jbyte*>(command->bytes.data()));}
    }
    if(env->ExceptionCheck()){delete command;return;}
    post(command);
}

// static long[] nativeWindow(SurfaceControl): {HWND, x, y} of the Win32 window
// that presents the view root's layer (a dialog's: its activity's window and
// the dialog's position in it), or null before the window exists.
jlongArray native_window(JNIEnv* env,jclass,jobject surface_control) {
    HWND window=nullptr;int x=0,y=0;
    if(!AndroDosWindowOfLayer(env,surface_control,&window,&x,&y) || !window)return nullptr;
    jlong values[3]={static_cast<jlong>(reinterpret_cast<uintptr_t>(window)),x,y};
    jlongArray result=env->NewLongArray(3);
    if(result)env->SetLongArrayRegion(result,0,3,values);
    return result;
}
}

bool AndroDosRegisterFrameworkWebView(JNIEnv* env) {
    if(env->GetJavaVM(&vm)!=JNI_OK || !vm)return false;
    auto type=env->FindClass("android/webkit/WebViewLibraryLoader");if(!type)return false;
    const bool okay=env->RegisterNatives(type,loader_methods,sizeof(loader_methods)/sizeof(loader_methods[0]))==JNI_OK;
    env->DeleteLocalRef(type);if(!okay || env->ExceptionCheck())return false;
    // The admitted runtime, for the provider (host services jar).
    auto host=env->FindClass("com/androdos/host/HostWebViewRuntime");if(!host)return false;
    const bool registered=env->RegisterNatives(host,runtime_methods,sizeof(runtime_methods)/sizeof(runtime_methods[0]))==JNI_OK;
    env->DeleteLocalRef(host);return registered && !env->ExceptionCheck();
}

// After the app's activities ended (run-app), before the VM goes: every
// WebView2 controller is closed and the browser process has exited, so
// cookies and web storage are on disk (bounded wait).
void AndroDosShutdownWebView() {
    if(!bridge.load() || !started.load() || closing.exchange(true))return;
    HANDLE done=nullptr;{std::lock_guard<std::mutex> hold(lock);done=shutdown_done;}
    if(!done)return;
    auto* command=simple(0,ADW_OP_SHUTDOWN);command->ints.push_back(20000);
    const ULONGLONG begin=GetTickCount64();
    // The shutdown command itself is accepted while closing.
    const bool posted=AndroDosWindowThreadPost(run_command,command);
    if(!posted)delete command;
    const DWORD wait=posted?WaitForSingleObject(done,30000):WAIT_FAILED;
    java_open=false;
    std::fprintf(stderr,"ANDRODOS_WEBVIEW_SHUTDOWN completed=%d browser_exited=%d ms=%llu\n",wait==WAIT_OBJECT_0?1:0,
        static_cast<int>(shutdown_exited.load()),static_cast<unsigned long long>(GetTickCount64()-begin));
    std::fflush(stderr);
}
