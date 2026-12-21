// Original platform font-map initialization, then signed Java text drawing.
#include <jni.h>
#include <cstdio>
#include <algorithm>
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
    {
        // U+FF0B through the system fonts' fallback (the Noto Sans CJK subset
        // of fonts.xml): a plus sign, not the empty box (tofu) of a missing
        // glyph. Its ink is a cross: bars through the middle of its bounds
        // and four empty corners, where a box has ink.
        auto probe_class=env->FindClass("com/androdos/resourcefixture/FontProbe");CHECK_FONT(probe_class);
        auto fullwidth=env->GetStaticMethodID(probe_class,"drawFullwidth","(I)[B");CHECK_FONT(fullwidth);
        constexpr SkColor green=0xff1b7a3e;jvalue color[1]{};color[0].i=static_cast<jint>(green);
        auto plus=static_cast<jbyteArray>(env->CallStaticObjectMethodA(probe_class,fullwidth,color));CHECK_FONT(plus && !env->ExceptionCheck());
        auto plus_size=env->GetArrayLength(plus);CHECK_FONT(plus_size>32 && plus_size<65536);
        std::vector<jbyte> plus_bytes(plus_size);env->GetByteArrayRegion(plus,0,plus_size,plus_bytes.data());CHECK_FONT(!env->ExceptionCheck());
        auto plus_codec=SkCodec::MakeFromData(SkData::MakeWithCopy(plus_bytes.data(),plus_bytes.size()));CHECK_FONT(plus_codec && plus_codec->dimensions()==SkISize::Make(96,96));
        SkBitmap glyph;CHECK_FONT(glyph.tryAllocN32Pixels(96,96));CHECK_FONT(plus_codec->getPixels(glyph.info(),glyph.getPixels(),glyph.rowBytes())==SkCodec::kSuccess);
        int left=96,top=96,right=-1,bottom=-1,ink=0;
        for(int y=0;y<96;++y)for(int x=0;x<96;++x) {
            auto c=glyph.getColor(x,y);
            if(c==green){++ink;left=std::min(left,x);right=std::max(right,x);top=std::min(top,y);bottom=std::max(bottom,y);}
            else CHECK_FONT(c==SK_ColorWHITE);
        }
        const int width=right-left+1,height=bottom-top+1;
        CHECK_FONT(ink>40 && width>=16 && height>=16 && width<=60 && height<=60);
        auto inked=[&](int x,int y){return glyph.getColor(x,y)==green;};
        bool row=false,column=false;
        for(int y=top+height/3;y<=bottom-height/3 && !row;++y){int n=0;for(int x=left;x<=right;++x)n+=inked(x,y);row=n*10>=width*8;}
        for(int x=left+width/3;x<=right-width/3 && !column;++x){int n=0;for(int y=top;y<=bottom;++y)n+=inked(x,y);column=n*10>=height*8;}
        CHECK_FONT(row && column);
        for(int y=0;y<height/4;++y)for(int x=0;x<width/4;++x) {
            CHECK_FONT(!inked(left+x,top+y) && !inked(right-x,top+y) && !inked(left+x,bottom-y) && !inked(right-x,bottom-y));
        }
        env->DeleteLocalRef(plus);env->DeleteLocalRef(probe_class);
        std::fprintf(stderr,"ANDRODOS_FRAMEWORK_GRAPHICS=system-font-fallback-fullwidth-plus-sign ink=%d bounds=%dx%d\n",ink,width,height);std::fflush(stderr);
    }
#endif
    return true;
#undef CHECK_FONT
}
