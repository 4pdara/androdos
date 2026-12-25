#include "framework_abi.h"
#include "compiled_introspect.h"
#include <windows.h>
#include <tlhelp32.h>
#include "framework_gpu.h"
#include <jni.h>
#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <string>
#include <vector>
bool AndroDosRegisterFrameworkServices(JNIEnv*);
bool AndroDosCheckFrameworkServices(JNIEnv*);
bool AndroDosCheckClocks(JNIEnv*);
bool AndroDosRegisterFrameworkQueue(JNIEnv*);
bool AndroDosCheckFrameworkQueue(JNIEnv*);
void AndroDosShutdownFrameworkQueues();
bool AndroDosRegisterFrameworkBinder(JNIEnv*);
bool AndroDosCheckFrameworkBinder(JNIEnv*);
bool AndroDosCheckFrameworkServiceRegistry(JNIEnv*);
bool AndroDosCheckFrameworkParcel(JNIEnv*);
bool AndroDosRunActivityHost(JNIEnv*,const char*,int,bool*,bool*);
bool AndroDosInstallHostServices(JNIEnv*);
using AndroDosCanvasBind=int (*)(JNIEnv*,jobject,void*,int,int,int,int,int,int,int);
void AndroDosSetSurfaceCanvasBridge(AndroDosCanvasBind);
void AndroDosShutdownFrameworkWindows();
// A5: with ANDRODOS_GPU, windows present through the resource module's EGL
// presenter (gpu_present.cpp); without it, or if the module has none, the
// compositor keeps its GDI (CPU) presentation.
// HWUI's GPU renderer, when installed: released before the presenter stops.
using HwuiShutdown=void (*)();
static HwuiShutdown hwui_shutdown=nullptr;
static void shutdown_hwui_gpu() {
    if(!hwui_shutdown)return;
    std::fputs("ANDRODOS_GPU_HWUI_SHUTDOWN=vm-destroyed\n",stderr);std::fflush(stderr);
    hwui_shutdown();hwui_shutdown=nullptr;
}
static void install_gpu_bridge(HMODULE module,JNIEnv* env) {
    // A5 milestone 3: the resource module selected the renderer when it
    // registered (automatic selection with its self-check, or ANDRODOS_GPU)
    // and printed ANDRODOS_GPU_SELECT; CPU drawing installs nothing here.
    using Selected=int (*)();
    const auto gpu_selected=reinterpret_cast<Selected>(GetProcAddress(module,"AndroDosGpuSelected"));
    if(!gpu_selected || gpu_selected()!=1)return;
    static AndroDosGpuBridge bridge{};
    bridge.create=reinterpret_cast<decltype(bridge.create)>(GetProcAddress(module,"AndroDosGpuWindowCreate"));
    bridge.present=reinterpret_cast<decltype(bridge.present)>(GetProcAddress(module,"AndroDosGpuWindowPresent"));
    bridge.repaint=reinterpret_cast<decltype(bridge.repaint)>(GetProcAddress(module,"AndroDosGpuWindowRepaint"));
    bridge.presented=reinterpret_cast<decltype(bridge.presented)>(GetProcAddress(module,"AndroDosGpuWindowPresented"));
    bridge.destroy=reinterpret_cast<decltype(bridge.destroy)>(GetProcAddress(module,"AndroDosGpuWindowDestroy"));
    bridge.shutdown=reinterpret_cast<decltype(bridge.shutdown)>(GetProcAddress(module,"AndroDosGpuPresenterShutdown"));
    bridge.readback=reinterpret_cast<decltype(bridge.readback)>(GetProcAddress(module,"AndroDosGpuWindowReadback"));
    bridge.lost=reinterpret_cast<decltype(bridge.lost)>(GetProcAddress(module,"AndroDosGpuPresenterLost"));
    // A6 frame stages: presents with the frame's start; the presenter's stages.
    bridge.present_frame=reinterpret_cast<decltype(bridge.present_frame)>(GetProcAddress(module,"AndroDosGpuWindowPresentFrame"));
    bridge.set_stage_sink=reinterpret_cast<decltype(bridge.set_stage_sink)>(GetProcAddress(module,"AndroDosGpuSetStageSink"));
    // A6 shared frames: layers composited by the presenter, frames read and released.
    bridge.present_layers=reinterpret_cast<decltype(bridge.present_layers)>(GetProcAddress(module,"AndroDosGpuWindowPresentLayers"));
    bridge.frame_read=reinterpret_cast<decltype(bridge.frame_read)>(GetProcAddress(module,"AndroDosGpuFrameRead"));
    bridge.frame_release=reinterpret_cast<decltype(bridge.frame_release)>(GetProcAddress(module,"AndroDosGpuFrameRelease"));
    bridge.want_readback=reinterpret_cast<decltype(bridge.want_readback)>(GetProcAddress(module,"AndroDosGpuWindowWantReadback"));
    bridge.report=reinterpret_cast<decltype(bridge.report)>(GetProcAddress(module,"AndroDosGpuReport"));
    bridge.wait_presented=reinterpret_cast<decltype(bridge.wait_presented)>(GetProcAddress(module,"AndroDosGpuWindowWait"));
    const bool complete=bridge.create && bridge.present && bridge.repaint && bridge.presented && bridge.destroy && bridge.shutdown && bridge.readback && bridge.lost &&
        bridge.present_frame && bridge.set_stage_sink && bridge.present_layers && bridge.frame_read && bridge.frame_release && bridge.want_readback && bridge.report && bridge.wait_presented;
    if(complete)AndroDosSetGpuBridge(&bridge);
    std::fputs(complete?"ANDRODOS_GPU_BRIDGE=installed\n":"ANDRODOS_GPU_FALLBACK=cpu-no-presenter\n",stderr);std::fflush(stderr);
    if(!complete)return;
    // A5 milestone 2: HWUI's own GL pipeline. The resource module checks its
    // EGL platform (ANGLE) and registers the original HardwareRenderer JNI;
    // the activity host then enables ThreadedRenderer. Otherwise windows keep
    // drawing in software (ViewRootImpl.drawSoftware), presented on the GPU.
    using InstallHwui=int (*)(JNIEnv*,const AndroDosNativeWindowBridge*);
    auto install=reinterpret_cast<InstallHwui>(GetProcAddress(module,"AndroDosHwuiGpuInstall"));
    const bool hwui=install && install(env,AndroDosNativeWindowBridgeGet())==1 && !env->ExceptionCheck();
    if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}
    AndroDosSetHardwareRendererInstalled(hwui);
    if(hwui)hwui_shutdown=reinterpret_cast<HwuiShutdown>(GetProcAddress(module,"AndroDosHwuiGpuShutdown"));
    std::fputs(hwui?"ANDRODOS_GPU_HWUI=installed\n":"ANDRODOS_GPU_HWUI=cpu-fallback\n",stderr);std::fflush(stderr);
}

// The threads that used the processor most, by name: a run whose app never rests shows where it goes.
static void report_threads() {
    struct Used {uint64_t ms;DWORD id;std::string name;};
    std::vector<Used> all;
    HANDLE list=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);if(list==INVALID_HANDLE_VALUE)return;
    using Describe=HRESULT (WINAPI*)(HANDLE,PWSTR*);
    const auto describe=reinterpret_cast<Describe>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernelbase.dll"),"GetThreadDescription")));
    THREADENTRY32 entry{};entry.dwSize=sizeof entry;
    for(BOOL more=Thread32First(list,&entry);more;more=Thread32Next(list,&entry)) {
        if(entry.th32OwnerProcessID!=GetCurrentProcessId())continue;
        HANDLE thread=OpenThread(THREAD_QUERY_LIMITED_INFORMATION,FALSE,entry.th32ThreadID);if(!thread)continue;
        FILETIME made,ended,kernel,user;PWSTR wide=nullptr;
        if(GetThreadTimes(thread,&made,&ended,&kernel,&user)) {
            const auto ticks=[](const FILETIME& t){return (static_cast<uint64_t>(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
            Used used{(ticks(kernel)+ticks(user))/10000,entry.th32ThreadID,{}};
            if(describe && SUCCEEDED(describe(thread,&wide)) && wide)for(const wchar_t* c=wide;*c;++c)used.name+=*c>32 && *c<127?static_cast<char>(*c):'_';
            all.push_back(std::move(used));
        }
        if(wide)LocalFree(wide);
        CloseHandle(thread);
    }
    CloseHandle(list);
    std::sort(all.begin(),all.end(),[](const Used& a,const Used& b){return a.ms>b.ms;});
    if(all.size()>6)all.resize(6);
    std::fputs("ANDRODOS_APP_THREADS_CPU_MS",stderr);
    for(const auto& used:all)std::fprintf(stderr," %s:%lu=%llu",used.name.empty()?"-":used.name.c_str(),used.id,static_cast<unsigned long long>(used.ms));
    std::fputc('\n',stderr);
}
// A6 M-c: what ART's JIT did in this app process, from ART itself (its code
// cache report) and from the app's methods whose entry point is JIT code. With
// ANDRODOS_JIT_CODE_DUMP=1 (tests) every JIT code body is also written to the
// app's data directory for the TEB-slot code gate.
static void report_jit() {
    AdrJitStatus jit{};std::string report;std::vector<std::string> names;
    if(!AndroDosJitStatus(&jit,&report,&names,400)){std::fputs("ANDRODOS_JIT status=unavailable\n",stderr);return;}
    std::fprintf(stderr,"ANDRODOS_JIT enabled=%d app_methods=%llu boot_methods=%llu app_osr_methods=%llu boot_osr_methods=%llu jni_stubs=%llu\n",
        jit.enabled,static_cast<unsigned long long>(jit.app_methods),static_cast<unsigned long long>(jit.boot_methods),
        static_cast<unsigned long long>(jit.app_osr_methods),static_cast<unsigned long long>(jit.boot_osr_methods),
        static_cast<unsigned long long>(jit.jni_stubs));
    size_t start=0;
    while(start<report.size()){
        const auto end=report.find('\n',start);const auto line=report.substr(start,end==std::string::npos?std::string::npos:end-start);
        if(!line.empty())std::fprintf(stderr,"ANDRODOS_JIT_ART %s\n",line.c_str());
        if(end==std::string::npos)break;start=end+1;
    }
    for(const auto& name:names)std::fprintf(stderr,"ANDRODOS_JIT_APP_METHOD %s\n",name.c_str());
    char dump[2]{};
    if(jit.enabled && GetEnvironmentVariableA("ANDRODOS_JIT_CODE_DUMP",dump,2)==1 && dump[0]=='1'){
        uint64_t bodies=0,bytes=0;
        // The engine names the app's data directory from here (ANDROID_DATA): the
        // working directory is a copy of the runtime that the apps share.
        char data[1024]{};const DWORD length=GetEnvironmentVariableA("ANDROID_DATA",data,sizeof(data));
        if(length>0 && length<sizeof(data) && AndroDosJitCodeDump((std::string(data)+"/androdos-jit-code.bin").c_str(),&bodies,&bytes))
            std::fprintf(stderr,"ANDRODOS_JIT_CODE_DUMP bodies=%llu bytes=%llu\n",static_cast<unsigned long long>(bodies),static_cast<unsigned long long>(bytes));
        else std::fputs("ANDRODOS_JIT_CODE_DUMP failed\n",stderr);
    }
    std::fflush(stderr);
}

// This is a component probe, not an Activity launcher or a UI success claim.
// It uses the actual Framework implementation class and the signed APK subclass.
extern "C" __declspec(dllexport) int AndroDosArtVmFrameworkProbe(
        const char* boot,const char* apk,AdrFrameworkProbeStats* stats) {
    if(!stats || stats->version!=ADR_FRAMEWORK_PROBE_VERSION || !boot || !apk)return 64;
    *stats={ADR_FRAMEWORK_PROBE_VERSION};
    // Framework logs share stderr with the stage markers; unbuffered, a killed
    // or timed-out child keeps every line written before it stopped.
    std::setvbuf(stderr,nullptr,_IONBF,0);
#define REQUIRE_PROBE(value) do {if(!(value)){stats->failure_line=__LINE__;return 1;}}while(false)
    HANDLE token=nullptr;REQUIRE_PROBE(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token));
    DWORD contained=0,received=0;
    const bool token_ok=GetTokenInformation(token,TokenIsAppContainer,&contained,sizeof(contained),&received)!=FALSE;
    CloseHandle(token);REQUIRE_PROBE(token_ok && contained==1);stats->appcontainer=1;
    std::vector<std::string> strings={std::string("-Xbootclasspath:")+boot,std::string("-Djava.class.path=")+apk,
        "-Xint","-Xusejit:false","-Xnoimage-dex2oat","-Xcheck:jni","-Xms8m","-Xmx32m"};
    std::vector<JavaVMOption> options;for(auto& s:strings)options.push_back({s.data(),nullptr});
    JavaVMInitArgs args{};args.version=JNI_VERSION_1_6;args.nOptions=static_cast<jint>(options.size());args.options=options.data();
    JavaVM* vm=nullptr;JNIEnv* env=nullptr;
    std::fputs("ANDRODOS_FRAMEWORK_STAGE=CreateVM\n",stderr);std::fflush(stderr);
    REQUIRE_PROBE(JNI_CreateJavaVM(&vm,&env,&args)==JNI_OK && vm && env);stats->vm_created=1;
    auto exception=[&](){if(!env->ExceptionCheck())return false;env->ExceptionDescribe();env->ExceptionClear();return true;};
    // A reflective upstream absence check must not discover a test runner.
    auto forbidden=env->FindClass("org/robolectric/Robolectric");
    REQUIRE_PROBE(!forbidden && env->ExceptionCheck());
    auto missing=env->ExceptionOccurred();env->ExceptionClear();
    auto not_found=env->FindClass("java/lang/NoClassDefFoundError");
    REQUIRE_PROBE(!exception() && not_found);
    auto class_not_found=env->FindClass("java/lang/ClassNotFoundException");
    REQUIRE_PROBE(!exception() && class_not_found);
    const bool absent=env->IsInstanceOf(missing,not_found) || env->IsInstanceOf(missing,class_not_found);
    if(!absent){env->Throw(missing);exception();}
    REQUIRE_PROBE(absent);
    env->DeleteLocalRef(missing);env->DeleteLocalRef(not_found);env->DeleteLocalRef(class_not_found);
    std::fputs("ANDRODOS_FRAMEWORK_STAGE=Absent-test-runner-checked\n",stderr);std::fflush(stderr);
    const bool registered=AndroDosRegisterFrameworkServices(env);
    REQUIRE_PROBE(!exception() && registered);
    const bool services_checked=AndroDosCheckFrameworkServices(env);
    REQUIRE_PROBE(!exception() && services_checked);
    std::fputs("ANDRODOS_FRAMEWORK_STAGE=Properties-and-clocks-checked\n",stderr);std::fflush(stderr);
    const bool queue_registered=AndroDosRegisterFrameworkQueue(env);
    REQUIRE_PROBE(!exception() && queue_registered);
    auto looper=env->FindClass("android/os/Looper");REQUIRE_PROBE(!exception() && looper);
    auto prepare=env->GetStaticMethodID(looper,"prepareMainLooper","()V");REQUIRE_PROBE(!exception() && prepare);
    env->CallStaticVoidMethodA(looper,prepare,nullptr);REQUIRE_PROBE(!exception());
    env->DeleteLocalRef(looper);
    std::fputs("ANDRODOS_FRAMEWORK_STAGE=Main-Looper-prepared\n",stderr);std::fflush(stderr);
    const bool queue_checked=AndroDosCheckFrameworkQueue(env);
    REQUIRE_PROBE(!exception() && queue_checked);
    std::fputs("ANDRODOS_FRAMEWORK_STAGE=Queue-wait-wake-and-rejections-checked\n",stderr);std::fflush(stderr);
    const bool binder_registered=AndroDosRegisterFrameworkBinder(env);
    REQUIRE_PROBE(!exception() && binder_registered);
    const bool binder_checked=AndroDosCheckFrameworkBinder(env);
    REQUIRE_PROBE(!exception() && binder_checked);
    const bool registry_checked=AndroDosCheckFrameworkServiceRegistry(env);
    REQUIRE_PROBE(!exception() && registry_checked);
    const bool parcel_checked=AndroDosCheckFrameworkParcel(env);
    REQUIRE_PROBE(!exception() && parcel_checked);
    auto activity=env->FindClass("android/app/Activity");REQUIRE_PROBE(!exception() && activity);stats->activity_class_resolved=1;
    std::fputs("ANDRODOS_FRAMEWORK_STAGE=Activity-class-resolved\n",stderr);std::fflush(stderr);
    auto probe=env->FindClass("com/androdos/artfixture/ProbeActivity");REQUIRE_PROBE(!exception() && probe);stats->apk_class_resolved=1;
    auto parent=env->GetSuperclass(probe);REQUIRE_PROBE(!exception() && parent && env->IsSameObject(parent,activity));
    auto constructor=env->GetMethodID(probe,"<init>","()V");REQUIRE_PROBE(!exception() && constructor);
    auto instance=env->NewObjectA(probe,constructor,nullptr);REQUIRE_PROBE(!exception() && instance);
    REQUIRE_PROBE(env->IsInstanceOf(instance,activity));stats->activity_constructed=1;
    std::fputs("ANDRODOS_FRAMEWORK_STAGE=APK-Activity-constructed\n",stderr);std::fflush(stderr);
    using ClearResources=void (*)();ClearResources clear_resources=nullptr;
    wchar_t resource_mode[2]{};
    const auto resource_mode_length=GetEnvironmentVariableW(L"ANDRODOS_FRAMEWORK_RESOURCES",resource_mode,2);
    REQUIRE_PROBE(resource_mode_length==0 || (resource_mode_length==1 && resource_mode[0]==L'1'));
    if(resource_mode_length==1) {
        wchar_t path[32768]{};const auto length=GetFullPathNameW(L"AndroDosFrameworkResources.dll",32768,path,nullptr);
        REQUIRE_PROBE(length>0 && length<32768);
        auto module=LoadLibraryExW(path,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);REQUIRE_PROBE(module);
        using RegisterResources=int (*)(JNIEnv*);using CheckResources=int (*)(JNIEnv*,const char*,const char*);
        auto register_resources=reinterpret_cast<RegisterResources>(GetProcAddress(module,"AndroDosRegisterFrameworkResources"));
        auto check_resources=reinterpret_cast<CheckResources>(GetProcAddress(module,"AndroDosCheckFrameworkResources"));
        clear_resources=reinterpret_cast<ClearResources>(GetProcAddress(module,"AndroDosClearFrameworkResourceVm"));
        REQUIRE_PROBE(register_resources && check_resources && clear_resources);
        // Software Canvas binding for Surface.lockCanvas (A2); present when the
        // module carries the Java Canvas JNI.
        AndroDosSetSurfaceCanvasBridge(reinterpret_cast<AndroDosCanvasBind>(GetProcAddress(module,"AndroDosCanvasBindPixels")));
        const auto registered=register_resources(env);REQUIRE_PROBE(!exception() && registered==0);
        const auto checked=check_resources(env,"boot/framework.jar",apk);REQUIRE_PROBE(!exception() && checked==0);
        install_gpu_bridge(module,env);
        std::fputs("ANDRODOS_FRAMEWORK_STAGE=Original-resource-JNI-checked\n",stderr);std::fflush(stderr);
        // JNI function pointers remain registered until VM shutdown. Retain the
        // provider image for process lifetime, just like the ART native bundle.
    }
    // A1 steps 3-4 diagnostic: original ActivityThread, bindApplication and
    // ClientTransactions through the host services. Requested separately by the
    // engine; it needs the resource JNI (PackageParser, LoadedApk resources).
    wchar_t activity_mode[2]{};
    const auto activity_mode_length=GetEnvironmentVariableW(L"ANDRODOS_ACTIVITY_HOST",activity_mode,2);
    REQUIRE_PROBE(activity_mode_length==0 || (activity_mode_length==1 && activity_mode[0]>=L'1' && activity_mode[0]<=L'3'));
    if(activity_mode_length==1) {
        REQUIRE_PROBE(resource_mode_length==1);
        bool lifecycle=false;
        bool ui=false;
        const bool ran=AndroDosRunActivityHost(env,apk,static_cast<int>(activity_mode[0]-L'0'),&lifecycle,&ui);REQUIRE_PROBE(!exception() && ran);
        AndroDosPrintFrameStats();
        stats->ui_verified=ui?1:0;
        stats->lifecycle_called=lifecycle?1:0;
    }
    // Activity.attach, lifecycle and View/Canvas/window integration must precede
    // any ordinary APK/UI claim. This probe deliberately leaves those flags false.
    env->DeleteLocalRef(instance);env->DeleteLocalRef(parent);env->DeleteLocalRef(probe);env->DeleteLocalRef(activity);
    REQUIRE_PROBE(vm->DestroyJavaVM()==JNI_OK);stats->vm_destroyed=1;
    if(clear_resources)clear_resources();
    AndroDosShutdownFrameworkQueues();
    shutdown_hwui_gpu();
    AndroDosShutdownFrameworkWindows();
    if(AndroDosHardwareRendererInstalled()) {
        // HWUI's RenderThread and worker pool stay: the process ends after the report.
        stats->renderer_threads=1;
        std::fputs("ANDRODOS_GPU_HWUI_SHUTDOWN=windows-closed\n",stderr);std::fflush(stderr);
    }
    JavaVM* found=nullptr;jsize count=-1;REQUIRE_PROBE(JNI_GetCreatedJavaVMs(&found,1,&count)==JNI_OK && count==0);
    return 0;
#undef REQUIRE_PROBE
}

// Product run mode (A3, art/framework/ACTIVITY-HOST.md "Product run"): the
// engine's run-app command runs any signed APK for the user. The same
// Framework, host services and window host as the qualified probe, prepared
// the way the zygote prepares an app process, without fixture checks or test
// steps: the launcher Activity runs until the user closes its window.
// stats->lifecycle_called reports that the app started, ran and was closed.
void AndroDosShutdownFileObservers();
void AndroDosShutdownWebView();
// The app's native code ends its process (exit_group, bionic_runtime.cpp),
// as an Android app may (SDL apps call exit() at the end of their main): the
// product run's report is completed here from the host's own lifecycle state
// and handed to the engine's child (AndroDosArtVmSetProcessExitReport), which
// writes it before the process ends. Only while AndroDosArtVmRunApp runs.
namespace {
struct AppProcessExit {
    std::atomic<AdrFrameworkProbeStats*> stats{nullptr};
    JavaVM* vm=nullptr;bool boot_image=false;
    void (*report)(void*)=nullptr;void* context=nullptr;
};
AppProcessExit app_process_exit;
struct AppProcessExitScope {~AppProcessExitScope(){app_process_exit.stats.store(nullptr);}};
}
extern "C" __declspec(dllexport) void AndroDosArtVmSetProcessExitReport(void (*report)(void*),void* context) {
    app_process_exit.report=report;app_process_exit.context=context;
}
void AndroDosAppProcessExit(int status,const char* reason) {
    AdrFrameworkProbeStats* stats=app_process_exit.stats.exchange(nullptr);
    if(!stats || !app_process_exit.vm)return;
    JNIEnv* env=nullptr;
    if(app_process_exit.vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)!=JNI_OK) {
        JavaVMAttachArgs args{JNI_VERSION_1_6,const_cast<char*>("androdos-process-exit"),nullptr};
        if(app_process_exit.vm->AttachCurrentThreadAsDaemon(&env,&args)!=JNI_OK)env=nullptr;
    }
    bool closed=false;jint left=-1;
    if(env && !env->ExceptionCheck()) {
        if(auto launcher=env->FindClass("com/androdos/host/HostActivityLauncher")) {
            auto ended=env->GetStaticMethodID(launcher,"ranAndClosedAtExit","(I)Z");
            if(ended){jvalue value{};value.i=status;closed=env->CallStaticBooleanMethodA(launcher,ended,&value)==JNI_TRUE;}
            if(!env->ExceptionCheck()) {
                auto count=env->GetStaticMethodID(launcher,"threadsLeft","()I");
                if(count)left=env->CallStaticIntMethodA(launcher,count,nullptr);
            }
            env->DeleteLocalRef(launcher);
        }
        if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();closed=false;left=-1;}
    }
    stats->lifecycle_called=closed?1:0;
    if(left>0)stats->threads_left=static_cast<uint64_t>(left);
    if(AndroDosHardwareRendererInstalled())stats->renderer_threads=1;
    std::fprintf(stderr,"ANDRODOS_APP_PROCESS_END=%s status=%d ran-and-closed=%d threads-left %d\n",reason,status,closed?1:0,static_cast<int>(left));
    if(app_process_exit.boot_image)report_jit();
    report_threads();
    std::fflush(stderr);
    if(app_process_exit.report)app_process_exit.report(app_process_exit.context);
}
void AndroDosAppProcessExit(int status){AndroDosAppProcessExit(status,"exit-group");}
void AndroDosPrintFrameStatsAtExit();  // framework_surface.cpp
// The app's Java code ends its process (System.exit / Runtime.exit, after its
// shutdown hooks ran): libcore's Runtime.nativeExit calls JVM_Exit, which
// calls ART's exit hook (the runtime's "exit" option) before exit(). An
// Android app may do this (libGDX games such as Mindustry exit when their
// window closes); its process then ends, as with exit_group: the same report
// (frames, the run's lifecycle), and the process ends here. exit() would run
// the C runtime's atexit handlers and static destructors under the app's
// running threads, and the engine's child would never write its report.
// Only for the product run (AndroDosArtVmRunApp).
static void app_system_exit(jint status) {
    std::fprintf(stderr,"ANDRODOS_APP_SYSTEM_EXIT status=%d\n",static_cast<int>(status));std::fflush(stderr);
    AndroDosPrintFrameStatsAtExit();  // the activity host's end-of-run report, which it never reaches now
    AndroDosAppProcessExit(static_cast<int>(status&0xff),"system-exit");  // the engine's report of the run
    TerminateProcess(GetCurrentProcess(),static_cast<UINT>(status&0xff));for(;;)Sleep(INFINITE);
}
// The app kills its own process (Process.killProcess(Process.myPid()), an Exit
// button on Android): the end of the run, not a crash.
void AndroDosAppEndsItself(int signal) {
    std::fprintf(stderr,"ANDRODOS_APP_KILLED_ITSELF signal=%d\n",signal);std::fflush(stderr);
    AndroDosPrintFrameStatsAtExit();
    AndroDosAppProcessExit(0,"killed-itself");
    TerminateProcess(GetCurrentProcess(),0);for(;;)Sleep(INFINITE);
}
extern "C" __declspec(dllexport) void AndroDosArtVmAppEndsItself(int signal){AndroDosAppEndsItself(signal);}  // os_more.cpp
// abort() in a module of ours ends the process with 3 and, unless its caller wrote something, without a word
// (BoringSSL's never does). It is the same abort for them all (msvcrt.dll), so one handler tells who called it,
// in the engine's words for a fault (sandbox.cpp, crash_location; scripts/crash-symbolize.py names the places).
static void tell_abort(int) {
    void* frames[40]{};const unsigned depth=RtlCaptureStackBackTrace(1,40,frames,nullptr);bool told=false;
    for(int pass=0;pass<2;++pass)for(unsigned i=0;i<depth;++i) {
        HMODULE module=nullptr;wchar_t path[512]{};
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,static_cast<LPCWSTR>(frames[i]),&module))module=nullptr;
        if(!module && pass==0)continue;
        const DWORD count=module?GetModuleFileNameW(module,path,512):0;const wchar_t* leaf=path;
        for(const wchar_t* c=path;*c;++c)if(*c==L'\\')leaf=c+1;
        if(pass==0 && (count==0 || _wcsicmp(leaf,L"msvcrt.dll")==0))continue;
        const auto pc=reinterpret_cast<unsigned long long>(frames[i]),base=reinterpret_cast<unsigned long long>(module);
        char line[256];int size;
        if(module)size=std::snprintf(line,sizeof line,"%s pc=%016llx base=%016llx rva=%016llx module=%.60ls\n",pass?"ANDRODOS_BACKTRACE":"ANDRODOS_ENGINE_FAULT code=abort",pc,base,pc-base,leaf);
        else size=std::snprintf(line,sizeof line,"ANDRODOS_BACKTRACE pc=%016llx\n",pc);
        DWORD written=0;if(size>0)WriteFile(GetStdHandle(STD_ERROR_HANDLE),line,static_cast<DWORD>(size),&written,nullptr);
        if(pass==0){told=true;break;}
    }
    if(!told){static const char line[]="ANDRODOS_ENGINE_FAULT code=abort\n";DWORD written=0;WriteFile(GetStdHandle(STD_ERROR_HANDLE),line,sizeof line-1,&written,nullptr);}
}
extern "C" __declspec(dllexport) int AndroDosArtVmRunApp(
        const char* boot,const char* apk,AdrFrameworkProbeStats* stats) {
    if(!stats || stats->version!=ADR_FRAMEWORK_PROBE_VERSION || !boot || !apk)return 64;
    *stats={ADR_FRAMEWORK_PROBE_VERSION};
    AppProcessExitScope process_exit_scope;
    std::setvbuf(stderr,nullptr,_IONBF,0);
    std::signal(SIGABRT,tell_abort);
    // An app that fails once its VM runs ends like a crashed Android app: the
    // process is killed. Returning would wait for the app's own threads.
#define REQUIRE_APP(value) do {if(!(value)){stats->failure_line=__LINE__;std::fprintf(stderr,"ANDRODOS_APP_FAILURE_LINE=%d\n",__LINE__); \
    if(stats->vm_created){std::fflush(stderr);TerminateProcess(GetCurrentProcess(),3);}return 1;}}while(false)
    HANDLE token=nullptr;REQUIRE_APP(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token));
    DWORD contained=0,received=0;
    const bool token_ok=GetTokenInformation(token,TokenIsAppContainer,&contained,sizeof(contained),&received)!=FALSE;
    CloseHandle(token);REQUIRE_APP(token_ok && contained==1);stats->appcontainer=1;
    // A6 M-b: with the boot image the engine staged and verified
    // (ANDRODOS_BOOT_IMAGE=1, boot/x86_64 beside the boot jars), the boot class
    // path runs as its compiled code, and ART's JIT compiles the app's hot
    // methods (A6 M-c: the compiler is linked into this runtime, its code cache
    // is two views of one pagefile section); without it, everything is
    // interpreted (-Xint, no JIT) as before. A heap for real apps. JNI checking is on only when asked
    // (ANDRODOS_CHECK_JNI=1, tests), as Android runs non-debuggable apps
    // without CheckJNI.
    bool boot_image=false;
    {char mode[2]{};boot_image=GetEnvironmentVariableA("ANDRODOS_BOOT_IMAGE",mode,2)==1 && mode[0]=='1' &&
        GetFileAttributesW(L"boot\\x86_64\\boot.art")!=INVALID_FILE_ATTRIBUTES;}
    // The class path of an app's process on a phone (the zygote's): the runtime's own class loader
    // finds no class of the app, which LoadedApk's loader has. microG's maps rely on it: with the
    // app's file here they were given the app's classes in place of their own.
    std::vector<std::string> strings={std::string("-Xbootclasspath:")+boot,"-Djava.class.path=."};
    if(boot_image){
        strings.push_back(std::string("-Xbootclasspath-locations:")+boot);strings.push_back("-Ximage:boot/boot.art");
        // The JIT with the thresholds ART used by default in Android 7 to 9
        // (compile at 10000 samples, warm up and profile at half of it): a
        // desktop session is short, and today's default (0xffff) leaves most
        // of an app's startup code interpreted. Nothing on Windows reads the
        // mini debug info (GDB JIT interface), so it is not generated.
        for(const char* option:{"-Xusejit:true","-Xjitwarmupthreshold:5000","-Xjitthreshold:10000",
                                "-Xcompiler-option","--no-generate-mini-debug-info"})strings.push_back(option);
    }else for(const char* option:{"-Xint","-Xusejit:false"})strings.push_back(option);
    for(const char* option:{"-Xnoimage-dex2oat","-Xms16m","-Xmx384m"})strings.push_back(option);
    {char check[2]{};if(GetEnvironmentVariableA("ANDRODOS_CHECK_JNI",check,2)==1 && check[0]=='1')strings.push_back("-Xcheck:jni");}
    std::vector<JavaVMOption> options;for(auto& s:strings)options.push_back({s.data(),nullptr});
    // ART's exit hook (parsed_options.cc "exit", Runtime::CallExitHook): System.exit.
    static char exit_option[]="exit";
    options.push_back({exit_option,reinterpret_cast<void*>(&app_system_exit)});
    JavaVMInitArgs args{};args.version=JNI_VERSION_1_6;args.nOptions=static_cast<jint>(options.size());args.options=options.data();
    JavaVM* vm=nullptr;JNIEnv* env=nullptr;
    REQUIRE_APP(JNI_CreateJavaVM(&vm,&env,&args)==JNI_OK && vm && env);stats->vm_created=1;
    app_process_exit.vm=vm;app_process_exit.boot_image=boot_image;app_process_exit.stats.store(stats);
    auto exception=[&](){if(!env->ExceptionCheck())return false;env->ExceptionDescribe();env->ExceptionClear();return true;};
    if(boot_image){
        // Whether ART used the image (it falls back to running without one when an
        // image does not load) and how much of it enters compiled code.
        AdrBootImageStatus image{};REQUIRE_APP(AndroDosBootImageStatus(&image));
        std::fprintf(stderr,"ANDRODOS_BOOT_IMAGE loaded=%d spaces=%llu image_bytes=%llu oat_bytes=%llu methods=%llu compiled_methods=%llu\n",
            image.spaces>0?1:0,static_cast<unsigned long long>(image.spaces),static_cast<unsigned long long>(image.image_bytes),
            static_cast<unsigned long long>(image.oat_bytes),static_cast<unsigned long long>(image.methods),
            static_cast<unsigned long long>(image.compiled_methods));
    }else std::fputs("ANDRODOS_BOOT_IMAGE loaded=0 interpreter\n",stderr);
    REQUIRE_APP(AndroDosRegisterFrameworkServices(env) && !exception());
    // One monotonic clock or no first frame (a laptop that slept): checked and logged.
    REQUIRE_APP(AndroDosCheckClocks(env) && !exception());
    REQUIRE_APP(AndroDosRegisterFrameworkQueue(env) && !exception());
    auto looper=env->FindClass("android/os/Looper");REQUIRE_APP(!exception() && looper);
    auto prepare=env->GetStaticMethodID(looper,"prepareMainLooper","()V");REQUIRE_APP(!exception() && prepare);
    env->CallStaticVoidMethodA(looper,prepare,nullptr);REQUIRE_APP(!exception());
    env->DeleteLocalRef(looper);
    REQUIRE_APP(AndroDosRegisterFrameworkBinder(env) && !exception());
    REQUIRE_APP(AndroDosInstallHostServices(env) && !exception());
    std::fputs("ANDRODOS_FRAMEWORK_STAGE=App-process-services-ready\n",stderr);
    wchar_t path[32768]{};const auto length=GetFullPathNameW(L"AndroDosFrameworkResources.dll",32768,path,nullptr);
    REQUIRE_APP(length>0 && length<32768);
    auto module=LoadLibraryExW(path,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);REQUIRE_APP(module);
    using RegisterResources=int (*)(JNIEnv*);using PrepareResources=int (*)(JNIEnv*,const char*);using ClearResources=void (*)();
    auto register_resources=reinterpret_cast<RegisterResources>(GetProcAddress(module,"AndroDosRegisterFrameworkResources"));
    auto prepare_resources=reinterpret_cast<PrepareResources>(GetProcAddress(module,"AndroDosPrepareFrameworkResources"));
    auto clear_resources=reinterpret_cast<ClearResources>(GetProcAddress(module,"AndroDosClearFrameworkResourceVm"));
    auto bind_canvas=reinterpret_cast<AndroDosCanvasBind>(GetProcAddress(module,"AndroDosCanvasBindPixels"));
    // Windows need the software Canvas binding (Surface.lockCanvas).
    REQUIRE_APP(register_resources && prepare_resources && clear_resources && bind_canvas);
    AndroDosSetSurfaceCanvasBridge(bind_canvas);
    REQUIRE_APP(register_resources(env)==0 && !exception());
    install_gpu_bridge(module,env);
    REQUIRE_APP(prepare_resources(env,"boot/framework.jar")==0 && !exception());
    bool ran=false,ui=false;
    REQUIRE_APP(AndroDosRunActivityHost(env,apk,4,&ran,&ui) && !exception());
    // WebView2 closes before the process ends, so the app's cookies and web
    // storage are written (only if the app used a WebView).
    AndroDosShutdownWebView();
    AndroDosPrintFrameStats();
    stats->lifecycle_called=ran?1:0;
    if(boot_image)report_jit();
    // The activity host reports app failures (an uncaught exception, a
    // missing service) itself and returns; the app did not run to its close.
    REQUIRE_APP(ran);
    // FileObserver's thread is not a daemon: end its loop before the VM goes.
    AndroDosShutdownFileObservers();
    // Threads the app left running after it closed: Android kills a finished
    // app's process without waiting for them. DestroyJavaVM would wait
    // forever, so the process ends instead (the engine's child does it after
    // its report); the VM is not destroyed and says so.
    {
        auto launcher=env->FindClass("com/androdos/host/HostActivityLauncher");REQUIRE_APP(!exception() && launcher);
        auto count=env->GetStaticMethodID(launcher,"threadsLeft","()I");REQUIRE_APP(!exception() && count);
        const jint left=env->CallStaticIntMethodA(launcher,count,nullptr);REQUIRE_APP(!exception() && left>=0);
        env->DeleteLocalRef(launcher);
        if(left>0) {
            stats->threads_left=static_cast<uint64_t>(left);
            // HWUI's RenderThread and workers stay as well (reported as for a
            // process whose VM was destroyed).
            if(AndroDosHardwareRendererInstalled())stats->renderer_threads=1;
            std::fprintf(stderr,"ANDRODOS_APP_PROCESS_END=threads-left %d\n",static_cast<int>(left));report_threads();std::fflush(stderr);
            return 0;
        }
        // No thread left: the process ends here as well. Destroying the VM under
        // a daemon thread that is in native code faults when that thread returns
        // (GenericJniMethodEnd reads the freed ArtMethod, run 50985233497).
        char destroy[2]{};
        if(!(GetEnvironmentVariableA("ANDRODOS_APP_DESTROY_VM",destroy,2)==1 && destroy[0]=='1')) {
            stats->process_ended=1;
            if(AndroDosHardwareRendererInstalled())stats->renderer_threads=1;
            std::fputs("ANDRODOS_APP_PROCESS_END=closed\n",stderr);report_threads();std::fflush(stderr);
            return 0;
        }
    }
    REQUIRE_APP(vm->DestroyJavaVM()==JNI_OK);stats->vm_destroyed=1;
    clear_resources();
    AndroDosShutdownFrameworkQueues();
    shutdown_hwui_gpu();
    AndroDosShutdownFrameworkWindows();
    if(AndroDosHardwareRendererInstalled()) {
        // HWUI's RenderThread and worker pool stay: the process ends after the report.
        stats->renderer_threads=1;
        std::fputs("ANDRODOS_GPU_HWUI_SHUTDOWN=windows-closed\n",stderr);std::fflush(stderr);
    }
    return 0;
#undef REQUIRE_APP
}
