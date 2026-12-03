// Component acceptance through the original managed Framework and resource JNI.
// No Activity lifecycle, View drawing, input or ordinary APK support is claimed.
#include <windows.h>
#include <jni.h>
#include <cstdio>
bool AndroDosResourceIsContained();

extern "C" __declspec(dllexport) int AndroDosCheckFrameworkResources(
        JNIEnv* env,const char* framework,const char* apk) {
    if(!env || !framework || !apk || !AndroDosResourceIsContained())return 64;
#define CHECK_RESOURCE(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_RESOURCE_FAILURE_LINE=%d\n",__LINE__);if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}std::fflush(stderr);return 1;}}while(false)
    auto assets=env->FindClass("android/content/res/ApkAssets");CHECK_RESOURCE(assets && !env->ExceptionCheck());
    auto load=env->GetStaticMethodID(assets,"loadFromPath","(Ljava/lang/String;I)Landroid/content/res/ApkAssets;");CHECK_RESOURCE(load && !env->ExceptionCheck());
    auto missing=env->NewStringUTF("./androdos-required-missing-resource.apk");CHECK_RESOURCE(missing);
    jvalue args[2]{};args[0].l=missing;
    auto absent=env->CallStaticObjectMethodA(assets,load,args);CHECK_RESOURCE(!absent && env->ExceptionCheck());
    auto error=env->ExceptionOccurred();env->ExceptionClear();auto io=env->FindClass("java/io/IOException");CHECK_RESOURCE(io && !env->ExceptionCheck() && env->IsInstanceOf(error,io));
    env->DeleteLocalRef(io);env->DeleteLocalRef(error);env->DeleteLocalRef(missing);
    auto framework_path=env->NewStringUTF(framework);CHECK_RESOURCE(framework_path);
    args[0].l=framework_path;args[1].i=1; // Original PROPERTY_SYSTEM.
    auto system_assets=env->CallStaticObjectMethodA(assets,load,args);CHECK_RESOURCE(system_assets && !env->ExceptionCheck());
    auto apk_path=env->NewStringUTF(apk);CHECK_RESOURCE(apk_path);args[0].l=apk_path;args[1].i=0;
    auto apk_assets=env->CallStaticObjectMethodA(assets,load,args);CHECK_RESOURCE(apk_assets && !env->ExceptionCheck());
    auto manager_type=env->FindClass("android/content/res/AssetManager");CHECK_RESOURCE(manager_type && !env->ExceptionCheck());
    auto constructor=env->GetMethodID(manager_type,"<init>","(Z)V");CHECK_RESOURCE(constructor && !env->ExceptionCheck());
    jvalue system[1]{};system[0].z=JNI_TRUE;
    auto manager=env->NewObjectA(manager_type,constructor,system);CHECK_RESOURCE(manager && !env->ExceptionCheck());
    auto array=env->NewObjectArray(2,assets,nullptr);CHECK_RESOURCE(array && !env->ExceptionCheck());
    env->SetObjectArrayElement(array,0,system_assets);env->SetObjectArrayElement(array,1,apk_assets);CHECK_RESOURCE(!env->ExceptionCheck());
    auto set=env->GetMethodID(manager_type,"setApkAssets","([Landroid/content/res/ApkAssets;Z)V");CHECK_RESOURCE(set && !env->ExceptionCheck());
    jvalue values[2]{};values[0].l=array;values[1].z=JNI_TRUE;env->CallVoidMethodA(manager,set,values);CHECK_RESOURCE(!env->ExceptionCheck());
    auto identifier=env->GetMethodID(manager_type,"getResourceIdentifier","(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)I");CHECK_RESOURCE(identifier && !env->ExceptionCheck());
    jvalue names[3]{};names[0].l=env->NewStringUTF("ok");names[1].l=env->NewStringUTF("string");names[2].l=env->NewStringUTF("android");CHECK_RESOURCE(names[0].l && names[1].l && names[2].l && !env->ExceptionCheck());
    const auto id=env->CallIntMethodA(manager,identifier,names);CHECK_RESOURCE(!env->ExceptionCheck() && id==0x0104000a);
    auto missing_name=env->NewStringUTF("androdos_required_missing_resource");CHECK_RESOURCE(missing_name);auto original_name=names[0].l;names[0].l=missing_name;
    CHECK_RESOURCE(env->CallIntMethodA(manager,identifier,names)==0 && !env->ExceptionCheck());names[0].l=original_name;env->DeleteLocalRef(missing_name);
    auto text_method=env->GetMethodID(manager_type,"getResourceText","(I)Ljava/lang/CharSequence;");CHECK_RESOURCE(text_method && !env->ExceptionCheck());
    jvalue text_args[1]{};text_args[0].i=id;auto text=env->CallObjectMethodA(manager,text_method,text_args);CHECK_RESOURCE(text && !env->ExceptionCheck());
    auto string_type=env->FindClass("java/lang/String");CHECK_RESOURCE(string_type && !env->ExceptionCheck() && env->IsInstanceOf(text,string_type));
    auto string=static_cast<jstring>(text);CHECK_RESOURCE(env->GetStringLength(string)==2 && !env->ExceptionCheck());
    jchar result[2]{};env->GetStringRegion(string,0,2,result);CHECK_RESOURCE(!env->ExceptionCheck() && result[0]=='O' && result[1]=='K');
    auto close_manager=env->GetMethodID(manager_type,"close","()V");CHECK_RESOURCE(close_manager && !env->ExceptionCheck());
    auto close_assets=env->GetMethodID(assets,"close","()V");CHECK_RESOURCE(close_assets && !env->ExceptionCheck());
    env->CallVoidMethodA(manager,close_manager,nullptr);CHECK_RESOURCE(!env->ExceptionCheck());
    env->CallVoidMethodA(system_assets,close_assets,nullptr);CHECK_RESOURCE(!env->ExceptionCheck());
    env->CallVoidMethodA(apk_assets,close_assets,nullptr);CHECK_RESOURCE(!env->ExceptionCheck());
    for(auto value:names)env->DeleteLocalRef(value.l);
    const jobject refs[]={assets,framework_path,apk_path,system_assets,apk_assets,manager_type,manager,array,text,string_type};
    for(auto value:refs)env->DeleteLocalRef(value);
    std::fputs("ANDRODOS_FRAMEWORK_RESOURCE=original-APK-and-framework-string-OK\n",stderr);std::fflush(stderr);
    return 0;
#undef CHECK_RESOURCE
}
