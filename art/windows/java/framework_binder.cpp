// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Local-only android.os.Binder natives for the in-process Activity host (A1,
// art/framework/ACTIVITY-HOST.md). There is no Binder driver: a Binder object
// is a Java object plus an opaque holder ID. AIDL asInterface() returns local
// objects through queryLocalInterface, so no Parcel crosses a process. The
// calling identity is this process, except on a thread that handles a call
// from another process (HostRemote, art/framework/SYSTEM-APPS.md "Processes of
// their own"): there it is the caller's UID and PID as the engine gave them.
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_set>

namespace {
void fail(JNIEnv* env,const char* type,const char* message) {
    auto klass=env->FindClass(type);
    if(klass){env->ThrowNew(klass,message);env->DeleteLocalRef(klass);}
}
// Holder IDs are opaque, monotonically increasing and never recycled. The
// original NativeAllocationRegistry passes the ID back to release_holder.
std::mutex holder_lock;
std::unordered_set<uint64_t> holders;
uint64_t next_holder=1;
constexpr size_t maximum_holders=1u<<20;
std::atomic<uint64_t> released_holders{0};

void release_holder(void* value) {
    const auto id=static_cast<uint64_t>(reinterpret_cast<uintptr_t>(value));
    bool found=false;
    {std::lock_guard<std::mutex> guard(holder_lock);found=holders.erase(id)==1;}
    if(!found){std::fputs("AndroDos local Binder holder released twice or never created\n",stderr);std::fflush(stderr);std::abort();}
    released_holders.fetch_add(1,std::memory_order_relaxed);
}
jlong Binder_getNativeBBinderHolder(JNIEnv* env,jclass) {
    std::lock_guard<std::mutex> guard(holder_lock);
    if(holders.size()>=maximum_holders || next_holder>static_cast<uint64_t>(INT64_MAX)) {
        fail(env,"java/lang/OutOfMemoryError","Local Binder holder quota exhausted");return 0;
    }
    const auto id=next_holder++;holders.insert(id);return static_cast<jlong>(id);
}
jlong Binder_getNativeFinalizer(JNIEnv*,jclass) {
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(&release_holder));
}

// Identity of this single-app process. The uid matches Process.myUid(), which
// is backed by the same hosted libcore getuid; it is read once while the
// natives are registered. The identity and work-source natives are
// @CriticalNative in the Framework: ART calls them with no JNIEnv* or jclass,
// so they may not call into Java or throw.
std::atomic<jint> own_uid{-1};
jint load_uid(JNIEnv* env) {
    auto os=env->FindClass("android/system/Os");if(!os)return -1;
    auto getuid=env->GetStaticMethodID(os,"getuid","()I");if(!getuid){env->DeleteLocalRef(os);return -1;}
    const auto value=env->CallStaticIntMethodA(os,getuid,nullptr);env->DeleteLocalRef(os);
    if(env->ExceptionCheck() || value<0)return -1;
    own_uid.store(value,std::memory_order_release);return value;
}
jint uid(){return own_uid.load(std::memory_order_acquire);}
// The calls from other processes this thread handles, the innermost last.
struct Transaction {jint uid,pid;bool cleared;jint policy,work_source;Transaction* outer;};
thread_local Transaction* transaction=nullptr;  // no destructor: AndroDosBinderLeave frees each
const Transaction* caller(){return transaction==nullptr || transaction->cleared?nullptr:transaction;}
jlong token(jint id,jint pid){return (static_cast<jlong>(static_cast<uint32_t>(id))<<32)|static_cast<uint32_t>(pid);}
jlong own_token(){return token(uid(),static_cast<jint>(GetCurrentProcessId()));}
jint Binder_getCallingPid(){const auto* c=caller();return c?c->pid:static_cast<jint>(GetCurrentProcessId());}
jint Binder_getCallingUid(){const auto* c=caller();return c?c->uid:uid();}
jboolean Binder_isDirectlyHandlingTransactionNative(){return transaction==nullptr?JNI_FALSE:JNI_TRUE;}
jboolean Binder_hasExplicitIdentity(){return transaction!=nullptr && transaction->cleared?JNI_TRUE:JNI_FALSE;}
// libbinder encodes uid in the high and pid in the low 32 bits. Restoring takes
// only this process's identity or that of the call the thread handles: a token
// naming another changes nothing (a critical native cannot throw), so no code
// can assume another uid or pid.
jlong Binder_clearCallingIdentity() {
    const auto* c=caller();const jlong before=c?token(c->uid,c->pid):own_token();
    if(c)transaction->cleared=true;
    return before;
}
void Binder_restoreCallingIdentity(jlong value) {
    if(transaction==nullptr)return;
    if(value==token(transaction->uid,transaction->pid))transaction->cleared=false;
    else if(value==own_token())transaction->cleared=true;
}
thread_local jint strict_mode_policy=0;
thread_local jint work_source_uid=-1;  // Binder.UNSET_WORKSOURCE
void Binder_setThreadStrictModePolicy(jint policy){strict_mode_policy=policy;}
jint Binder_getThreadStrictModePolicy(){return strict_mode_policy;}
// libbinder returns the previous propagation state as the token; here the
// token is the previous work-source uid (UNSET_WORKSOURCE when none).
jlong Binder_setCallingWorkSourceUid(jint value) {
    const jlong previous=work_source_uid;work_source_uid=value;return previous;
}
jint Binder_getCallingWorkSourceUid(){return work_source_uid;}
jlong Binder_clearCallingWorkSource(){const jlong previous=work_source_uid;work_source_uid=-1;return previous;}
// A token outside the uid range resets to UNSET_WORKSOURCE (no exception from
// a critical native). The work source is advisory attribution only.
void Binder_restoreCallingWorkSource(jlong token) {
    work_source_uid=(token<INT32_MIN || token>INT32_MAX)?-1:static_cast<jint>(token);
}
// Stability levels only matter when a binder crosses a process boundary.
void Binder_markVintfStability(JNIEnv*,jobject){}
void Binder_forceDowngradeToSystemStability(JNIEnv*,jobject){}
void Binder_flushPendingCommands(JNIEnv*,jclass){}
void Binder_blockUntilThreadAvailable(JNIEnv*,jclass){}
// The Java field mExtension already holds the extension for local callers.
void Binder_setExtensionNative(JNIEnv*,jobject,jobject){}
template<size_t N>bool bind(JNIEnv* env,const char* name,const JNINativeMethod (&methods)[N]) {
    auto type=env->FindClass(name);if(!type)return false;
    const bool okay=env->RegisterNatives(type,methods,N)==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
// Always through the nativehelper macros: on Windows they wrap each function in
// HostedNativeMethod, which adapts ART's SysV JNI calls to the Win64 ABI. A raw
// function pointer would receive env and arguments in the wrong registers.
#define BINDER_METHOD(name,signature) MAKE_JNI_NATIVE_METHOD(#name,signature,Binder_##name)
#define BINDER_CRITICAL(name,signature) MAKE_JNI_CRITICAL_NATIVE_METHOD(#name,signature,Binder_##name)
const JNINativeMethod binder_methods[]={
    BINDER_METHOD(getNativeBBinderHolder,"()J"),
    BINDER_METHOD(getNativeFinalizer,"()J"),
    BINDER_CRITICAL(getCallingPid,"()I"),
    BINDER_CRITICAL(getCallingUid,"()I"),
    BINDER_CRITICAL(isDirectlyHandlingTransactionNative,"()Z"),
    BINDER_CRITICAL(hasExplicitIdentity,"()Z"),
    BINDER_CRITICAL(clearCallingIdentity,"()J"),
    BINDER_CRITICAL(restoreCallingIdentity,"(J)V"),
    BINDER_CRITICAL(setThreadStrictModePolicy,"(I)V"),
    BINDER_CRITICAL(getThreadStrictModePolicy,"()I"),
    BINDER_CRITICAL(setCallingWorkSourceUid,"(I)J"),
    BINDER_CRITICAL(getCallingWorkSourceUid,"()I"),
    BINDER_CRITICAL(clearCallingWorkSource,"()J"),
    BINDER_CRITICAL(restoreCallingWorkSource,"(J)V"),
    BINDER_METHOD(markVintfStability,"()V"),
    BINDER_METHOD(forceDowngradeToSystemStability,"()V"),
    BINDER_METHOD(flushPendingCommands,"()V"),
    BINDER_METHOD(blockUntilThreadAvailable,"()V"),
    BINDER_METHOD(setExtensionNative,"(Landroid/os/IBinder;)V")
};
#undef BINDER_METHOD
#undef BINDER_CRITICAL

// Device handle 0 (servicemanager) is the in-process AndroDos host service
// manager. The original ServiceManager/ServiceManagerProxy Java code reaches it
// through these two natives and IServiceManager.Stub.asInterface finds it as a
// local interface. Without the host jar the call fails closed.
jobject host_context(JNIEnv* env) {
    auto type=env->FindClass("com/androdos/host/HostServiceManager");
    if(!type){env->ExceptionClear();fail(env,"java/lang/IllegalStateException","AndroDos host services are not installed");return nullptr;}
    auto method=env->GetStaticMethodID(type,"contextObject","()Landroid/os/IBinder;");
    jobject result=method?env->CallStaticObjectMethodA(type,method,nullptr):nullptr;
    env->DeleteLocalRef(type);return result;
}
jobject BinderInternal_getContextObject(JNIEnv* env,jclass){return host_context(env);}
jobject ServiceManagerProxy_getNativeServiceManager(JNIEnv* env,jobject){return host_context(env);}
// Binder housekeeping. Binder is in-process here: there are no remote
// references for a Binder GC to release (FinalizerDaemon's GcWatcher calls
// handleGc after each collection), no driver thread pool to size or schedule,
// and no proxies of other processes to count. joinThreadPool stays absent.
std::atomic<jint> binder_max_threads{0};
std::atomic<bool> binder_background_disabled{false},binder_proxy_count_enabled{false};
void BinderInternal_handleGc(JNIEnv*,jclass){}
void BinderInternal_disableBackgroundScheduling(JNIEnv*,jclass,jboolean disable){binder_background_disabled=disable!=JNI_FALSE;}
void BinderInternal_setMaxThreads(JNIEnv*,jclass,jint count){binder_max_threads=count;}
void BinderInternal_setProxyCountEnabled(JNIEnv*,jclass,jboolean enabled){binder_proxy_count_enabled=enabled!=JNI_FALSE;}
jobject BinderInternal_getProxyPerUidCounts(JNIEnv* env,jclass) {
    auto type=env->FindClass("android/util/SparseIntArray");if(!type)return nullptr;
    auto constructor=env->GetMethodID(type,"<init>","()V");
    jobject result=constructor?env->NewObject(type,constructor):nullptr;
    env->DeleteLocalRef(type);return result;
}
jint BinderInternal_getProxyCount(JNIEnv*,jclass,jint){return 0;}
void BinderInternal_setProxyCountWatermarks(JNIEnv*,jclass,jint,jint,jint){}
const JNINativeMethod binder_internal_methods[]={
    MAKE_JNI_NATIVE_METHOD("getContextObject","()Landroid/os/IBinder;",BinderInternal_getContextObject),
    MAKE_JNI_NATIVE_METHOD("handleGc","()V",BinderInternal_handleGc),
    MAKE_JNI_NATIVE_METHOD("disableBackgroundScheduling","(Z)V",BinderInternal_disableBackgroundScheduling),
    MAKE_JNI_NATIVE_METHOD("setMaxThreads","(I)V",BinderInternal_setMaxThreads),
    MAKE_JNI_NATIVE_METHOD("nSetBinderProxyCountEnabled","(Z)V",BinderInternal_setProxyCountEnabled),
    MAKE_JNI_NATIVE_METHOD("nGetBinderProxyPerUidCounts","()Landroid/util/SparseIntArray;",BinderInternal_getProxyPerUidCounts),
    MAKE_JNI_NATIVE_METHOD("nGetBinderProxyCount","(I)I",BinderInternal_getProxyCount),
    MAKE_JNI_NATIVE_METHOD("nSetBinderProxyCountWatermarks","(III)V",BinderInternal_setProxyCountWatermarks)};
const JNINativeMethod service_manager_proxy_methods[]={
    MAKE_JNI_NATIVE_METHOD("getNativeServiceManager","()Landroid/os/IBinder;",ServiceManagerProxy_getNativeServiceManager)};

size_t live_holders(){std::lock_guard<std::mutex> guard(holder_lock);return holders.size();}
}

// The calling thread's Binder state, for Parcel interface tokens
// (framework_parcel.cpp), as libbinder's IPCThreadState provides it.
int32_t AndroDosBinderStrictModePolicy(){return Binder_getThreadStrictModePolicy();}
void AndroDosSetBinderStrictModePolicy(int32_t policy){Binder_setThreadStrictModePolicy(policy);}
int32_t AndroDosBinderWorkSourceUid(){return Binder_getCallingWorkSourceUid();}
void AndroDosSetBinderWorkSourceUid(int32_t uid){Binder_setCallingWorkSourceUid(uid);}
// Around a call from another process that this thread handles (HostRemote): its
// caller's identity, and the thread's own strict mode policy and work source
// afterwards, as IPCThreadState::executeCommand keeps them.
void AndroDosBinderEnter(int32_t uid,int32_t pid) {
    transaction=new Transaction{uid,pid,false,strict_mode_policy,work_source_uid,transaction};strict_mode_policy=0;work_source_uid=-1;
}
void AndroDosBinderLeave() {
    auto* last=transaction;
    if(last==nullptr)return;
    strict_mode_policy=last->policy;work_source_uid=last->work_source;transaction=last->outer;delete last;
}

bool AndroDosRegisterFrameworkBinder(JNIEnv* env) {
    return load_uid(env)>=0 && bind(env,"android/os/Binder",binder_methods) &&
           bind(env,"com/android/internal/os/BinderInternal",binder_internal_methods) &&
           bind(env,"android/os/ServiceManagerProxy",service_manager_proxy_methods);
}

// Acceptance for A1 step 1: construction, local interface round trip through
// the original AIDL asInterface, identity/thread-local state and finalization
// of holders by the original NativeAllocationRegistry after GC.
namespace {
void progress(const char* check,int step){std::fprintf(stderr,"ANDRODOS_%s_PROGRESS=%d\n",check,step);std::fflush(stderr);}
}
bool AndroDosCheckFrameworkBinder(JNIEnv* env) {
#define BINDER_CHECK(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_BINDER_FAILURE_LINE=%d\n",__LINE__);if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}return false;}}while(false)
    auto binder=env->FindClass("android/os/Binder");BINDER_CHECK(binder);
    auto constructor=env->GetMethodID(binder,"<init>","(Ljava/lang/String;)V");BINDER_CHECK(constructor);
    auto descriptor_text=env->NewStringUTF("androdos.local.binder");BINDER_CHECK(descriptor_text);
    jvalue args[2]{};args[0].l=descriptor_text;
    auto token=env->NewObjectA(binder,constructor,args);BINDER_CHECK(token && !env->ExceptionCheck());
    auto get_descriptor=env->GetMethodID(binder,"getInterfaceDescriptor","()Ljava/lang/String;");BINDER_CHECK(get_descriptor);
    auto read=static_cast<jstring>(env->CallObjectMethodA(token,get_descriptor,nullptr));BINDER_CHECK(read && !env->ExceptionCheck());
    const char* text=env->GetStringUTFChars(read,nullptr);BINDER_CHECK(text);
    const bool same=std::strcmp(text,"androdos.local.binder")==0;env->ReleaseStringUTFChars(read,text);BINDER_CHECK(same);
    auto ping=env->GetMethodID(binder,"pingBinder","()Z");auto alive=env->GetMethodID(binder,"isBinderAlive","()Z");BINDER_CHECK(ping && alive);
    BINDER_CHECK(env->CallBooleanMethodA(token,ping,nullptr) && env->CallBooleanMethodA(token,alive,nullptr) && !env->ExceptionCheck());
    progress("BINDER",1);
    // Original AIDL: IActivityManager.Stub.asInterface returns the attached
    // local implementation without any transaction.
    auto default_type=env->FindClass("android/app/IActivityManager$Default");BINDER_CHECK(default_type);
    auto default_constructor=env->GetMethodID(default_type,"<init>","()V");BINDER_CHECK(default_constructor);
    auto service=env->NewObjectA(default_type,default_constructor,nullptr);BINDER_CHECK(service && !env->ExceptionCheck());
    auto stub=env->FindClass("android/app/IActivityManager$Stub");BINDER_CHECK(stub);
    // The AIDL descriptor is the interface's canonical name. This framework.jar
    // keeps DESCRIPTOR inside Stub (compiled constant), so it is not read by
    // reflection; asInterface compares against its own constant, so a wrong
    // literal would fail the round trip below.
    auto descriptor=env->NewStringUTF("android.app.IActivityManager");BINDER_CHECK(descriptor && !env->ExceptionCheck());
    auto host=env->NewObjectA(binder,constructor,args);BINDER_CHECK(host && !env->ExceptionCheck());
    auto attach=env->GetMethodID(binder,"attachInterface","(Landroid/os/IInterface;Ljava/lang/String;)V");BINDER_CHECK(attach);
    jvalue attach_args[2]{};attach_args[0].l=service;attach_args[1].l=descriptor;
    env->CallVoidMethodA(host,attach,attach_args);BINDER_CHECK(!env->ExceptionCheck());
    auto as_interface=env->GetStaticMethodID(stub,"asInterface","(Landroid/os/IBinder;)Landroid/app/IActivityManager;");BINDER_CHECK(as_interface);
    jvalue host_arg[1]{};host_arg[0].l=host;
    auto resolved=env->CallStaticObjectMethodA(stub,as_interface,host_arg);BINDER_CHECK(resolved && !env->ExceptionCheck() && env->IsSameObject(resolved,service));
    auto query=env->GetMethodID(binder,"queryLocalInterface","(Ljava/lang/String;)Landroid/os/IInterface;");BINDER_CHECK(query);
    jvalue other[1]{};other[0].l=descriptor_text;
    BINDER_CHECK(!env->CallObjectMethodA(host,query,other) && !env->ExceptionCheck());
    progress("BINDER",2);
    // Identity and thread-local state.
    auto calling_uid=env->GetStaticMethodID(binder,"getCallingUid","()I");auto calling_pid=env->GetStaticMethodID(binder,"getCallingPid","()I");
    auto process=env->FindClass("android/os/Process");BINDER_CHECK(process && calling_uid && calling_pid);
    auto my_uid=env->GetStaticMethodID(process,"myUid","()I");BINDER_CHECK(my_uid);
    const auto expected_uid=env->CallStaticIntMethodA(process,my_uid,nullptr);BINDER_CHECK(!env->ExceptionCheck() && expected_uid>=0);
    BINDER_CHECK(env->CallStaticIntMethodA(binder,calling_uid,nullptr)==expected_uid && !env->ExceptionCheck());
    BINDER_CHECK(env->CallStaticIntMethodA(binder,calling_pid,nullptr)==static_cast<jint>(GetCurrentProcessId()) && !env->ExceptionCheck());
    progress("BINDER",3);
    auto clear=env->GetStaticMethodID(binder,"clearCallingIdentity","()J");auto restore=env->GetStaticMethodID(binder,"restoreCallingIdentity","(J)V");BINDER_CHECK(clear && restore);
    const auto identity=env->CallStaticLongMethodA(binder,clear,nullptr);BINDER_CHECK(!env->ExceptionCheck() && (identity>>32)==expected_uid);
    jvalue restore_args[1]{};restore_args[0].j=identity;env->CallStaticVoidMethodA(binder,restore,restore_args);BINDER_CHECK(!env->ExceptionCheck());
    // A token naming another identity changes nothing: still this process.
    restore_args[0].j=identity^(jlong(1)<<40);env->CallStaticVoidMethodA(binder,restore,restore_args);
    BINDER_CHECK(!env->ExceptionCheck() && env->CallStaticIntMethodA(binder,calling_uid,nullptr)==expected_uid);
    BINDER_CHECK(env->CallStaticLongMethodA(binder,clear,nullptr)==identity && !env->ExceptionCheck());
    progress("BINDER",4);
    auto set_work=env->GetStaticMethodID(binder,"setCallingWorkSourceUid","(I)J");auto get_work=env->GetStaticMethodID(binder,"getCallingWorkSourceUid","()I");
    auto restore_work=env->GetStaticMethodID(binder,"restoreCallingWorkSource","(J)V");BINDER_CHECK(set_work && get_work && restore_work);
    jvalue work[1]{};work[0].i=4242;const auto previous=env->CallStaticLongMethodA(binder,set_work,work);
    BINDER_CHECK(!env->ExceptionCheck() && previous==-1 && env->CallStaticIntMethodA(binder,get_work,nullptr)==4242);
    jvalue back[1]{};back[0].j=previous;env->CallStaticVoidMethodA(binder,restore_work,back);
    BINDER_CHECK(!env->ExceptionCheck() && env->CallStaticIntMethodA(binder,get_work,nullptr)==-1);
    progress("BINDER",5);
    // Holders created by short-lived binders are released by the original
    // NativeAllocationRegistry cleaner after GC.
    const auto before=live_holders();const auto released_before=released_holders.load();
    for(int i=0;i<512;++i){auto value=env->NewObjectA(binder,constructor,args);BINDER_CHECK(value && !env->ExceptionCheck());env->DeleteLocalRef(value);}
    BINDER_CHECK(live_holders()>=before+512);
    progress("BINDER",6);
    auto runtime=env->FindClass("java/lang/Runtime");BINDER_CHECK(runtime);
    auto get_runtime=env->GetStaticMethodID(runtime,"getRuntime","()Ljava/lang/Runtime;");auto gc=env->GetMethodID(runtime,"gc","()V");
    auto finalization=env->GetMethodID(runtime,"runFinalization","()V");BINDER_CHECK(get_runtime && gc && finalization);
    auto current=env->CallStaticObjectMethodA(runtime,get_runtime,nullptr);BINDER_CHECK(current && !env->ExceptionCheck());
    for(int round=0;round<20 && released_holders.load()<released_before+512;++round) {
        env->CallVoidMethodA(current,gc,nullptr);progress("BINDER_GC",round);
        env->CallVoidMethodA(current,finalization,nullptr);BINDER_CHECK(!env->ExceptionCheck());Sleep(25);
    }
    progress("BINDER",7);
    BINDER_CHECK(released_holders.load()>=released_before+512);
    const jobject refs[]={binder,descriptor_text,token,read,default_type,service,stub,descriptor,host,resolved,process,runtime,current};
    for(auto ref:refs)env->DeleteLocalRef(ref);
    std::fputs("ANDRODOS_FRAMEWORK_STAGE=Local-Binder-AIDL-identity-and-finalizer-checked\n",stderr);std::fflush(stderr);
    return true;
#undef BINDER_CHECK
}

// Acceptance for A1 step 2: the original ServiceManager and ActivityManager
// Java code resolves host services through the in-process context object.
// Product run (AndroDosArtVmRunApp): installs the host services without the registry checks.
bool AndroDosInstallHostServices(JNIEnv* env) {
    auto services=env->FindClass("com/androdos/host/HostServices");if(!services)return false;
    auto install=env->GetStaticMethodID(services,"install","()V");if(!install)return false;
    env->CallStaticVoidMethodA(services,install,nullptr);
    env->DeleteLocalRef(services);return !env->ExceptionCheck();
}

bool AndroDosCheckFrameworkServiceRegistry(JNIEnv* env) {
    progress("REGISTRY",0);
#define REGISTRY_CHECK(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_REGISTRY_FAILURE_LINE=%d\n",__LINE__);if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}return false;}}while(false)
    auto services=env->FindClass("com/androdos/host/HostServices");REGISTRY_CHECK(services);
    auto install=env->GetStaticMethodID(services,"install","()V");REGISTRY_CHECK(install);
    env->CallStaticVoidMethodA(services,install,nullptr);REGISTRY_CHECK(!env->ExceptionCheck());
    // A second install is refused (host services are installed once per VM).
    env->CallStaticVoidMethodA(services,install,nullptr);REGISTRY_CHECK(env->ExceptionCheck());env->ExceptionClear();
    progress("REGISTRY",1);
    // The original lookup path, one step at a time (steps 11-14).
    auto internal=env->FindClass("com/android/internal/os/BinderInternal");REGISTRY_CHECK(internal);
    auto context_method=env->GetStaticMethodID(internal,"getContextObject","()Landroid/os/IBinder;");REGISTRY_CHECK(context_method);
    auto context=env->CallStaticObjectMethodA(internal,context_method,nullptr);REGISTRY_CHECK(context && !env->ExceptionCheck());
    progress("REGISTRY",11);
    auto native_type=env->FindClass("android/os/ServiceManagerNative");REGISTRY_CHECK(native_type);
    auto as_interface=env->GetStaticMethodID(native_type,"asInterface","(Landroid/os/IBinder;)Landroid/os/IServiceManager;");REGISTRY_CHECK(as_interface);
    jvalue context_arg[1]{};context_arg[0].l=context;
    auto proxy=env->CallStaticObjectMethodA(native_type,as_interface,context_arg);REGISTRY_CHECK(proxy && !env->ExceptionCheck());
    progress("REGISTRY",12);
    auto service_manager_type=env->FindClass("android/os/IServiceManager");REGISTRY_CHECK(service_manager_type);
    auto get_service2=env->GetMethodID(service_manager_type,"getService2","(Ljava/lang/String;)Landroid/os/Service;");REGISTRY_CHECK(get_service2);
    auto step_name=env->NewStringUTF("activity");REGISTRY_CHECK(step_name);
    jvalue step_arg[1]{};step_arg[0].l=step_name;
    auto service=env->CallObjectMethodA(proxy,get_service2,step_arg);REGISTRY_CHECK(service && !env->ExceptionCheck());
    progress("REGISTRY",13);
    auto event_log=env->FindClass("android/util/EventLog");REGISTRY_CHECK(event_log);
    auto write_event=env->GetStaticMethodID(event_log,"writeEvent","(ILjava/lang/String;)I");REGISTRY_CHECK(write_event);
    jvalue event_args[2]{};event_args[0].i=230000;event_args[1].l=step_name;
    REGISTRY_CHECK(env->CallStaticIntMethodA(event_log,write_event,event_args)==0 && !env->ExceptionCheck());
    progress("REGISTRY",14);
    auto manager=env->FindClass("android/os/ServiceManager");REGISTRY_CHECK(manager);
    auto get_service=env->GetStaticMethodID(manager,"getService","(Ljava/lang/String;)Landroid/os/IBinder;");REGISTRY_CHECK(get_service);
    auto activity_name=env->NewStringUTF("activity");auto absent_name=env->NewStringUTF("androdos.absent");
    auto app_name=env->NewStringUTF("androdos.app");REGISTRY_CHECK(activity_name && absent_name && app_name);
    jvalue name_arg[1]{};name_arg[0].l=activity_name;
    auto activity_binder=env->CallStaticObjectMethodA(manager,get_service,name_arg);REGISTRY_CHECK(activity_binder && !env->ExceptionCheck());
    progress("REGISTRY",2);
    name_arg[0].l=absent_name;
    auto absent=env->CallStaticObjectMethodA(manager,get_service,name_arg);REGISTRY_CHECK(!absent && !env->ExceptionCheck());
    progress("REGISTRY",3);
    // Original ActivityManager singleton: ServiceManager + IActivityManager.Stub.asInterface.
    auto activity_manager=env->FindClass("android/app/ActivityManager");REGISTRY_CHECK(activity_manager);
    auto am_get=env->GetStaticMethodID(activity_manager,"getService","()Landroid/app/IActivityManager;");REGISTRY_CHECK(am_get);
    auto am=env->CallStaticObjectMethodA(activity_manager,am_get,nullptr);REGISTRY_CHECK(am && !env->ExceptionCheck());
    auto host_am=env->FindClass("com/androdos/host/HostActivityManager");REGISTRY_CHECK(host_am && env->IsInstanceOf(am,host_am));
    auto interface_type=env->FindClass("android/os/IInterface");REGISTRY_CHECK(interface_type);
    auto as_binder=env->GetMethodID(interface_type,"asBinder","()Landroid/os/IBinder;");REGISTRY_CHECK(as_binder);
    auto am_binder=env->CallObjectMethodA(am,as_binder,nullptr);REGISTRY_CHECK(!env->ExceptionCheck() && env->IsSameObject(am_binder,activity_binder));
    progress("REGISTRY",4);
    // Applications may not publish system services.
    auto binder=env->FindClass("android/os/Binder");REGISTRY_CHECK(binder);
    auto constructor=env->GetMethodID(binder,"<init>","()V");REGISTRY_CHECK(constructor);
    auto app_binder=env->NewObjectA(binder,constructor,nullptr);REGISTRY_CHECK(app_binder && !env->ExceptionCheck());
    auto add=env->GetStaticMethodID(manager,"addService","(Ljava/lang/String;Landroid/os/IBinder;)V");REGISTRY_CHECK(add);
    jvalue add_args[2]{};add_args[0].l=app_name;add_args[1].l=app_binder;
    env->CallStaticVoidMethodA(manager,add,add_args);REGISTRY_CHECK(env->ExceptionCheck());
    auto thrown=env->ExceptionOccurred();env->ExceptionClear();
    auto security=env->FindClass("java/lang/SecurityException");REGISTRY_CHECK(security && thrown && env->IsInstanceOf(thrown,security));
    name_arg[0].l=app_name;
    auto app_lookup=env->CallStaticObjectMethodA(manager,get_service,name_arg);REGISTRY_CHECK(!app_lookup && !env->ExceptionCheck());
    progress("REGISTRY",5);
    auto list=env->GetStaticMethodID(manager,"listServices","()[Ljava/lang/String;");REGISTRY_CHECK(list);
    auto names=static_cast<jobjectArray>(env->CallStaticObjectMethodA(manager,list,nullptr));REGISTRY_CHECK(names && !env->ExceptionCheck());
    REGISTRY_CHECK(env->GetArrayLength(names)==1);
    auto first=static_cast<jstring>(env->GetObjectArrayElement(names,0));REGISTRY_CHECK(first);
    const char* first_text=env->GetStringUTFChars(first,nullptr);REGISTRY_CHECK(first_text);
    const bool listed=std::strcmp(first_text,"activity")==0;env->ReleaseStringUTFChars(first,first_text);REGISTRY_CHECK(listed);
    progress("REGISTRY",6);
    // The host call log proves the original rawGetService path was used.
    auto host_manager=env->FindClass("com/androdos/host/HostServiceManager");REGISTRY_CHECK(host_manager);
    auto calls_method=env->GetStaticMethodID(host_manager,"calls","()Ljava/util/List;");REGISTRY_CHECK(calls_method);
    auto calls=env->CallStaticObjectMethodA(host_manager,calls_method,nullptr);REGISTRY_CHECK(calls && !env->ExceptionCheck());
    auto object=env->FindClass("java/lang/Object");REGISTRY_CHECK(object);
    auto to_string=env->GetMethodID(object,"toString","()Ljava/lang/String;");REGISTRY_CHECK(to_string);
    auto calls_text=static_cast<jstring>(env->CallObjectMethodA(calls,to_string,nullptr));REGISTRY_CHECK(calls_text && !env->ExceptionCheck());
    const char* log=env->GetStringUTFChars(calls_text,nullptr);REGISTRY_CHECK(log);
    std::fprintf(stderr,"ANDRODOS_HOST_SERVICE_CALLS=%s\n",log);
    // The original ServiceManagerProxy answers getService2 through checkService2.
    const bool traced=std::strstr(log,"checkService2 activity") && std::strstr(log,"checkService2 androdos.absent") &&
        std::strstr(log,"addService androdos.app") && std::strstr(log,"listServices");
    env->ReleaseStringUTFChars(calls_text,log);REGISTRY_CHECK(traced);
    const jobject refs[]={services,manager,activity_name,absent_name,app_name,activity_binder,activity_manager,am,host_am,interface_type,am_binder,
        binder,app_binder,thrown,security,names,first,host_manager,calls,object,calls_text};
    for(auto ref:refs)env->DeleteLocalRef(ref);
    // An original Framework native that AndroDos does not implement must raise
    // UnsatisfiedLinkError in Java, not crash the process (step 20).
    progress("REGISTRY",19);
    {
        // There is no Binder driver, so a Binder thread pool is never joined.
        auto join=env->GetStaticMethodID(internal,"joinThreadPool","()V");REGISTRY_CHECK(join);
        env->CallStaticVoidMethodA(internal,join,nullptr);
        REGISTRY_CHECK(env->ExceptionCheck());
        auto missing=env->ExceptionOccurred();env->ExceptionClear();
        auto link_error=env->FindClass("java/lang/UnsatisfiedLinkError");REGISTRY_CHECK(link_error && env->IsInstanceOf(missing,link_error));
        progress("REGISTRY",20);
    }
    std::fputs("ANDRODOS_FRAMEWORK_STAGE=Host-service-registry-checked\n",stderr);std::fflush(stderr);
    return true;
#undef REGISTRY_CHECK
}
