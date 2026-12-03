// Original managed Resources/configuration/theme acceptance, not UI rendering.
#include <jni.h>
#include <cstdio>
#include <initializer_list>
namespace {
template<size_t N>bool text_is(JNIEnv* env,jobject value,const char16_t (&expected)[N]) {
    if(!value)return false;
    auto type=env->FindClass("java/lang/String");if(!type)return false;
    const bool string=env->IsInstanceOf(value,type);env->DeleteLocalRef(type);if(!string)return false;
    auto text=static_cast<jstring>(value);if(env->GetStringLength(text)!=N-1)return false;
    jchar actual[N-1]{};env->GetStringRegion(text,0,N-1,actual);if(env->ExceptionCheck())return false;
    for(size_t i=0;i<N-1;++i)if(actual[i]!=expected[i])return false;
    return true;
}
}
bool AndroDosCheckResources(JNIEnv* env,jobject assets,jint greeting,jint counter,jint theme_id,jint background) {
#define CHECK_RESOURCES(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_RESOURCES_API_FAILURE_LINE=%d\n",__LINE__);return false;}}while(false)
    const char* names[]={"android/content/res/Resources","android/util/DisplayMetrics","android/content/res/Configuration","java/util/Locale","java/lang/Integer","java/lang/Object","android/util/TypedValue"};
    jclass classes[7]{};for(size_t i=0;i<7;++i){classes[i]=env->FindClass(names[i]);CHECK_RESOURCES(classes[i] && !env->ExceptionCheck());}
    auto make=[&](size_t i){auto constructor=env->GetMethodID(classes[i],"<init>","()V");return constructor?env->NewObjectA(classes[i],constructor,nullptr):nullptr;};
    auto metrics=make(1);auto config=make(2);CHECK_RESOURCES(metrics && config && !env->ExceptionCheck());
    for(size_t i:{size_t(1),size_t(2)}){auto defaults=env->GetMethodID(classes[i],"setToDefaults","()V");CHECK_RESOURCES(defaults);env->CallVoidMethodA(i==1?metrics:config,defaults,nullptr);CHECK_RESOURCES(!env->ExceptionCheck());}
    auto for_language=env->GetStaticMethodID(classes[3],"forLanguageTag","(Ljava/lang/String;)Ljava/util/Locale;");
    auto set_locale=env->GetMethodID(classes[2],"setLocale","(Ljava/util/Locale;)V");CHECK_RESOURCES(for_language && set_locale);
    auto language=env->NewStringUTF("en-US");CHECK_RESOURCES(language);jvalue arg[1]{};arg[0].l=language;
    auto locale=env->CallStaticObjectMethodA(classes[3],for_language,arg);CHECK_RESOURCES(locale && !env->ExceptionCheck());
    arg[0].l=locale;env->CallVoidMethodA(config,set_locale,arg);CHECK_RESOURCES(!env->ExceptionCheck());
    auto constructor=env->GetMethodID(classes[0],"<init>","(Landroid/content/res/AssetManager;Landroid/util/DisplayMetrics;Landroid/content/res/Configuration;)V");CHECK_RESOURCES(constructor);
    jvalue inputs[3]{};inputs[0].l=assets;inputs[1].l=metrics;inputs[2].l=config;
    auto resources=env->NewObjectA(classes[0],constructor,inputs);CHECK_RESOURCES(resources && !env->ExceptionCheck());
    auto get=env->GetMethodID(classes[0],"getString","(I)Ljava/lang/String;");CHECK_RESOURCES(get);
    jvalue id[1]{};id[0].i=greeting;auto english=env->CallObjectMethodA(resources,get,id);CHECK_RESOURCES(!env->ExceptionCheck() && text_is(env,english,u"AndroDos resource 42"));
    auto update=env->GetMethodID(classes[0],"updateConfiguration","(Landroid/content/res/Configuration;Landroid/util/DisplayMetrics;)V");CHECK_RESOURCES(update);
    auto hebrew_tag=env->NewStringUTF("he-IL");CHECK_RESOURCES(hebrew_tag);arg[0].l=hebrew_tag;
    auto hebrew_locale=env->CallStaticObjectMethodA(classes[3],for_language,arg);CHECK_RESOURCES(hebrew_locale && !env->ExceptionCheck());
    arg[0].l=hebrew_locale;env->CallVoidMethodA(config,set_locale,arg);CHECK_RESOURCES(!env->ExceptionCheck());
    auto layout_direction=env->GetMethodID(classes[2],"getLayoutDirection","()I");CHECK_RESOURCES(layout_direction);
    CHECK_RESOURCES(env->CallIntMethodA(config,layout_direction,nullptr)==1 && !env->ExceptionCheck());
    jvalue change[2]{};change[0].l=config;change[1].l=metrics;env->CallVoidMethodA(resources,update,change);CHECK_RESOURCES(!env->ExceptionCheck());
    auto hebrew=env->CallObjectMethodA(resources,get,id);CHECK_RESOURCES(!env->ExceptionCheck() && text_is(env,hebrew,u"משאב AndroDos 42"));
    auto integer=env->GetStaticMethodID(classes[4],"valueOf","(I)Ljava/lang/Integer;");CHECK_RESOURCES(integer);
    arg[0].i=3;auto number=env->CallStaticObjectMethodA(classes[4],integer,arg);CHECK_RESOURCES(number && !env->ExceptionCheck());
    auto format_args=env->NewObjectArray(1,classes[5],number);CHECK_RESOURCES(format_args);
    auto format=env->GetMethodID(classes[0],"getString","(I[Ljava/lang/Object;)Ljava/lang/String;");CHECK_RESOURCES(format);
    jvalue formatting[2]{};formatting[0].i=counter;formatting[1].l=format_args;
    auto formatted=env->CallObjectMethodA(resources,format,formatting);CHECK_RESOURCES(!env->ExceptionCheck() && text_is(env,formatted,u"מונה 3"));
    auto new_theme=env->GetMethodID(classes[0],"newTheme","()Landroid/content/res/Resources$Theme;");CHECK_RESOURCES(new_theme);
    auto theme=env->CallObjectMethodA(resources,new_theme,nullptr);CHECK_RESOURCES(theme && !env->ExceptionCheck());
    auto theme_type=env->GetObjectClass(theme);CHECK_RESOURCES(theme_type);
    auto apply=env->GetMethodID(theme_type,"applyStyle","(IZ)V");auto resolve=env->GetMethodID(theme_type,"resolveAttribute","(ILandroid/util/TypedValue;Z)Z");CHECK_RESOURCES(apply && resolve);
    jvalue style[2]{};style[0].i=theme_id;style[1].z=JNI_TRUE;env->CallVoidMethodA(theme,apply,style);CHECK_RESOURCES(!env->ExceptionCheck());
    auto value=make(6);CHECK_RESOURCES(value && !env->ExceptionCheck());
    jvalue attribute[3]{};attribute[0].i=background;attribute[1].l=value;attribute[2].z=JNI_TRUE;
    CHECK_RESOURCES(env->CallBooleanMethodA(theme,resolve,attribute) && !env->ExceptionCheck());
    auto type_field=env->GetFieldID(classes[6],"type","I");CHECK_RESOURCES(type_field);
    const auto type=env->GetIntField(value,type_field);CHECK_RESOURCES(!env->ExceptionCheck() && type>=28 && type<=31);
    for(auto type:classes)env->DeleteLocalRef(type);
    const jobject refs[]={metrics,config,language,locale,resources,english,hebrew_tag,hebrew_locale,hebrew,number,format_args,formatted,theme,theme_type,value};
    for(auto ref:refs)env->DeleteLocalRef(ref);
    std::fputs("ANDRODOS_FRAMEWORK_RESOURCE=Resources-English-Hebrew-format-and-theme\n",stderr);std::fflush(stderr);return true;
#undef CHECK_RESOURCES
}
