#include "vm_abi.h"
#include <windows.h>
#include <bcrypt.h>
#include <jni.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>

namespace {
bool check_directory_lists(JNIEnv* env,jclass file_type,jmethodID constructor,jobject regular_file) {
#define DIRECTORY_CHECK(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_DIRECTORY_FAILURE_LINE=%d\n",__LINE__);return false;}}while(false)
    auto list=env->GetMethodID(file_type,"list","()[Ljava/lang/String;");DIRECTORY_CHECK(list && !env->ExceptionCheck());
    for(const char* directory:{"boot","icu","i18n/etc/icu","tzdata","tzdata/androdos-directory-fixture-שלום"}) {
        auto name=env->NewStringUTF(directory);DIRECTORY_CHECK(name);jvalue argument[1]{};argument[0].l=name;
        auto file=env->NewObjectA(file_type,constructor,argument);DIRECTORY_CHECK(file && !env->ExceptionCheck());
        auto entries=static_cast<jobjectArray>(env->CallObjectMethodA(file,list,nullptr));DIRECTORY_CHECK(entries && !env->ExceptionCheck());
        std::vector<std::string> expected=directory[0]=='b'?std::vector<std::string>{"core-oj.jar","core-libart.jar","okhttp.jar","bouncycastle.jar","apache-xml.jar","core-icu4j.jar","conscrypt.jar"}:std::vector<std::string>{"icudt76l.dat"};
        if(std::strcmp(directory,"tzdata")==0){
            expected={"androdos-directory-fixture-שלום","denied-directory-fixture"};
            // The time zone data, in a runtime that ships it.
            if(GetFileAttributesW(L"tzdata\\etc\\tz\\tzdata")!=INVALID_FILE_ATTRIBUTES)expected.push_back("etc");
        }
        else if(directory[0]=='t')expected.clear();
        DIRECTORY_CHECK(env->GetArrayLength(entries)==static_cast<jsize>(expected.size()));
        for(jsize i=0;i<env->GetArrayLength(entries);++i) {
            auto entry=static_cast<jstring>(env->GetObjectArrayElement(entries,i));DIRECTORY_CHECK(entry && !env->ExceptionCheck());
            auto chars=env->GetStringUTFChars(entry,nullptr);DIRECTORY_CHECK(chars);
            auto found=std::find(expected.begin(),expected.end(),std::string(chars));const bool matched=found!=expected.end();
            env->ReleaseStringUTFChars(entry,chars);env->DeleteLocalRef(entry);DIRECTORY_CHECK(matched && !env->ExceptionCheck());expected.erase(found);
        }
        DIRECTORY_CHECK(expected.empty());env->DeleteLocalRef(entries);env->DeleteLocalRef(file);env->DeleteLocalRef(name);
    }
    DIRECTORY_CHECK(!env->CallObjectMethodA(regular_file,list,nullptr) && !env->ExceptionCheck());
    for(const char* path:{"./androdos-required-missing-directory","tzdata/denied-directory-fixture"}) {
        auto name=env->NewStringUTF(path);DIRECTORY_CHECK(name);
        jvalue argument[1]{};argument[0].l=name;auto missing=env->NewObjectA(file_type,constructor,argument);DIRECTORY_CHECK(missing && !env->ExceptionCheck());
        DIRECTORY_CHECK(!env->CallObjectMethodA(missing,list,nullptr) && !env->ExceptionCheck());env->DeleteLocalRef(missing);env->DeleteLocalRef(name);
    }
    std::fputs("ANDRODOS_JAVA_DIRECTORIES=handle-boot-ICU-Unicode-empty-file-missing-and-denied-checked\n",stderr);std::fflush(stderr);return true;
#undef DIRECTORY_CHECK
}
bool check_host_digests(JNIEnv* env,jlong seed) {
#define DIGEST_CHECK(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_DIGEST_FAILURE_LINE=%d\n",__LINE__);if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}return false;}}while(false)
    auto library=LoadLibraryExW(L"bcrypt.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);DIGEST_CHECK(library);
    auto open=reinterpret_cast<decltype(&BCryptOpenAlgorithmProvider)>(GetProcAddress(library,"BCryptOpenAlgorithmProvider"));
    auto hash=reinterpret_cast<decltype(&BCryptHash)>(GetProcAddress(library,"BCryptHash"));
    auto close=reinterpret_cast<decltype(&BCryptCloseAlgorithmProvider)>(GetProcAddress(library,"BCryptCloseAlgorithmProvider"));DIGEST_CHECK(open && hash && close);
    auto digest_type=env->FindClass("java/security/MessageDigest");auto provider_type=env->FindClass("java/security/Provider");DIGEST_CHECK(digest_type && provider_type && !env->ExceptionCheck());
    auto instance=env->GetStaticMethodID(digest_type,"getInstance","(Ljava/lang/String;)Ljava/security/MessageDigest;");auto digest=env->GetMethodID(digest_type,"digest","([B)[B");
    auto get_provider=env->GetMethodID(digest_type,"getProvider","()Ljava/security/Provider;");auto get_name=env->GetMethodID(provider_type,"getName","()Ljava/lang/String;");DIGEST_CHECK(instance && digest && get_provider && get_name && !env->ExceptionCheck());
    struct Algorithm {const char* java;LPCWSTR windows;unsigned bytes;};
    for(const auto& algorithm:{Algorithm{"SHA-1",BCRYPT_SHA1_ALGORITHM,20},Algorithm{"SHA-256",BCRYPT_SHA256_ALGORITHM,32}}) {
        BCRYPT_ALG_HANDLE native=nullptr;DIGEST_CHECK(open(&native,algorithm.windows,nullptr,0)>=0 && native);
        auto name=env->NewStringUTF(algorithm.java);DIGEST_CHECK(name);jvalue argument[1]{};argument[0].l=name;
        auto implementation=env->CallStaticObjectMethodA(digest_type,instance,argument);DIGEST_CHECK(implementation && !env->ExceptionCheck());
        auto provider=env->CallObjectMethodA(implementation,get_provider,nullptr);DIGEST_CHECK(provider && !env->ExceptionCheck());
        auto provider_name=static_cast<jstring>(env->CallObjectMethodA(provider,get_name,nullptr));DIGEST_CHECK(provider_name && !env->ExceptionCheck());
        const char* actual_name=env->GetStringUTFChars(provider_name,nullptr);DIGEST_CHECK(actual_name);
        const bool source_provider=std::strcmp(actual_name,"AndroDosSource")==0;env->ReleaseStringUTFChars(provider_name,actual_name);DIGEST_CHECK(source_provider && !env->ExceptionCheck());
        for(unsigned length:{0U,3U,513U}) {
            UCHAR data[513]{};for(unsigned i=0;i<length;++i)data[i]=length==3?static_cast<UCHAR>('a'+i):static_cast<UCHAR>((i*29)^(static_cast<uint64_t>(seed)>>(i%8)));
            UCHAR expected[32]{};DIGEST_CHECK(hash(native,nullptr,0,data,length,expected,algorithm.bytes)>=0);
            auto input=env->NewByteArray(length);DIGEST_CHECK(input);if(length)env->SetByteArrayRegion(input,0,length,reinterpret_cast<const jbyte*>(data));DIGEST_CHECK(!env->ExceptionCheck());
            argument[0].l=input;auto output=static_cast<jbyteArray>(env->CallObjectMethodA(implementation,digest,argument));DIGEST_CHECK(output && !env->ExceptionCheck() && env->GetArrayLength(output)==algorithm.bytes);
            jbyte actual[32]{};env->GetByteArrayRegion(output,0,algorithm.bytes,actual);DIGEST_CHECK(!env->ExceptionCheck());
            for(unsigned i=0;i<algorithm.bytes;++i)DIGEST_CHECK(static_cast<UCHAR>(actual[i])==expected[i]);
            env->DeleteLocalRef(input);env->DeleteLocalRef(output);
        }
        DIGEST_CHECK(close(native,0)>=0);env->DeleteLocalRef(name);env->DeleteLocalRef(implementation);env->DeleteLocalRef(provider);env->DeleteLocalRef(provider_name);
    }
    auto missing=env->NewStringUTF("ANDRODOS_REQUIRED_MISSING_DIGEST");DIGEST_CHECK(missing);jvalue argument[1]{};argument[0].l=missing;
    auto absent=env->CallStaticObjectMethodA(digest_type,instance,argument);DIGEST_CHECK(!absent && env->ExceptionCheck());
    auto error=env->ExceptionOccurred();env->ExceptionClear();auto unavailable=env->FindClass("java/security/NoSuchAlgorithmException");DIGEST_CHECK(unavailable && env->IsInstanceOf(error,unavailable) && !env->ExceptionCheck());
    env->DeleteLocalRef(error);env->DeleteLocalRef(unavailable);env->DeleteLocalRef(missing);env->DeleteLocalRef(digest_type);env->DeleteLocalRef(provider_type);FreeLibrary(library);
    std::fputs("ANDRODOS_JAVA_DIGEST=source-BC-SHA1-SHA256-match-Windows-CNG\n",stderr);std::fflush(stderr);return true;
#undef DIGEST_CHECK
}
bool check_zip_streams(JNIEnv* env,jlong seed) {
#define ZIP_CHECK(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_ZIP_STREAM_FAILURE_LINE=%d\n",__LINE__);if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}return false;}}while(false)
    auto deflater=env->FindClass("java/util/zip/Deflater");auto inflater=env->FindClass("java/util/zip/Inflater");ZIP_CHECK(deflater && inflater && !env->ExceptionCheck());
    auto dc=env->GetMethodID(deflater,"<init>","(IZ)V");auto ic=env->GetMethodID(inflater,"<init>","(Z)V");ZIP_CHECK(dc && ic);
    auto ds=env->GetMethodID(deflater,"setInput","([B)V");auto is=env->GetMethodID(inflater,"setInput","([BII)V");
    auto finish=env->GetMethodID(deflater,"finish","()V");auto deflate=env->GetMethodID(deflater,"deflate","([B)I");auto inflate=env->GetMethodID(inflater,"inflate","([B)I");
    auto de=env->GetMethodID(deflater,"end","()V");auto ie=env->GetMethodID(inflater,"end","()V");auto reset=env->GetMethodID(inflater,"reset","()V");
    auto finished=env->GetMethodID(inflater,"finished","()Z");ZIP_CHECK(ds && is && finish && deflate && inflate && de && ie && reset && finished && !env->ExceptionCheck());
    auto drf=env->GetFieldID(deflater,"zsRef","Ljava/util/zip/Deflater$DeflaterZStreamRef;");auto irf=env->GetFieldID(inflater,"zsRef","Ljava/util/zip/Inflater$InflaterZStreamRef;");ZIP_CHECK(drf && irf);
    jbyte payload[512]{};for(size_t i=0;i<512;++i)payload[i]=static_cast<jbyte>((i*31)^(static_cast<uint64_t>(seed)>>(i%8)));
    auto input=env->NewByteArray(512);auto compressed=env->NewByteArray(2048);auto output=env->NewByteArray(600);auto corrupt=env->NewByteArray(32);ZIP_CHECK(input && compressed && output && corrupt);
    env->SetByteArrayRegion(input,0,512,payload);jbyte invalid[32]{};for(auto& byte:invalid)byte=-1;env->SetByteArrayRegion(corrupt,0,32,invalid);ZIP_CHECK(!env->ExceptionCheck());
    for(jboolean raw:{JNI_FALSE,JNI_TRUE}) {
        jvalue da[2]{};da[0].i=6;da[1].z=raw;jvalue ia[1]{};ia[0].z=raw;
        auto compressor=env->NewObjectA(deflater,dc,da);auto decompressor=env->NewObjectA(inflater,ic,ia);ZIP_CHECK(compressor && decompressor && !env->ExceptionCheck());
        auto dr=env->GetObjectField(compressor,drf);auto ir=env->GetObjectField(decompressor,irf);ZIP_CHECK(dr && ir && !env->ExceptionCheck());
        auto dt=env->GetObjectClass(dr);auto it=env->GetObjectClass(ir);ZIP_CHECK(dt && it);
        auto dp=env->GetFieldID(dt,"address","J");auto ip=env->GetFieldID(it,"address","J");ZIP_CHECK(dp && ip);
        // Windows LLP64 must retain native heap pointers above the 4 GiB line.
        ZIP_CHECK(static_cast<uint64_t>(env->GetLongField(dr,dp))>UINT32_MAX && static_cast<uint64_t>(env->GetLongField(ir,ip))>UINT32_MAX && !env->ExceptionCheck());
        jvalue data[1]{};data[0].l=input;env->CallVoidMethodA(compressor,ds,data);env->CallVoidMethodA(compressor,finish,nullptr);ZIP_CHECK(!env->ExceptionCheck());
        data[0].l=compressed;const auto size=env->CallIntMethodA(compressor,deflate,data);ZIP_CHECK(!env->ExceptionCheck() && size>0 && size<=2048);
        jvalue source[3]{};source[0].l=compressed;source[2].i=size;env->CallVoidMethodA(decompressor,is,source);ZIP_CHECK(!env->ExceptionCheck());
        data[0].l=output;ZIP_CHECK(env->CallIntMethodA(decompressor,inflate,data)==512 && !env->ExceptionCheck());
        ZIP_CHECK(env->CallBooleanMethodA(decompressor,finished,nullptr) && !env->ExceptionCheck());
        jbyte decoded[512]{};env->GetByteArrayRegion(output,0,512,decoded);ZIP_CHECK(!env->ExceptionCheck());for(size_t i=0;i<512;++i)ZIP_CHECK(decoded[i]==payload[i]);
        env->CallVoidMethodA(decompressor,reset,nullptr);ZIP_CHECK(!env->ExceptionCheck());
        source[0].l=corrupt;source[2].i=32;env->CallVoidMethodA(decompressor,is,source);ZIP_CHECK(!env->ExceptionCheck());
        env->CallIntMethodA(decompressor,inflate,data);ZIP_CHECK(env->ExceptionCheck());
        auto error=env->ExceptionOccurred();env->ExceptionClear();auto format=env->FindClass("java/util/zip/DataFormatException");ZIP_CHECK(format && env->IsInstanceOf(error,format) && !env->ExceptionCheck());
        env->DeleteLocalRef(error);env->DeleteLocalRef(format);
        env->CallVoidMethodA(compressor,de,nullptr);env->CallVoidMethodA(decompressor,ie,nullptr);ZIP_CHECK(!env->ExceptionCheck());
        const jobject refs[]={compressor,decompressor,dr,ir,dt,it};for(auto ref:refs)env->DeleteLocalRef(ref);
    }
    const jobject refs[]={deflater,inflater,input,compressed,output,corrupt};for(auto ref:refs)env->DeleteLocalRef(ref);
    std::fputs("ANDRODOS_JAVA_ZIP=high-pointer-zlib-and-raw-roundtrip-corrupt-rejection\n",stderr);std::fflush(stderr);return true;
#undef ZIP_CHECK
}
bool check_owned_mappings(JNIEnv* env,jobject file,jclass raf,jmethodID close) {
#define MAP_CHECK(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_OWNED_MAP_FAILURE_LINE=%d\n",__LINE__);if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}return false;}}while(false)
    auto expected_error=[&](const char* name) {
        if(!env->ExceptionCheck())return false;auto error=env->ExceptionOccurred();env->ExceptionClear();
        auto type=env->FindClass(name);if(!type)return false;const bool okay=env->IsInstanceOf(error,type);
        env->DeleteLocalRef(error);env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
    };
    auto get_channel=env->GetMethodID(raf,"getChannel","()Ljava/nio/channels/FileChannel;");MAP_CHECK(get_channel);
    auto channel=env->CallObjectMethodA(file,get_channel,nullptr);MAP_CHECK(channel && !env->ExceptionCheck());
    auto channel_type=env->FindClass("java/nio/channels/FileChannel");auto mode_type=env->FindClass("java/nio/channels/FileChannel$MapMode");MAP_CHECK(channel_type && mode_type && !env->ExceptionCheck());
    auto ro_field=env->GetStaticFieldID(mode_type,"READ_ONLY","Ljava/nio/channels/FileChannel$MapMode;");MAP_CHECK(ro_field);
    auto mode=env->GetStaticObjectField(mode_type,ro_field);MAP_CHECK(mode && !env->ExceptionCheck());
    auto map=env->GetMethodID(channel_type,"map","(Ljava/nio/channels/FileChannel$MapMode;JJ)Ljava/nio/MappedByteBuffer;");MAP_CHECK(map);
    jvalue range[3]{};range[0].l=mode;range[1].j=1;range[2].j=3;
    std::vector<jobject> mappings;
    for(unsigned i=0;i<1024;++i){auto value=env->CallObjectMethodA(channel,map,range);MAP_CHECK(value && !env->ExceptionCheck());mappings.push_back(value);}
    auto excess=env->CallObjectMethodA(channel,map,range);MAP_CHECK(!excess && expected_error("java/io/IOException"));
    auto buffer_type=env->FindClass("java/nio/ByteBuffer");auto direct_type=env->FindClass("sun/nio/ch/DirectBuffer");auto impl=env->FindClass("sun/nio/ch/FileChannelImpl");MAP_CHECK(buffer_type && direct_type && impl && !env->ExceptionCheck());
    auto get=env->GetMethodID(buffer_type,"get","(I)B");auto put=env->GetMethodID(buffer_type,"put","(IB)Ljava/nio/ByteBuffer;");
    auto cleaner_method=env->GetMethodID(direct_type,"cleaner","()Lsun/misc/Cleaner;");auto cleaner_type=env->FindClass("sun/misc/Cleaner");MAP_CHECK(get && put && cleaner_method && cleaner_type && !env->ExceptionCheck());
    auto clean=env->GetMethodID(cleaner_type,"clean","()V");MAP_CHECK(clean);
    auto release=[&](jobject buffer) {
        auto cleaner=env->CallObjectMethodA(buffer,cleaner_method,nullptr);if(!cleaner || env->ExceptionCheck())return false;
        env->CallVoidMethodA(cleaner,clean,nullptr);env->DeleteLocalRef(cleaner);return !env->ExceptionCheck();
    };
    jvalue index[1]{};index[0].i=0;MAP_CHECK(env->CallByteMethodA(mappings[0],get,index)=='K' && !env->ExceptionCheck());
    jvalue write[2]{};write[1].b='X';env->CallObjectMethodA(mappings[0],put,write);MAP_CHECK(expected_error("java/nio/ReadOnlyBufferException"));
    auto unmap=env->GetStaticMethodID(impl,"unmap0","(JJ)I");MAP_CHECK(unmap);
    jvalue invalid[2]{};invalid[0].j=1;invalid[1].j=1;env->CallStaticIntMethodA(impl,unmap,invalid);MAP_CHECK(expected_error("java/lang/IllegalArgumentException"));
    auto buffer_base=env->FindClass("java/nio/Buffer");MAP_CHECK(buffer_base);auto address=env->GetFieldID(buffer_base,"address","J");MAP_CHECK(address);
    invalid[0].j=env->GetLongField(mappings[0],address)-1;invalid[1].j=5;MAP_CHECK(!env->ExceptionCheck());
    env->CallStaticIntMethodA(impl,unmap,invalid);MAP_CHECK(expected_error("java/lang/IllegalArgumentException"));
    MAP_CHECK(env->CallByteMethodA(mappings[0],get,index)=='K' && !env->ExceptionCheck());
    for(size_t i=1;i<mappings.size();++i){MAP_CHECK(release(mappings[i]));env->DeleteLocalRef(mappings[i]);}
    auto reused=env->CallObjectMethodA(channel,map,range);MAP_CHECK(reused && !env->ExceptionCheck() && release(reused));env->DeleteLocalRef(reused);
    env->CallVoidMethodA(file,close,nullptr);MAP_CHECK(!env->ExceptionCheck());
    MAP_CHECK(env->CallByteMethodA(mappings[0],get,index)=='K' && !env->ExceptionCheck());MAP_CHECK(release(mappings[0]));
    invalid[1].j=4;env->CallStaticIntMethodA(impl,unmap,invalid);MAP_CHECK(expected_error("java/lang/IllegalArgumentException"));
    env->DeleteLocalRef(mappings[0]);
    const jobject refs[]={channel,channel_type,mode_type,mode,buffer_type,direct_type,impl,cleaner_type,buffer_base};for(auto ref:refs)env->DeleteLocalRef(ref);
    std::fputs("ANDRODOS_JAVA_MAP=read-only-offset-lifetime-quota-and-unowned-unmap-checked\n",stderr);std::fflush(stderr);return true;
#undef MAP_CHECK
}
bool check_owned_files(JNIEnv* env,jstring name,jlong expected_size) {
#define OWNED_CHECK(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_OWNED_FILE_FAILURE_LINE=%d\n",__LINE__);if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}return false;}}while(false)
    auto expected_error=[&](const char* name,int number=0) {
        if(!env->ExceptionCheck())return false;
        auto error=env->ExceptionOccurred();env->ExceptionClear();auto type=env->FindClass(name);if(!type)return false;
        bool result=env->IsInstanceOf(error,type);
        if(result && number){auto field=env->GetFieldID(type,"errno","I");result=field && env->GetIntField(error,field)==number;}
        env->DeleteLocalRef(error);env->DeleteLocalRef(type);return result && !env->ExceptionCheck();
    };
    auto raf=env->FindClass("java/io/RandomAccessFile");OWNED_CHECK(raf && !env->ExceptionCheck());
    auto constructor=env->GetMethodID(raf,"<init>","(Ljava/lang/String;Ljava/lang/String;)V");OWNED_CHECK(constructor);
    auto mode=env->NewStringUTF("r");OWNED_CHECK(mode);
    jvalue open_args[2]{};open_args[0].l=name;open_args[1].l=mode;
    auto file=env->NewObjectA(raf,constructor,open_args);OWNED_CHECK(file && !env->ExceptionCheck());
    auto read=env->GetMethodID(raf,"readInt","()I");auto length=env->GetMethodID(raf,"length","()J");
    auto seek=env->GetMethodID(raf,"seek","(J)V");auto position=env->GetMethodID(raf,"getFilePointer","()J");
    auto get_fd=env->GetMethodID(raf,"getFD","()Ljava/io/FileDescriptor;");auto close=env->GetMethodID(raf,"close","()V");
    OWNED_CHECK(read && length && seek && position && get_fd && close && !env->ExceptionCheck());
    OWNED_CHECK(env->CallIntMethodA(file,read,nullptr)==0x504b0304 && !env->ExceptionCheck());
    OWNED_CHECK(env->CallLongMethodA(file,length,nullptr)==expected_size && !env->ExceptionCheck());
    OWNED_CHECK(env->CallLongMethodA(file,position,nullptr)==4 && !env->ExceptionCheck());
    auto fd=env->CallObjectMethodA(file,get_fd,nullptr);OWNED_CHECK(fd && !env->ExceptionCheck());
    auto linux_type=env->FindClass("libcore/io/Linux");OWNED_CHECK(linux_type);
    auto linux_constructor=env->GetMethodID(linux_type,"<init>","()V");OWNED_CHECK(linux_constructor);
    auto linux=env->NewObjectA(linux_type,linux_constructor,nullptr);OWNED_CHECK(linux && !env->ExceptionCheck());
    auto pread=env->GetMethodID(linux_type,"pread","(Ljava/io/FileDescriptor;[BIIJ)I");OWNED_CHECK(pread);
    auto bytes=env->NewByteArray(4);OWNED_CHECK(bytes);
    jvalue pread_args[5]{};pread_args[0].l=fd;pread_args[1].l=bytes;pread_args[3].i=4;pread_args[4].j=0;
    OWNED_CHECK(env->CallIntMethodA(linux,pread,pread_args)==4 && !env->ExceptionCheck());
    jbyte magic[4]{};env->GetByteArrayRegion(bytes,0,4,magic);OWNED_CHECK(!env->ExceptionCheck() && magic[0]=='P' && magic[1]=='K' && magic[2]==3 && magic[3]==4);
    OWNED_CHECK(env->CallLongMethodA(file,position,nullptr)==4 && !env->ExceptionCheck());
    jvalue target[1]{};target[0].j=0;env->CallVoidMethodA(file,seek,target);OWNED_CHECK(!env->ExceptionCheck());
    OWNED_CHECK(env->CallIntMethodA(file,read,nullptr)==0x504b0304 && !env->ExceptionCheck());
    OWNED_CHECK(check_owned_mappings(env,file,raf,close) && !env->ExceptionCheck());
    env->CallVoidMethodA(file,close,nullptr);OWNED_CHECK(!env->ExceptionCheck());
    env->CallIntMethodA(file,read,nullptr);OWNED_CHECK(expected_error("java/io/IOException"));
    auto invalid_mode=env->NewStringUTF("rw");OWNED_CHECK(invalid_mode);open_args[1].l=invalid_mode;
    auto writable=env->NewObjectA(raf,constructor,open_args);OWNED_CHECK(!writable && expected_error("java/io/FileNotFoundException"));
    auto open_native=env->GetMethodID(linux_type,"open","(Ljava/lang/String;II)Ljava/io/FileDescriptor;");
    auto close_native=env->GetMethodID(linux_type,"close","(Ljava/io/FileDescriptor;)V");OWNED_CHECK(open_native && close_native);
    jvalue native_args[3]{};native_args[0].l=name;
    std::vector<jobject> descriptors;
    for(unsigned i=0;i<1024;++i){auto value=env->CallObjectMethodA(linux,open_native,native_args);OWNED_CHECK(value && !env->ExceptionCheck());descriptors.push_back(value);}
    auto excess=env->CallObjectMethodA(linux,open_native,native_args);OWNED_CHECK(!excess && expected_error("android/system/ErrnoException",24));
    auto fd_type=env->FindClass("java/io/FileDescriptor");OWNED_CHECK(fd_type);
    auto fd_constructor=env->GetMethodID(fd_type,"<init>","()V");auto descriptor=env->GetFieldID(fd_type,"descriptor","I");OWNED_CHECK(fd_constructor && descriptor);
    auto stale=env->NewObjectA(fd_type,fd_constructor,nullptr);OWNED_CHECK(stale && !env->ExceptionCheck());
    env->SetIntField(stale,descriptor,env->GetIntField(descriptors[0],descriptor));OWNED_CHECK(!env->ExceptionCheck());
    for(auto value:descriptors){jvalue one[1]{};one[0].l=value;env->CallVoidMethodA(linux,close_native,one);OWNED_CHECK(!env->ExceptionCheck());env->DeleteLocalRef(value);}
    auto reopened=env->CallObjectMethodA(linux,open_native,native_args);OWNED_CHECK(reopened && !env->ExceptionCheck());
    OWNED_CHECK(env->GetIntField(reopened,descriptor)!=env->GetIntField(stale,descriptor) && !env->ExceptionCheck());
    pread_args[0].l=stale;env->CallIntMethodA(linux,pread,pread_args);OWNED_CHECK(expected_error("android/system/ErrnoException",9));
    pread_args[0].l=reopened;OWNED_CHECK(env->CallIntMethodA(linux,pread,pread_args)==4 && !env->ExceptionCheck());
    jvalue one[1]{};one[0].l=reopened;env->CallVoidMethodA(linux,close_native,one);OWNED_CHECK(!env->ExceptionCheck());
    const jobject refs[]={raf,mode,file,fd,linux_type,linux,bytes,invalid_mode,fd_type,stale,reopened};
    for(auto ref:refs)env->DeleteLocalRef(ref);
    std::fputs("ANDRODOS_JAVA_FILES=read-seek-pread-close-quota-and-stale-ID-checked\n",stderr);std::fflush(stderr);return true;
#undef OWNED_CHECK
}
// The original FileInputStream natives used by InputStreamReader/StreamDecoder
// (available) and by skip(). Expected values follow FIONREAD/lseek semantics.
bool check_file_input_stream(JNIEnv* env,jstring name,jlong expected_size) {
#define STREAM_CHECK(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_FILE_STREAM_FAILURE_LINE=%d\n",__LINE__);if(env->ExceptionCheck()){env->ExceptionDescribe();env->ExceptionClear();}return false;}}while(false)
    auto expected_io_error=[&]() {
        if(!env->ExceptionCheck())return false;
        auto error=env->ExceptionOccurred();env->ExceptionClear();auto type=env->FindClass("java/io/IOException");if(!type)return false;
        const bool result=env->IsInstanceOf(error,type);env->DeleteLocalRef(error);env->DeleteLocalRef(type);return result && !env->ExceptionCheck();
    };
    STREAM_CHECK(expected_size>16 && expected_size<0x7fffffff);
    auto type=env->FindClass("java/io/FileInputStream");STREAM_CHECK(type && !env->ExceptionCheck());
    auto constructor=env->GetMethodID(type,"<init>","(Ljava/lang/String;)V");
    auto available=env->GetMethodID(type,"available","()I");auto skip=env->GetMethodID(type,"skip","(J)J");
    auto read=env->GetMethodID(type,"read","()I");auto close=env->GetMethodID(type,"close","()V");
    STREAM_CHECK(constructor && available && skip && read && close && !env->ExceptionCheck());
    jvalue open_args[1]{};open_args[0].l=name;
    auto stream=env->NewObjectA(type,constructor,open_args);STREAM_CHECK(stream && !env->ExceptionCheck());
    const auto size=static_cast<jint>(expected_size);
    STREAM_CHECK(env->CallIntMethodA(stream,available,nullptr)==size && !env->ExceptionCheck());
    STREAM_CHECK(env->CallIntMethodA(stream,read,nullptr)=='P' && !env->ExceptionCheck());
    STREAM_CHECK(env->CallIntMethodA(stream,available,nullptr)==size-1 && !env->ExceptionCheck());
    jvalue amount[1]{};amount[0].j=1;
    STREAM_CHECK(env->CallLongMethodA(stream,skip,amount)==1 && !env->ExceptionCheck());
    STREAM_CHECK(env->CallIntMethodA(stream,read,nullptr)==3 && !env->ExceptionCheck());
    amount[0].j=-3;STREAM_CHECK(env->CallLongMethodA(stream,skip,amount)==-3 && !env->ExceptionCheck());
    STREAM_CHECK(env->CallIntMethodA(stream,read,nullptr)=='P' && !env->ExceptionCheck());
    amount[0].j=-2;env->CallLongMethodA(stream,skip,amount);STREAM_CHECK(expected_io_error());
    STREAM_CHECK(env->CallIntMethodA(stream,available,nullptr)==size-1 && !env->ExceptionCheck());
    amount[0].j=0x7fffffffffffffffLL;env->CallLongMethodA(stream,skip,amount);STREAM_CHECK(expected_io_error());
    amount[0].j=expected_size+15;STREAM_CHECK(env->CallLongMethodA(stream,skip,amount)==expected_size+15 && !env->ExceptionCheck());
    STREAM_CHECK(env->CallIntMethodA(stream,available,nullptr)==0 && !env->ExceptionCheck());
    STREAM_CHECK(env->CallIntMethodA(stream,read,nullptr)==-1 && !env->ExceptionCheck());
    env->CallVoidMethodA(stream,close,nullptr);STREAM_CHECK(!env->ExceptionCheck());
    env->CallIntMethodA(stream,available,nullptr);STREAM_CHECK(expected_io_error());
    amount[0].j=1;env->CallLongMethodA(stream,skip,amount);STREAM_CHECK(expected_io_error());
    env->DeleteLocalRef(stream);env->DeleteLocalRef(type);
    std::fputs("ANDRODOS_JAVA_FILE_STREAMS=available-skip-EOF-range-and-closed-checked\n",stderr);std::fflush(stderr);return true;
#undef STREAM_CHECK
}
}

// Called only in an engine worker after the parent and worker validate the
// AppContainer token. The check here also prevents direct unsandboxed invocation.
extern "C" __declspec(dllexport) int AndroDosArtVmRunTest(
        const char* boot_classpath,const char* apk_classpath,AdrVmTestStats* stats) {
    if(!stats || stats->version!=ADR_VM_TEST_VERSION || !boot_classpath || !apk_classpath)return 64;
    *stats={ADR_VM_TEST_VERSION};
#define CHECK_TEST(condition) do { if(!(condition)){stats->failure_line=__LINE__;return 1;} } while(false)
    HANDLE token=nullptr;CHECK_TEST(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token));
    DWORD contained=0,bytes=0;
    const bool token_ok=GetTokenInformation(token,TokenIsAppContainer,&contained,sizeof(contained),&bytes)!=FALSE;
    CloseHandle(token);CHECK_TEST(token_ok && contained==1);stats->appcontainer=1;
    std::vector<std::string> values={std::string("-Xbootclasspath:")+boot_classpath,
        std::string("-Djava.class.path=")+apk_classpath,"-Xint","-Xusejit:false",
        "-Xnoimage-dex2oat","-Xcheck:jni","-Xms8m","-Xmx32m"};
    std::vector<JavaVMOption> options;
    for(auto& value:values)options.push_back({value.data(),nullptr});
    JavaVMInitArgs args{};args.version=JNI_VERSION_1_6;args.nOptions=static_cast<jint>(options.size());
    args.options=options.data();args.ignoreUnrecognized=JNI_FALSE;
    JavaVM* vm=nullptr;JNIEnv* env=nullptr;
    std::fputs("ANDRODOS_ART_STAGE=JNI_CreateJavaVM\n",stderr);std::fflush(stderr);
    const auto status=JNI_CreateJavaVM(&vm,&env,&args);
    CHECK_TEST(status==JNI_OK && vm && env);stats->vm_created=1;
    auto clear_exception=[&](){if(!env->ExceptionCheck())return false;
        env->ExceptionDescribe();env->ExceptionClear();return true;};
    JavaVM* listed=nullptr;jsize count=0;
    CHECK_TEST(JNI_GetCreatedJavaVMs(&listed,1,&count)==JNI_OK && count==1 && listed==vm);
    std::fputs("ANDRODOS_ART_STAGE=Windows-libcore-services\n",stderr);std::fflush(stderr);
    auto constants=env->FindClass("android/system/OsConstants");CHECK_TEST(!clear_exception() && constants);
#define ADR_OS_CONSTANT(name,value) {auto field=env->GetStaticFieldID(constants,#name,"I"); CHECK_TEST(!clear_exception() && field); CHECK_TEST(env->GetStaticIntField(constants,field)==value);}
#include "os-constants.inc"
#undef ADR_OS_CONSTANT
    env->DeleteLocalRef(constants);
    auto runtime_class=env->FindClass("java/lang/Runtime");CHECK_TEST(!clear_exception() && runtime_class);
    auto get_runtime=env->GetStaticMethodID(runtime_class,"getRuntime","()Ljava/lang/Runtime;");CHECK_TEST(!clear_exception() && get_runtime);
    auto runtime=env->CallStaticObjectMethodA(runtime_class,get_runtime,nullptr);CHECK_TEST(!clear_exception() && runtime);
    auto processors=env->GetMethodID(runtime_class,"availableProcessors","()I");CHECK_TEST(!clear_exception() && processors);
    CHECK_TEST(env->CallIntMethodA(runtime,processors,nullptr)==static_cast<jint>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)) && !clear_exception());
    env->DeleteLocalRef(runtime);env->DeleteLocalRef(runtime_class);
    auto file_class=env->FindClass("java/io/File");CHECK_TEST(!clear_exception() && file_class);
    auto file_constructor=env->GetMethodID(file_class,"<init>","(Ljava/lang/String;)V");CHECK_TEST(!clear_exception() && file_constructor);
    auto file_name=env->NewStringUTF("./boot/core-oj.jar");CHECK_TEST(!clear_exception() && file_name);
    jvalue file_arg[1]{};file_arg[0].l=file_name;
    auto file=env->NewObjectA(file_class,file_constructor,file_arg);CHECK_TEST(!clear_exception() && file);
    auto is_file=env->GetMethodID(file_class,"isFile","()Z");CHECK_TEST(!clear_exception() && is_file);
    CHECK_TEST(env->CallBooleanMethodA(file,is_file,nullptr) && !clear_exception());
    auto length=env->GetMethodID(file_class,"length","()J");CHECK_TEST(!clear_exception() && length);
    WIN32_FILE_ATTRIBUTE_DATA expected_file{};
    CHECK_TEST(GetFileAttributesExW(L"./boot/core-oj.jar",GetFileExInfoStandard,&expected_file));
    ULARGE_INTEGER expected_length{};expected_length.LowPart=expected_file.nFileSizeLow;expected_length.HighPart=expected_file.nFileSizeHigh;
    const auto java_length=env->CallLongMethodA(file,length,nullptr);
    CHECK_TEST(!clear_exception() && java_length==static_cast<jlong>(expected_length.QuadPart) && java_length>0);
    auto readable=env->GetMethodID(file_class,"canRead","()Z");CHECK_TEST(!clear_exception() && readable);
    CHECK_TEST(env->CallBooleanMethodA(file,readable,nullptr) && !clear_exception());
    auto writable=env->GetMethodID(file_class,"canWrite","()Z");CHECK_TEST(!clear_exception() && writable);
    CHECK_TEST(!env->CallBooleanMethodA(file,writable,nullptr) && !clear_exception());
    for(const char* missing_name:{"", "./androdos-required-missing-file"}) {
        auto name=env->NewStringUTF(missing_name);CHECK_TEST(!clear_exception() && name);
        file_arg[0].l=name;
        auto missing=env->NewObjectA(file_class,file_constructor,file_arg);CHECK_TEST(!clear_exception() && missing);
        CHECK_TEST(!env->CallBooleanMethodA(missing,is_file,nullptr) && !clear_exception());
        CHECK_TEST(env->CallLongMethodA(missing,length,nullptr)==0 && !clear_exception());
        CHECK_TEST(!env->CallBooleanMethodA(missing,readable,nullptr) && !clear_exception());
        env->DeleteLocalRef(missing);env->DeleteLocalRef(name);
    }
    auto canonical=env->GetMethodID(file_class,"getCanonicalPath","()Ljava/lang/String;");CHECK_TEST(!clear_exception() && canonical);
    auto canonical_name=env->CallObjectMethodA(file,canonical,nullptr);CHECK_TEST(!clear_exception() && canonical_name);
    auto to_path=env->GetMethodID(file_class,"toPath","()Ljava/nio/file/Path;");CHECK_TEST(to_path && !clear_exception());
    auto nio_path=env->CallObjectMethodA(file,to_path,nullptr);CHECK_TEST(nio_path && !clear_exception());
    auto files=env->FindClass("java/nio/file/Files");CHECK_TEST(files && !clear_exception());
    auto attributes_type=env->FindClass("java/nio/file/attribute/BasicFileAttributes");CHECK_TEST(attributes_type && !clear_exception());
    auto link_option=env->FindClass("java/nio/file/LinkOption");CHECK_TEST(link_option && !clear_exception());
    auto no_options=env->NewObjectArray(0,link_option,nullptr);CHECK_TEST(no_options && !clear_exception());
    auto read_attributes=env->GetStaticMethodID(files,"readAttributes","(Ljava/nio/file/Path;Ljava/lang/Class;[Ljava/nio/file/LinkOption;)Ljava/nio/file/attribute/BasicFileAttributes;");CHECK_TEST(read_attributes && !clear_exception());
    jvalue nio_args[3]{};nio_args[0].l=nio_path;nio_args[1].l=attributes_type;nio_args[2].l=no_options;
    auto metadata=env->CallStaticObjectMethodA(files,read_attributes,nio_args);CHECK_TEST(metadata && !clear_exception());
    auto size_method=env->GetMethodID(attributes_type,"size","()J");CHECK_TEST(size_method && !clear_exception());
    CHECK_TEST(env->CallLongMethodA(metadata,size_method,nullptr)==java_length && !clear_exception());
    auto regular=env->GetMethodID(attributes_type,"isRegularFile","()Z");CHECK_TEST(regular && !clear_exception());
    CHECK_TEST(env->CallBooleanMethodA(metadata,regular,nullptr) && !clear_exception());
    auto key_method=env->GetMethodID(attributes_type,"fileKey","()Ljava/lang/Object;");CHECK_TEST(key_method && !clear_exception());
    auto file_key=env->CallObjectMethodA(metadata,key_method,nullptr);CHECK_TEST(file_key && !clear_exception());
    const jobject nio_refs[]={nio_path,files,attributes_type,link_option,no_options,metadata,file_key};
    for(auto ref:nio_refs)env->DeleteLocalRef(ref);
    std::fputs("ANDRODOS_JAVA_NIO=Windows-basic-metadata-checked\n",stderr);std::fflush(stderr);
    CHECK_TEST(check_owned_files(env,file_name,java_length) && !clear_exception());
    CHECK_TEST(check_file_input_stream(env,file_name,java_length) && !clear_exception());
    CHECK_TEST(check_zip_streams(env,java_length) && !clear_exception());
    CHECK_TEST(check_host_digests(env,java_length) && !clear_exception());
    CHECK_TEST(check_directory_lists(env,file_class,file_constructor,file) && !clear_exception());
    env->DeleteLocalRef(canonical_name);env->DeleteLocalRef(file);env->DeleteLocalRef(file_name);env->DeleteLocalRef(file_class);
    auto system_streams=env->FindClass("java/lang/System");CHECK_TEST(!clear_exception() && system_streams);
    auto error_field=env->GetStaticFieldID(system_streams,"err","Ljava/io/PrintStream;");CHECK_TEST(!clear_exception() && error_field);
    auto error_stream=env->GetStaticObjectField(system_streams,error_field);CHECK_TEST(!clear_exception() && error_stream);
    auto print_stream=env->FindClass("java/io/PrintStream");CHECK_TEST(!clear_exception() && print_stream);
    auto println=env->GetMethodID(print_stream,"println","(Ljava/lang/String;)V");CHECK_TEST(!clear_exception() && println);
    auto marker=env->NewStringUTF("ANDRODOS_JAVA_STDERR=ready");CHECK_TEST(!clear_exception() && marker);
    jvalue output_args[1]{};output_args[0].l=marker;
    env->CallVoidMethodA(error_stream,println,output_args);CHECK_TEST(!clear_exception());
    auto output_field=env->GetStaticFieldID(system_streams,"out","Ljava/io/PrintStream;");CHECK_TEST(!clear_exception() && output_field);
    auto output_stream=env->GetStaticObjectField(system_streams,output_field);CHECK_TEST(!clear_exception() && output_stream);
    auto output_marker=env->NewStringUTF("ANDRODOS_JAVA_STDOUT=ready");CHECK_TEST(!clear_exception() && output_marker);
    output_args[0].l=output_marker;env->CallVoidMethodA(output_stream,println,output_args);CHECK_TEST(!clear_exception());
    env->DeleteLocalRef(output_marker);env->DeleteLocalRef(output_stream);
    env->DeleteLocalRef(marker);env->DeleteLocalRef(print_stream);env->DeleteLocalRef(error_stream);env->DeleteLocalRef(system_streams);
    std::fputs("ANDRODOS_ART_STAGE=Signed-APK-methods\n",stderr);std::fflush(stderr);
    auto type=env->FindClass("com/androdos/artfixture/Bootstrap");CHECK_TEST(!clear_exception() && type);
    auto answer=env->GetStaticMethodID(type,"answer","()I");CHECK_TEST(!clear_exception() && answer);
    jint result=env->CallStaticIntMethodA(type,answer,nullptr);CHECK_TEST(!clear_exception() && result==42);
    stats->answer=static_cast<uint64_t>(result);
    auto add=env->GetStaticMethodID(type,"add","(II)I");CHECK_TEST(!clear_exception() && add);
    const jint cases[][3]={{7,11,18},{1000,-7,993},{-64,-128,-192},{0,0,0}};
    for(const auto& input:cases){jvalue args[2]{};args[0].i=input[0];args[1].i=input[1];
        result=env->CallStaticIntMethodA(type,add,args);CHECK_TEST(!clear_exception() && result==input[2]);++stats->add_cases;}
    stats->java_executed=1;
    std::fputs("ANDRODOS_ART_STAGE=Signed-APK-methods-passed\n",stderr);std::fflush(stderr);
    auto arrays=env->FindClass("java/util/Arrays");CHECK_TEST(!clear_exception() && arrays);
    auto hash=env->GetStaticMethodID(arrays,"hashCode","([I)I");CHECK_TEST(!clear_exception() && hash);
    auto array=env->NewIntArray(5);CHECK_TEST(!clear_exception() && array);
    const jint numbers[]={-3,0,7,2147483647,(-2147483647-1)};
    env->SetIntArrayRegion(array,0,5,numbers);CHECK_TEST(!clear_exception());
    unsigned expected=1;for(jint n:numbers)expected=31u*expected+static_cast<unsigned>(n);
    jvalue array_args[1]{};array_args[0].l=array;
    result=env->CallStaticIntMethodA(arrays,hash,array_args);CHECK_TEST(!clear_exception() && static_cast<unsigned>(result)==expected);
    stats->array_hash_checked=1;env->DeleteLocalRef(array);env->DeleteLocalRef(arrays);
    auto integer=env->FindClass("java/lang/Integer");CHECK_TEST(!clear_exception() && integer);
    auto parse=env->GetStaticMethodID(integer,"parseInt","(Ljava/lang/String;)I");CHECK_TEST(!clear_exception() && parse);
    auto invalid=env->NewStringUTF("not-an-integer");CHECK_TEST(!clear_exception() && invalid);
    jvalue parse_args[1]{};parse_args[0].l=invalid;env->CallStaticIntMethodA(integer,parse,parse_args);
    CHECK_TEST(env->ExceptionCheck());auto error=env->ExceptionOccurred();env->ExceptionClear();
    auto number_format=env->FindClass("java/lang/NumberFormatException");CHECK_TEST(!clear_exception() && number_format);
    CHECK_TEST(env->IsInstanceOf(error,number_format));stats->java_exception_checked=1;
    env->DeleteLocalRef(error);env->DeleteLocalRef(number_format);env->DeleteLocalRef(invalid);env->DeleteLocalRef(integer);
    auto abstract_type=env->FindClass("java/util/AbstractList");CHECK_TEST(!clear_exception() && abstract_type);
    auto constructor=env->GetMethodID(abstract_type,"<init>","()V");CHECK_TEST(!clear_exception() && constructor);
    auto instantiation=env->FindClass("java/lang/InstantiationException");CHECK_TEST(!clear_exception() && instantiation);
    auto rejected=[&](jobject object){if(object || !env->ExceptionCheck())return false;
        auto exception=env->ExceptionOccurred();env->ExceptionClear();const bool correct=env->IsInstanceOf(exception,instantiation);
        env->DeleteLocalRef(exception);return correct && !clear_exception();};
    CHECK_TEST(rejected(env->AllocObject(abstract_type)));++stats->non_instantiable_cases;
    CHECK_TEST(rejected(env->NewObjectA(abstract_type,constructor,nullptr)));++stats->non_instantiable_cases;
    env->DeleteLocalRef(abstract_type);env->DeleteLocalRef(instantiation);
    std::fputs("ANDRODOS_ART_STAGE=Java-GC-allocations\n",stderr);std::fflush(stderr);
    for(unsigned i=0;i<128;++i){auto allocation=env->NewIntArray(65536);CHECK_TEST(!clear_exception() && allocation);
        env->DeleteLocalRef(allocation);stats->allocated_bytes+=262144;}
    auto system=env->FindClass("java/lang/System");CHECK_TEST(!clear_exception() && system);
    auto gc=env->GetStaticMethodID(system,"gc","()V");CHECK_TEST(!clear_exception() && gc);
    env->CallStaticVoidMethodA(system,gc,nullptr);CHECK_TEST(!clear_exception());stats->gc_requested=1;
    env->DeleteLocalRef(system);env->DeleteLocalRef(type);
    std::fputs("ANDRODOS_ART_STAGE=DestroyJavaVM\n",stderr);std::fflush(stderr);
    CHECK_TEST(vm->DestroyJavaVM()==JNI_OK);stats->vm_destroyed=1;
    listed=nullptr;count=-1;CHECK_TEST(JNI_GetCreatedJavaVMs(&listed,1,&count)==JNI_OK && count==0);
    std::fputs("ANDRODOS_ART_STAGE=Java-test-complete\n",stderr);std::fflush(stderr);
    return 0;
#undef CHECK_TEST
}
