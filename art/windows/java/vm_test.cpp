#include "vm_abi.h"
#include <windows.h>
#include <jni.h>
#include <cstdio>
#include <string>
#include <vector>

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
