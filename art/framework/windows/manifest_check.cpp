// Component acceptance of the original binary-XML parser on a signed APK.
// This inspects real manifest bytes; it does not attach or launch an Activity.
#include <jni.h>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace {
bool equals(JNIEnv* env,jstring value,const char* expected) {
    if(!value)return false;
    const char* text=env->GetStringUTFChars(value,nullptr);if(!text)return false;
    const bool same=std::strcmp(text,expected)==0;env->ReleaseStringUTFChars(value,text);
    return same;
}
}
bool AndroDosCheckManifest(JNIEnv* env,jobject assets,jint* application_theme) {
#define CHECK_XML(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_MANIFEST_FAILURE_LINE=%d\n",__LINE__);return false;}}while(false)
    auto type=env->GetObjectClass(assets);CHECK_XML(type);
    auto open=env->GetMethodID(type,"openXml","(Ljava/lang/String;)Landroid/content/res/XmlResourceParser;");CHECK_XML(open);
    auto missing=env->NewStringUTF("androdos-required-missing-manifest.xml");CHECK_XML(missing);
    jvalue missing_path[1]{};missing_path[0].l=missing;
    auto absent=env->CallObjectMethodA(assets,open,missing_path);CHECK_XML(!absent && env->ExceptionCheck());
    auto error=env->ExceptionOccurred();env->ExceptionClear();
    auto io=env->FindClass("java/io/IOException");CHECK_XML(io && !env->ExceptionCheck() && env->IsInstanceOf(error,io));
    env->DeleteLocalRef(error);env->DeleteLocalRef(io);env->DeleteLocalRef(missing);
    auto name=env->NewStringUTF("AndroidManifest.xml");CHECK_XML(name);
    jvalue path[1]{};path[0].l=name;
    auto parser=env->CallObjectMethodA(assets,open,path);CHECK_XML(parser && !env->ExceptionCheck());
    auto parser_type=env->GetObjectClass(parser);CHECK_XML(parser_type);
    auto next=env->GetMethodID(parser_type,"next","()I");CHECK_XML(next);
    auto get_name=env->GetMethodID(parser_type,"getName","()Ljava/lang/String;");CHECK_XML(get_name);
    auto attribute=env->GetMethodID(parser_type,"getAttributeValue","(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");CHECK_XML(attribute);
    auto resource_attribute=env->GetMethodID(parser_type,"getAttributeResourceValue","(Ljava/lang/String;Ljava/lang/String;I)I");CHECK_XML(resource_attribute);
    auto close=env->GetMethodID(parser_type,"close","()V");CHECK_XML(close);
    auto android_namespace=env->NewStringUTF("http://schemas.android.com/apk/res/android");CHECK_XML(android_namespace);
    bool package=false,activity=false,main=false,launcher=false,ended=false;*application_theme=0;
    unsigned starts=0,ends=0;
    for(unsigned i=0;i<64;++i) {
        const auto event=env->CallIntMethodA(parser,next,nullptr);CHECK_XML(!env->ExceptionCheck());
        if(event==1){ended=true;break;}
        if(event==3){++ends;continue;}
        if(event!=2)continue;
        ++starts;auto tag=static_cast<jstring>(env->CallObjectMethodA(parser,get_name,nullptr));CHECK_XML(tag && !env->ExceptionCheck());
        const bool manifest=equals(env,tag,"manifest"),is_activity=equals(env,tag,"activity"),action=equals(env,tag,"action"),category=equals(env,tag,"category");
        if(equals(env,tag,"application")) {
            auto key=env->NewStringUTF("theme");CHECK_XML(key);jvalue args[3]{};args[0].l=android_namespace;args[1].l=key;
            *application_theme=env->CallIntMethodA(parser,resource_attribute,args);CHECK_XML(!env->ExceptionCheck() && (*application_theme>>24)==1);
            env->DeleteLocalRef(key);
        }
        if(manifest || is_activity || action || category) {
            auto key=env->NewStringUTF(manifest ? "package" : "name");CHECK_XML(key);
            jvalue args[2]{};args[0].l=manifest ? nullptr : android_namespace;args[1].l=key;
            auto value=static_cast<jstring>(env->CallObjectMethodA(parser,attribute,args));CHECK_XML(value && !env->ExceptionCheck());
            if(manifest)package=equals(env,value,"com.androdos.resourcefixture");
            if(is_activity)activity=equals(env,value,".ResourceActivity");
            if(action)main=equals(env,value,"android.intent.action.MAIN");
            if(category)launcher=equals(env,value,"android.intent.category.LAUNCHER");
            env->DeleteLocalRef(value);env->DeleteLocalRef(key);
        }
        env->DeleteLocalRef(tag);
    }
    CHECK_XML(ended && starts==ends && starts>=6 && package && activity && main && launcher && *application_theme && !env->ExceptionCheck());
    env->CallVoidMethodA(parser,close,nullptr);CHECK_XML(!env->ExceptionCheck());
    for(auto ref:{static_cast<jobject>(type),static_cast<jobject>(name),parser,static_cast<jobject>(parser_type),static_cast<jobject>(android_namespace)})env->DeleteLocalRef(ref);
    std::fputs("ANDRODOS_FRAMEWORK_RESOURCE=original-binary-XML-launcher-manifest\n",stderr);std::fflush(stderr);
    return true;
#undef CHECK_XML
}
