// Component acceptance through the original managed Framework and resource JNI.
// No Activity lifecycle, View drawing, input or ordinary APK support is claimed.
#include <windows.h>
#include <jni.h>
#include <cstdio>
bool AndroDosResourceIsContained();
bool AndroDosCheckManifest(JNIEnv*,jobject,jint*);
bool AndroDosCheckResources(JNIEnv*,jobject,jint,jint,jint,jint);
bool AndroDosCheckNativeResourceLookup(const char*,unsigned);
#if defined(ANDRODOS_CPU_GRAPHICS)
bool AndroDosCheckGeometry(JNIEnv*);
#if defined(ANDRODOS_JAVA_CANVAS)
bool AndroDosCheckCanvas(JNIEnv*);
#endif
#endif

#if defined(ANDRODOS_JAVA_FONTS)
bool AndroDosCheckFonts(JNIEnv*,jobject);
#endif
extern "C" __declspec(dllexport) int AndroDosCheckFrameworkResources(
        JNIEnv* env,const char* framework,const char* apk) {
    if(!env || !framework || !apk || !AndroDosResourceIsContained())return 64;
#define CHECK_RESOURCE(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_RESOURCE_FAILURE_LINE=%d\n",__LINE__);if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}std::fflush(stderr);return 1;}}while(false)
#if defined(ANDRODOS_CPU_GRAPHICS)
    CHECK_RESOURCE(AndroDosCheckGeometry(env));
#if defined(ANDRODOS_JAVA_CANVAS)
    CHECK_RESOURCE(AndroDosCheckCanvas(env));
#endif
#endif
    auto trace=env->FindClass("android/os/Trace");CHECK_RESOURCE(trace && !env->ExceptionCheck());
    auto trace_enabled=env->GetStaticMethodID(trace,"isTagEnabled","(J)Z");CHECK_RESOURCE(trace_enabled && !env->ExceptionCheck());
    jvalue trace_args[1]{};trace_args[0].j=0x7fffffffffffffffLL;
    CHECK_RESOURCE(env->CallStaticBooleanMethodA(trace,trace_enabled,trace_args)==JNI_FALSE && !env->ExceptionCheck());
    env->DeleteLocalRef(trace);
    auto assets=env->FindClass("android/content/res/ApkAssets");CHECK_RESOURCE(assets && !env->ExceptionCheck());
    auto load=env->GetStaticMethodID(assets,"loadFromPath","(Ljava/lang/String;I)Landroid/content/res/ApkAssets;");CHECK_RESOURCE(load && !env->ExceptionCheck());
    auto missing=env->NewStringUTF("./androdos-required-missing-resource.apk");CHECK_RESOURCE(missing);
    jvalue args[2]{};args[0].l=missing;
    auto absent=env->CallStaticObjectMethodA(assets,load,args);CHECK_RESOURCE(!absent && env->ExceptionCheck());
    auto error=env->ExceptionOccurred();env->ExceptionClear();auto io=env->FindClass("java/io/IOException");CHECK_RESOURCE(io && !env->ExceptionCheck() && env->IsInstanceOf(error,io));
    env->DeleteLocalRef(io);env->DeleteLocalRef(error);env->DeleteLocalRef(missing);
    auto framework_path=env->NewStringUTF(framework);CHECK_RESOURCE(framework_path);
    auto manager_type=env->FindClass("android/content/res/AssetManager");CHECK_RESOURCE(manager_type && !env->ExceptionCheck());
    auto initialize_system=env->GetStaticMethodID(manager_type,"createSystemAssetsInZygoteLocked","(ZLjava/lang/String;)V");CHECK_RESOURCE(initialize_system && !env->ExceptionCheck());
    jvalue initialize[2]{};initialize[0].z=JNI_FALSE;initialize[1].l=framework_path;
    env->CallStaticVoidMethodA(manager_type,initialize_system,initialize);CHECK_RESOURCE(!env->ExceptionCheck());
    auto apk_path=env->NewStringUTF(apk);CHECK_RESOURCE(apk_path);args[0].l=apk_path;args[1].i=0;
    auto apk_assets=env->CallStaticObjectMethodA(assets,load,args);CHECK_RESOURCE(apk_assets && !env->ExceptionCheck());
    jint application_theme=0;CHECK_RESOURCE(AndroDosCheckManifest(env,apk_assets,&application_theme) && !env->ExceptionCheck());
    auto constructor=env->GetMethodID(manager_type,"<init>","()V");CHECK_RESOURCE(constructor && !env->ExceptionCheck());
    auto manager=env->NewObjectA(manager_type,constructor,nullptr);CHECK_RESOURCE(manager && !env->ExceptionCheck());
    auto array=env->NewObjectArray(1,assets,nullptr);CHECK_RESOURCE(array && !env->ExceptionCheck());
    env->SetObjectArrayElement(array,0,apk_assets);CHECK_RESOURCE(!env->ExceptionCheck());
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
    auto fixture_type=env->FindClass("com/androdos/resourcefixture/ResourceActivity");CHECK_RESOURCE(fixture_type && !env->ExceptionCheck());
    auto resource_id=env->GetStaticMethodID(fixture_type,"greetingResourceId","()I");CHECK_RESOURCE(resource_id && !env->ExceptionCheck());
    const auto generated_id=env->CallStaticIntMethodA(fixture_type,resource_id,nullptr);CHECK_RESOURCE(!env->ExceptionCheck() && (generated_id>>24)==0x7f);
    CHECK_RESOURCE(AndroDosCheckNativeResourceLookup(apk,static_cast<unsigned>(generated_id)));
    auto app_name=env->NewStringUTF("greeting");auto app_package=env->NewStringUTF("com.androdos.resourcefixture");CHECK_RESOURCE(app_name && app_package && !env->ExceptionCheck());
    auto original_package=names[2].l;names[0].l=app_name;names[2].l=app_package;
    const auto looked_up=env->CallIntMethodA(manager,identifier,names);
    CHECK_RESOURCE(looked_up==generated_id && !env->ExceptionCheck());
    names[0].l=original_name;names[2].l=original_package;
    text_args[0].i=generated_id;auto app_text=env->CallObjectMethodA(manager,text_method,text_args);CHECK_RESOURCE(app_text && !env->ExceptionCheck() && env->IsInstanceOf(app_text,string_type));
    constexpr char expected[]="AndroDos resource 42";constexpr auto size=sizeof(expected)-1;
    auto app_string=static_cast<jstring>(app_text);CHECK_RESOURCE(env->GetStringLength(app_string)==size && !env->ExceptionCheck());
    jchar app_result[size]{};env->GetStringRegion(app_string,0,size,app_result);CHECK_RESOURCE(!env->ExceptionCheck());
    for(size_t i=0;i<size;++i)CHECK_RESOURCE(app_result[i]==expected[i]);
    env->DeleteLocalRef(fixture_type);env->DeleteLocalRef(app_name);env->DeleteLocalRef(app_package);env->DeleteLocalRef(app_text);
    std::fputs("ANDRODOS_FRAMEWORK_RESOURCE=APK-generated-ID-and-string-42\n",stderr);std::fflush(stderr);
    auto lookup=[&](const char* name,const char* kind,const char* package) {
        jvalue values[3]{};values[0].l=env->NewStringUTF(name);if(!values[0].l)return jint(0);
        values[1].l=env->NewStringUTF(kind);if(!values[1].l)return jint(0);
        values[2].l=env->NewStringUTF(package);if(!values[2].l)return jint(0);
        const auto result=env->CallIntMethodA(manager,identifier,values);
        for(auto value:values)env->DeleteLocalRef(value.l);return result;
    };
    const auto counter=lookup("counter","string","com.androdos.resourcefixture");CHECK_RESOURCE(counter && !env->ExceptionCheck());
    const auto background=lookup("colorBackground","attr","android");CHECK_RESOURCE(background && !env->ExceptionCheck());
    CHECK_RESOURCE(AndroDosCheckResources(env,manager,generated_id,counter,application_theme,background) && !env->ExceptionCheck());
#if defined(ANDRODOS_JAVA_FONTS)
    CHECK_RESOURCE(AndroDosCheckFonts(env,manager) && !env->ExceptionCheck());
#endif
    auto close_manager=env->GetMethodID(manager_type,"close","()V");CHECK_RESOURCE(close_manager && !env->ExceptionCheck());
    auto close_assets=env->GetMethodID(assets,"close","()V");CHECK_RESOURCE(close_assets && !env->ExceptionCheck());
    env->CallVoidMethodA(manager,close_manager,nullptr);CHECK_RESOURCE(!env->ExceptionCheck());
    env->CallVoidMethodA(apk_assets,close_assets,nullptr);CHECK_RESOURCE(!env->ExceptionCheck());
    for(auto value:names)env->DeleteLocalRef(value.l);
    const jobject refs[]={assets,framework_path,apk_path,apk_assets,manager_type,manager,array,text,string_type};
    for(auto value:refs)env->DeleteLocalRef(value);
    std::fputs("ANDRODOS_FRAMEWORK_RESOURCE=original-APK-and-framework-string-OK\n",stderr);std::fflush(stderr);
    return 0;
#undef CHECK_RESOURCE
}

// Product run (AndroDosArtVmRunApp): what the zygote prepares before any app,
// without the fixture checks - the system AssetManager over framework.jar and,
// with the system font profile, the original preinstalled font map.
extern "C" __declspec(dllexport) int AndroDosPrepareFrameworkResources(JNIEnv* env,const char* framework) {
    if(!env || !framework || !AndroDosResourceIsContained())return 64;
#define PREPARE_RESOURCE(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_RESOURCE_FAILURE_LINE=%d\n",__LINE__);if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}std::fflush(stderr);return 1;}}while(false)
    auto framework_path=env->NewStringUTF(framework);PREPARE_RESOURCE(framework_path);
    auto manager_type=env->FindClass("android/content/res/AssetManager");PREPARE_RESOURCE(manager_type && !env->ExceptionCheck());
    auto initialize_system=env->GetStaticMethodID(manager_type,"createSystemAssetsInZygoteLocked","(ZLjava/lang/String;)V");PREPARE_RESOURCE(initialize_system && !env->ExceptionCheck());
    jvalue initialize[2]{};initialize[0].z=JNI_FALSE;initialize[1].l=framework_path;
    env->CallStaticVoidMethodA(manager_type,initialize_system,initialize);PREPARE_RESOURCE(!env->ExceptionCheck());
    env->DeleteLocalRef(manager_type);env->DeleteLocalRef(framework_path);
#if defined(ANDRODOS_SYSTEM_FONTS)
    // As ZygoteInit.preload: the original SystemFonts parse /system/etc/fonts.xml.
    auto typeface=env->FindClass("android/graphics/Typeface");PREPARE_RESOURCE(typeface && !env->ExceptionCheck());
    auto load=env->GetStaticMethodID(typeface,"loadPreinstalledSystemFontMap","()V");PREPARE_RESOURCE(load && !env->ExceptionCheck());
    env->CallStaticVoidMethodA(typeface,load,nullptr);PREPARE_RESOURCE(!env->ExceptionCheck());
    env->DeleteLocalRef(typeface);
#endif
    std::fputs("ANDRODOS_FRAMEWORK_STAGE=System-assets-and-fonts-prepared\n",stderr);std::fflush(stderr);
    return 0;
#undef PREPARE_RESOURCE
}
