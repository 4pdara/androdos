#include "framework_abi.h"
#include <windows.h>
#include <jni.h>
#include <cstdio>
#include <string>
#include <vector>

// This is a component probe, not an Activity launcher or a UI success claim.
// It uses the actual Framework implementation class and the signed APK subclass.
extern "C" __declspec(dllexport) int AndroDosArtVmFrameworkProbe(
        const char* boot,const char* apk,AdrFrameworkProbeStats* stats) {
    if(!stats || stats->version!=ADR_FRAMEWORK_PROBE_VERSION || !boot || !apk)return 64;
    *stats={ADR_FRAMEWORK_PROBE_VERSION};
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
    auto activity=env->FindClass("android/app/Activity");REQUIRE_PROBE(!exception() && activity);stats->activity_class_resolved=1;
    std::fputs("ANDRODOS_FRAMEWORK_STAGE=Activity-class-resolved\n",stderr);std::fflush(stderr);
    auto probe=env->FindClass("com/androdos/artfixture/ProbeActivity");REQUIRE_PROBE(!exception() && probe);stats->apk_class_resolved=1;
    auto parent=env->GetSuperclass(probe);REQUIRE_PROBE(!exception() && parent && env->IsSameObject(parent,activity));
    auto constructor=env->GetMethodID(probe,"<init>","()V");REQUIRE_PROBE(!exception() && constructor);
    auto instance=env->NewObjectA(probe,constructor,nullptr);REQUIRE_PROBE(!exception() && instance);
    REQUIRE_PROBE(env->IsInstanceOf(instance,activity));stats->activity_constructed=1;
    std::fputs("ANDRODOS_FRAMEWORK_STAGE=APK-Activity-constructed\n",stderr);std::fflush(stderr);
    // Activity.attach, lifecycle and View/Canvas/window integration must precede
    // any ordinary APK/UI claim. This probe deliberately leaves those flags false.
    env->DeleteLocalRef(instance);env->DeleteLocalRef(parent);env->DeleteLocalRef(probe);env->DeleteLocalRef(activity);
    REQUIRE_PROBE(vm->DestroyJavaVM()==JNI_OK);stats->vm_destroyed=1;
    JavaVM* found=nullptr;jsize count=-1;REQUIRE_PROBE(JNI_GetCreatedJavaVMs(&found,1,&count)==JNI_OK && count==0);
    return 0;
#undef REQUIRE_PROBE
}
