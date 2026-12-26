// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// A1 steps 3-4 driver (art/framework/ACTIVITY-HOST.md): runs the original
// ActivityThread for the signed APK inside the AppContainer. The engine only
// constructs ActivityThread, calls its original attach(false, seq) and pumps
// the original main Looper with Looper.loopOnce. Everything else - bindApplication,
// LoadedApk, Application, ClientTransaction, Activity lifecycle - is original
// Framework code reached through the AndroDos host services in
// boot/androdos-host.jar. JNI is used because ActivityThread() and attach are
// not public API; it changes no access rule inside the VM.
//
// Diagnostic until qualified: it reports every stage and the observed callback
// list, and the probe stats claim nothing (lifecycle_called stays 0).
#include <windows.h>
#include <jni.h>
#include <cstdio>
#include <cstring>
#include <string>

namespace {
void stage(const char* name){std::fprintf(stderr,"ANDRODOS_ACTIVITY_STAGE=%s\n",name);std::fflush(stderr);}
void print_string(JNIEnv* env,const char* label,jobject value) {
    if(!value){std::fprintf(stderr,"%s=null\n",label);return;}
    auto text=env->GetStringUTFChars(static_cast<jstring>(value),nullptr);
    if(text){std::fprintf(stderr,"%s=%s\n",label,text);env->ReleaseStringUTFChars(static_cast<jstring>(value),text);}
    std::fflush(stderr);
}
bool failed(JNIEnv* env,int line) {
    std::fprintf(stderr,"ANDRODOS_ACTIVITY_FAILURE_LINE=%d\n",line);std::fflush(stderr);
    // As RuntimeInit names an exception that ends an app.
    if(env->ExceptionCheck()){std::fprintf(stderr,"FATAL EXCEPTION: main\n");std::fflush(stderr);env->ExceptionDescribe();env->ExceptionClear();}
    return true;
}
void report(JNIEnv* env,jclass launcher) {
    auto result=env->GetStaticMethodID(launcher,"result","()Ljava/lang/String;");
    if(result){auto value=env->CallStaticObjectMethodA(launcher,result,nullptr);
        if(!env->ExceptionCheck())print_string(env,"ANDRODOS_ACTIVITY_RESULT",value);else env->ExceptionClear();}
    auto log=env->FindClass("com/androdos/host/HostLog");if(!log){env->ExceptionClear();return;}
    auto calls=env->GetStaticMethodID(log,"calls","()Ljava/util/List;");
    auto object=env->FindClass("java/lang/Object");
    auto to_string=object?env->GetMethodID(object,"toString","()Ljava/lang/String;"):nullptr;
    if(calls && to_string){auto list=env->CallStaticObjectMethodA(log,calls,nullptr);
        if(!env->ExceptionCheck() && list)print_string(env,"ANDRODOS_ACTIVITY_HOST_CALLS",env->CallObjectMethodA(list,to_string,nullptr));}
    if(env->ExceptionCheck())env->ExceptionClear();
}
}

// Returns false only when the driver itself cannot start (missing classes);
// Framework failures are reported through the markers above.
bool AndroDosRegisterHostCompositor(JNIEnv*);
bool AndroDosRegisterHostDisplay(JNIEnv*);
bool AndroDosRegisterHostKeyboard(JNIEnv*);
bool AndroDosRegisterHostKeystore(JNIEnv*);
bool AndroDosRegisterHostWindowsFiles(JNIEnv*);
bool AndroDosRegisterHostDesktop(JNIEnv*);
bool AndroDosRegisterHostLocation(JNIEnv*);
bool AndroDosRegisterHostBluetooth(JNIEnv*);
bool AndroDosRegisterHostNetwork(JNIEnv*);
bool AndroDosRegisterHostProxy(JNIEnv*);
bool AndroDosRegisterHostRemote(JNIEnv*);

// mode 1: lifecycle (A1); 2: windows and input (A2); 3: windows and the
// restore check of a second run over the same app data (A3); 4: the product
// run - the app's windows for the user, no checks and no time limit, until the
// user closes them (*lifecycle: the app ran and was closed).
bool AndroDosRunActivityHost(JNIEnv* env,const char* apk,int mode,bool* lifecycle,bool* ui) {
    const bool present_windows=mode>=2;
    *ui=false;
    *lifecycle=false;
#define ACTIVITY_CHECK(value) do {if(!(value)){failed(env,__LINE__);if(launcher)report(env,launcher);return true;}}while(false)
    jclass launcher=nullptr;
    stage("Prepare");
    launcher=env->FindClass("com/androdos/host/HostActivityLauncher");
    if(!launcher){failed(env,__LINE__);return false;}
    // The display's DPI and the system languages come from Windows.
    if(!AndroDosRegisterHostDisplay(env)){failed(env,__LINE__);return false;}
    // The host window manager reads back each window's first frame (A2).
    if(present_windows && !AndroDosRegisterHostCompositor(env)){failed(env,__LINE__);return false;}
    if(!AndroDosRegisterHostKeyboard(env)){failed(env,__LINE__);return false;}
    if(!AndroDosRegisterHostKeystore(env)){failed(env,__LINE__);return false;}
    // Windows' Open dialog through the engine (framework_file_pick.cpp).
    if(!AndroDosRegisterHostWindowsFiles(env)){failed(env,__LINE__);return false;}
    if(!AndroDosRegisterHostDesktop(env)){failed(env,__LINE__);return false;}
    if(!AndroDosRegisterHostLocation(env)){failed(env,__LINE__);return false;}
    if(!AndroDosRegisterHostBluetooth(env)){failed(env,__LINE__);return false;}
    if(!AndroDosRegisterHostNetwork(env)){failed(env,__LINE__);return false;}
    if(!AndroDosRegisterHostProxy(env)){failed(env,__LINE__);return false;}
    // Binder with other processes, through the engine's hub (framework_parcel.cpp).
    if(!AndroDosRegisterHostRemote(env)){failed(env,__LINE__);return false;}
    if(mode==4) {
        auto interactive=env->GetStaticMethodID(launcher,"setInteractive","(Z)V");ACTIVITY_CHECK(interactive);
        jvalue on[1]{};on[0].z=JNI_TRUE;env->CallStaticVoidMethodA(launcher,interactive,on);ACTIVITY_CHECK(!env->ExceptionCheck());
        wchar_t hidden[2]{};
        if(GetEnvironmentVariableW(L"ANDRODOS_START_HIDDEN",hidden,2)==1 && hidden[0]==L'1') {
            auto start=env->GetStaticMethodID(launcher,"setStartHidden","()V");ACTIVITY_CHECK(start);
            env->CallStaticVoidMethodA(launcher,start,nullptr);ACTIVITY_CHECK(!env->ExceptionCheck());
        }
    }
    if(mode==3) {
        auto restore=env->GetStaticMethodID(launcher,"setRestoreCheck","(Z)V");ACTIVITY_CHECK(restore);
        jvalue on[1]{};on[0].z=JNI_TRUE;env->CallStaticVoidMethodA(launcher,restore,on);ACTIVITY_CHECK(!env->ExceptionCheck());
    }
    auto prepare=env->GetStaticMethodID(launcher,"prepare","(Ljava/lang/String;Ljava/lang/String;Z)V");ACTIVITY_CHECK(prepare);
    auto finished=env->GetStaticMethodID(launcher,"finished","()Z");ACTIVITY_CHECK(finished);
    // ANDROID_DATA (../first) is the engine's per-app writable directory, the
    // app's /data. The product run names the app's APK and data directory with
    // guest paths under /data (ACTIVITY-HOST.md "Guest paths"): the engine
    // stages the APK at ANDROID_DATA/app/<id>/base.apk and keeps the data in
    // ANDROID_DATA/user/0/<id>, so no path the app sees names the host. The
    // probes keep their data in ANDROID_DATA/app, named /data/app (a guest
    // name: relative names resolve from "/", never to the host's parent).
    std::string apk_path=apk,data_path="/data/app";
    {
        char id[64]{};const DWORD length=GetEnvironmentVariableA("ANDRODOS_APP_ID",id,sizeof(id));
        bool valid=mode==4 && length>0 && length<=50 && id[0]!='.' && id[length-1]!='.' && !std::strstr(id,"..");
        for(DWORD i=0;valid && i<length;++i){const char c=id[i];valid=(c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='.' || c=='_';}
        if(valid){apk_path=std::string("/data/app/")+id+"/base.apk";data_path=std::string("/data/user/0/")+id;}
    }
    jvalue prepare_args[3]{};prepare_args[0].l=env->NewStringUTF(apk_path.c_str());prepare_args[1].l=env->NewStringUTF(data_path.c_str());
    prepare_args[2].z=present_windows?JNI_TRUE:JNI_FALSE;
    ACTIVITY_CHECK(prepare_args[0].l && prepare_args[1].l);
    env->CallStaticVoidMethodA(launcher,prepare,prepare_args);ACTIVITY_CHECK(!env->ExceptionCheck());
    stage("Original-PackageParser-and-host-services-ready");
    auto thread_class=env->FindClass("android/app/ActivityThread");ACTIVITY_CHECK(thread_class);
    auto constructor=env->GetMethodID(thread_class,"<init>","()V");ACTIVITY_CHECK(constructor);
    auto thread=env->NewObjectA(thread_class,constructor,nullptr);ACTIVITY_CHECK(thread && !env->ExceptionCheck());
    stage("Original-ActivityThread-constructed");
    auto attach=env->GetMethodID(thread_class,"attach","(ZJ)V");ACTIVITY_CHECK(attach);
    jvalue attach_args[2]{};attach_args[0].z=JNI_FALSE;attach_args[1].j=1;
    env->CallVoidMethodA(thread,attach,attach_args);ACTIVITY_CHECK(!env->ExceptionCheck());
    // As the original ActivityThread.main after attach: the main thread's handler,
    // which the Framework posts to from other threads (SharedPreferences listeners).
    {
        auto main_handler=env->GetStaticFieldID(thread_class,"sMainThreadHandler","Landroid/os/Handler;");ACTIVITY_CHECK(main_handler);
        auto get_handler=env->GetMethodID(thread_class,"getHandler","()Landroid/os/Handler;");ACTIVITY_CHECK(get_handler);
        auto handler=env->CallObjectMethodA(thread,get_handler,nullptr);ACTIVITY_CHECK(handler && !env->ExceptionCheck());
        if(!env->GetStaticObjectField(thread_class,main_handler))env->SetStaticObjectField(thread_class,main_handler,handler);
        ACTIVITY_CHECK(!env->ExceptionCheck());env->DeleteLocalRef(handler);
    }
    stage("Original-ActivityThread-attached");
    auto looper_class=env->FindClass("android/os/Looper");ACTIVITY_CHECK(looper_class);
    auto main_looper=env->GetStaticMethodID(looper_class,"getMainLooper","()Landroid/os/Looper;");ACTIVITY_CHECK(main_looper);
    auto looper=env->CallStaticObjectMethodA(looper_class,main_looper,nullptr);ACTIVITY_CHECK(looper && !env->ExceptionCheck());
    auto loop_once=env->GetStaticMethodID(looper_class,"loopOnce","(Landroid/os/Looper;JI)Z");ACTIVITY_CHECK(loop_once);
    // As the original Looper.loop: the identity token from clearCallingIdentity
    // (checked after every dispatch) and no slow-log threshold override (-1).
    auto binder_class=env->FindClass("android/os/Binder");ACTIVITY_CHECK(binder_class);
    auto clear_identity=env->GetStaticMethodID(binder_class,"clearCallingIdentity","()J");ACTIVITY_CHECK(clear_identity);
    const jlong identity=env->CallStaticLongMethodA(binder_class,clear_identity,nullptr);ACTIVITY_CHECK(!env->ExceptionCheck());
    // The host posts a timeout message (modes 1-3), so the loop always ends;
    // in the product run it ends when the user closes the window.
    for(unsigned messages=0;;++messages) {
        const bool done=env->CallStaticBooleanMethodA(launcher,finished,nullptr);ACTIVITY_CHECK(!env->ExceptionCheck());
        if(done){std::fprintf(stderr,"ANDRODOS_ACTIVITY_MESSAGES=%u\n",messages);break;}
        jvalue loop_args[3]{};loop_args[0].l=looper;loop_args[1].j=identity;loop_args[2].i=-1;
        const bool more=env->CallStaticBooleanMethodA(looper_class,loop_once,loop_args);
        if(mode==4 && env->ExceptionCheck()) {
            // After the user closed the app's window its own fault is no crash to them (HostTask.endAfterFailure);
            // the log has it all the same.
            auto error=env->ExceptionOccurred();env->ExceptionClear();
            auto end=env->GetStaticMethodID(launcher,"endAfterFailure","()Z");
            const bool closed=end && env->CallStaticBooleanMethodA(launcher,end,nullptr) && !env->ExceptionCheck();
            if(env->ExceptionCheck())env->ExceptionClear();
            env->Throw(error);env->DeleteLocalRef(error);
            if(closed) {
                std::fprintf(stderr,"ANDRODOS_CLOSE_EXCEPTION=1\nFATAL EXCEPTION: main\n");std::fflush(stderr);
                env->ExceptionDescribe();env->ExceptionClear();
                std::fprintf(stderr,"ANDRODOS_ACTIVITY_MESSAGES=%u\n",messages);break;
            }
        }
        ACTIVITY_CHECK(!env->ExceptionCheck() && more);
    }
    stage("Main-Looper-finished");
    report(env,launcher);
    if(mode==4) {
        auto closed_method=env->GetStaticMethodID(launcher,"ranAndClosed","()Z");ACTIVITY_CHECK(closed_method);
        *lifecycle=env->CallStaticBooleanMethodA(launcher,closed_method,nullptr);ACTIVITY_CHECK(!env->ExceptionCheck());
        if(*lifecycle)stage("App-ran-and-closed");
    } else {
    // A1 acceptance: exact original lifecycle, one Application, and the
    // activity context (package, APK, the he-IL string of the signed resource
    // fixture, files directory).
    auto verified_method=env->GetStaticMethodID(launcher,"lifecycleVerified","(Ljava/lang/String;)Z");ACTIVITY_CHECK(verified_method);
    jvalue greeting[1]{};greeting[0].l=env->NewStringUTF("\xd7\x9e\xd7\xa9\xd7\x90\xd7\x91 AndroDos 42");ACTIVITY_CHECK(greeting[0].l);
    const bool verified=env->CallStaticBooleanMethodA(launcher,verified_method,greeting);ACTIVITY_CHECK(!env->ExceptionCheck());
    if(verified){stage("Original-lifecycle-and-context-checked");*lifecycle=true;}
    if(present_windows) {
        // A2: the window's first frame, drawn by the original ViewRootImpl in
        // software and posted through BLASTBufferQueue, reached its layer.
        auto frame_method=env->GetStaticMethodID(launcher,"windowFrameVerified","()Z");ACTIVITY_CHECK(frame_method);
        const bool drawn=env->CallStaticBooleanMethodA(launcher,frame_method,nullptr);ACTIVITY_CHECK(!env->ExceptionCheck());
        if(drawn)stage("Original-window-first-frame-drawn");
        // A2 input: a click through the Win32 window ran the original
        // OnClickListener and the window showed the redrawn counter.
        auto click_method=env->GetStaticMethodID(launcher,"windowClickVerified","()Z");ACTIVITY_CHECK(click_method);
        const bool clicked=env->CallStaticBooleanMethodA(launcher,click_method,nullptr);ACTIVITY_CHECK(!env->ExceptionCheck());
        if(clicked)stage("Original-window-click-handled");
        // A2 text: Hebrew typed in the window reached the EditText through the
        // input method, and the redrawn frame shows it.
        auto text_method=env->GetStaticMethodID(launcher,"windowTextVerified","()Z");ACTIVITY_CHECK(text_method);
        const bool typed=env->CallStaticBooleanMethodA(launcher,text_method,nullptr);ACTIVITY_CHECK(!env->ExceptionCheck());
        if(typed)stage("Original-window-Hebrew-text-typed");
        // A2 keys: Backspace pressed in the window reached the EditText as key
        // events through its original key listener and the virtual keyboard map.
        auto keys_method=env->GetStaticMethodID(launcher,"windowKeysVerified","()Z");ACTIVITY_CHECK(keys_method);
        const bool keyed=env->CallStaticBooleanMethodA(launcher,keys_method,nullptr);ACTIVITY_CHECK(!env->ExceptionCheck());
        if(keyed)stage("Original-window-keys-handled");
        // A2 pointer: hover over the button, the wheel scrolling the view, and
        // the desktop's close finishing the activity.
        auto resize_method=env->GetStaticMethodID(launcher,"windowResizeVerified","()Z");ACTIVITY_CHECK(resize_method);
        if(env->CallStaticBooleanMethodA(launcher,resize_method,nullptr))stage("Original-window-resized");
        ACTIVITY_CHECK(!env->ExceptionCheck());
        auto pointer_method=env->GetStaticMethodID(launcher,"windowPointerVerified","()Z");ACTIVITY_CHECK(pointer_method);
        if(env->CallStaticBooleanMethodA(launcher,pointer_method,nullptr))stage("Original-window-hover-and-wheel");
        ACTIVITY_CHECK(!env->ExceptionCheck());
        auto close_method=env->GetStaticMethodID(launcher,"windowCloseVerified","()Z");ACTIVITY_CHECK(close_method);
        const bool closed=env->CallStaticBooleanMethodA(launcher,close_method,nullptr);ACTIVITY_CHECK(!env->ExceptionCheck());
        if(closed)stage("Original-window-closed");
        // The app's UI is verified only when every window check passed with the lifecycle.
        const bool resized=env->CallStaticBooleanMethodA(launcher,resize_method,nullptr);ACTIVITY_CHECK(!env->ExceptionCheck());
        const bool pointer=env->CallStaticBooleanMethodA(launcher,pointer_method,nullptr);ACTIVITY_CHECK(!env->ExceptionCheck());
        *ui=verified && drawn && clicked && typed && keyed && resized && pointer && closed;
        if(*ui)stage("Original-window-UI-verified");
    }
    }
    if(mode==3) {
        // A3: the app restarted over its saved data shows the saved state.
        auto restored_method=env->GetStaticMethodID(launcher,"restoreVerified","()Z");ACTIVITY_CHECK(restored_method);
        const bool restored=env->CallStaticBooleanMethodA(launcher,restored_method,nullptr);ACTIVITY_CHECK(!env->ExceptionCheck());
        if(restored)stage("Original-app-state-restored");
    }
    // Quit the Framework's other Looper threads so DestroyJavaVM does not wait
    // for them; any non-daemon thread left is reported.
    auto shutdown=env->GetStaticMethodID(launcher,"shutdownThreads","()Ljava/util/List;");ACTIVITY_CHECK(shutdown);
    auto left=env->CallStaticObjectMethodA(launcher,shutdown,nullptr);ACTIVITY_CHECK(!env->ExceptionCheck() && left);
    auto list_type=env->FindClass("java/util/List");ACTIVITY_CHECK(list_type);
    auto size=env->GetMethodID(list_type,"size","()I");auto to_string=env->GetMethodID(list_type,"toString","()Ljava/lang/String;");ACTIVITY_CHECK(size && to_string);
    const jint remaining=env->CallIntMethodA(left,size,nullptr);ACTIVITY_CHECK(!env->ExceptionCheck());
    print_string(env,"ANDRODOS_ACTIVITY_THREADS_LEFT",env->CallObjectMethodA(left,to_string,nullptr));
    if(remaining==0)stage("Framework-threads-quit");
    return true;
#undef ACTIVITY_CHECK
}
