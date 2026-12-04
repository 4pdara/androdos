// Original platform font-map initialization, then signed Java text drawing.
#include <jni.h>
#include <cstdio>
#include <vector>
#include "guest_system_mount.hpp"
#include "include/core/SkBitmap.h"
#include "include/core/SkData.h"
#include "include/codec/SkCodec.h"
int register_android_graphics_Typeface(JNIEnv*);
namespace android {
int register_android_graphics_fonts_Font(JNIEnv*);
int register_android_graphics_fonts_FontFamily(JNIEnv*);
void init_FontUtils(JNIEnv*);
}
bool AndroDosRegisterFonts(JNIEnv* env) {
    android::init_FontUtils(env);if(env->ExceptionCheck())return false;
    return android::register_android_graphics_fonts_Font(env)==JNI_OK && !env->ExceptionCheck()
        && android::register_android_graphics_fonts_FontFamily(env)==JNI_OK && !env->ExceptionCheck()
        && register_android_graphics_Typeface(env)==JNI_OK && !env->ExceptionCheck();
}
bool AndroDosCheckFonts(JNIEnv* env,jobject assets) {
#define CHECK_FONT(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_FONT_FAILURE_LINE=%d\n",__LINE__);std::fflush(stderr);return false;}}while(false)
    auto probe=env->FindClass("com/androdos/resourcefixture/FontProbe");CHECK_FONT(probe && !env->ExceptionCheck());
    auto typeface=env->FindClass("android/graphics/Typeface");CHECK_FONT(typeface);
#if defined(ANDRODOS_SYSTEM_FONTS)
    // Test real Windows ACL enforcement, independently of libcore's currently
    // read-only descriptor profile. Run on the contained token only.
    for(const auto* guest : {L"/system/etc/fonts.xml",L"/system/fonts/Roboto.ttf",L"/system/fonts/new-font.ttf"}) {
        std::wstring path(guest);CHECK_FONT(adr_system_mount::translate(path)==ERROR_SUCCESS);
        HANDLE write=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,
            OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        const auto error=GetLastError();
        if(write!=INVALID_HANDLE_VALUE){CloseHandle(write);CHECK_FONT(false);}
        CHECK_FONT(error==ERROR_ACCESS_DENIED);
    }
    std::fputs("ANDRODOS_FRAMEWORK_SYSTEM=readonly-files-and-font-open-denied\n",stderr);std::fflush(stderr);
    auto files=env->GetStaticMethodID(probe,"systemFiles","()V");CHECK_FONT(files);
    env->CallStaticVoidMethodA(probe,files,nullptr);CHECK_FONT(!env->ExceptionCheck());
    auto load=env->GetStaticMethodID(typeface,"loadPreinstalledSystemFontMap","()V");CHECK_FONT(load);
    env->CallStaticVoidMethodA(typeface,load,nullptr);CHECK_FONT(!env->ExceptionCheck());
    auto get=env->GetStaticMethodID(typeface,"getSystemFontMap","()Ljava/util/Map;");CHECK_FONT(get);
    auto loaded=env->CallStaticObjectMethodA(typeface,get,nullptr);CHECK_FONT(loaded && !env->ExceptionCheck());
    auto map=env->FindClass("java/util/Map");CHECK_FONT(map);
    auto contains=env->GetMethodID(map,"containsKey","(Ljava/lang/Object;)Z");CHECK_FONT(contains);
    jvalue key[1]{};key[0].l=env->NewStringUTF("androdos-system-sans");CHECK_FONT(key[0].l);
    CHECK_FONT(env->CallBooleanMethodA(loaded,contains,key) && !env->ExceptionCheck());
    env->DeleteLocalRef(key[0].l);env->DeleteLocalRef(map);env->DeleteLocalRef(loaded);
#else
    auto prepare=env->GetStaticMethodID(probe,"systemFamilies","(Landroid/content/res/AssetManager;)Ljava/util/Map;");CHECK_FONT(prepare && !env->ExceptionCheck());
    jvalue prepare_args[1]{};prepare_args[0].l=assets;
    auto families=env->CallStaticObjectMethodA(probe,prepare,prepare_args);CHECK_FONT(families && !env->ExceptionCheck());
    auto map_type=env->FindClass("java/util/HashMap");CHECK_FONT(map_type);
    auto constructor=env->GetMethodID(map_type,"<init>","()V");CHECK_FONT(constructor);
    auto font_map=env->NewObjectA(map_type,constructor,nullptr);CHECK_FONT(font_map && !env->ExceptionCheck());
    auto collections=env->FindClass("java/util/Collections");CHECK_FONT(collections);
    auto empty=env->GetStaticMethodID(collections,"emptyList","()Ljava/util/List;");CHECK_FONT(empty);
    auto aliases=env->CallStaticObjectMethodA(collections,empty,nullptr);CHECK_FONT(aliases && !env->ExceptionCheck());
    auto initialize=env->GetStaticMethodID(typeface,"initSystemDefaultTypefaces","(Ljava/util/Map;Ljava/util/List;Ljava/util/Map;)V");CHECK_FONT(initialize && !env->ExceptionCheck());
    jvalue init_args[3]{};init_args[0].l=families;init_args[1].l=aliases;init_args[2].l=font_map;
    env->CallStaticVoidMethodA(typeface,initialize,init_args);CHECK_FONT(!env->ExceptionCheck());
    auto install=env->GetStaticMethodID(typeface,"setSystemFontMap","(Ljava/util/Map;)V");CHECK_FONT(install);
    jvalue install_args[1]{};install_args[0].l=font_map;env->CallStaticVoidMethodA(typeface,install,install_args);CHECK_FONT(!env->ExceptionCheck());
    const jobject maps[]={families,map_type,font_map,collections,aliases};for(auto value:maps)env->DeleteLocalRef(value);
#endif
    auto draw=env->GetStaticMethodID(probe,"draw","(II)[B");CHECK_FONT(draw);
    constexpr SkColor red=0xffa92c43,blue=0xff215aaf;jvalue colors[2]{};colors[0].i=static_cast<jint>(red);colors[1].i=static_cast<jint>(blue);
    auto png=static_cast<jbyteArray>(env->CallStaticObjectMethodA(probe,draw,colors));CHECK_FONT(png && !env->ExceptionCheck());
    auto size=env->GetArrayLength(png);CHECK_FONT(size>32 && size<65536);
    std::vector<jbyte> bytes(size);env->GetByteArrayRegion(png,0,size,bytes.data());CHECK_FONT(!env->ExceptionCheck());
    auto codec=SkCodec::MakeFromData(SkData::MakeWithCopy(bytes.data(),bytes.size()));CHECK_FONT(codec && codec->dimensions()==SkISize::Make(320,100));
    SkBitmap pixels;CHECK_FONT(pixels.tryAllocN32Pixels(320,100));CHECK_FONT(codec->getPixels(pixels.info(),pixels.getPixels(),pixels.rowBytes())==SkCodec::kSuccess);
    int red_pixels=0,blue_pixels=0;
    for(int y=0;y<100;++y)for(int x=0;x<320;++x) {
        auto color=pixels.getColor(x,y);
        if(color==red){CHECK_FONT(x>=8 && y>3 && y<40);++red_pixels;}
        else if(color==blue){CHECK_FONT(x>=8 && y>44 && y<85);++blue_pixels;}
        else CHECK_FONT(color==SK_ColorWHITE);
        if(x<4 || y<3 || y>95)CHECK_FONT(color==SK_ColorWHITE);
    }
    CHECK_FONT(red_pixels>100 && blue_pixels>60);
    const jobject references[]={probe,typeface,png};for(auto value:references)env->DeleteLocalRef(value);
    std::fputs("ANDRODOS_FRAMEWORK_GRAPHICS=signed-Java-font-builders-default-map-Latin-Hebrew-metrics-pixels-and-rejections\n",stderr);std::fflush(stderr);
#if defined(ANDRODOS_SYSTEM_FONTS)
    std::fputs("ANDRODOS_FRAMEWORK_GRAPHICS=original-SystemFonts-XML-files-maps-alias-and-Latin-Hebrew-pixels\n",stderr);std::fflush(stderr);
#endif
    return true;
#undef CHECK_FONT
}
