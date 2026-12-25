// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// "elf-libc-probe jni LIBRARY" with tests/arm32/jnifixture.c: JNI between 32-bit ARM code and a small Java
// made here, whose objects, method IDs and array copies all lie above 4 GB, as ART's do.
#include <windows.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <jni.h>
extern "C" void* AndroDosAppElfOpen(const wchar_t* path,char* error,size_t error_size) noexcept;
extern "C" void* AndroDosAppElfSymbol(void* handle,const char* name) noexcept;
const void* AndroDosNativeMethodEntry(const void* code,const char* shorty,bool critical) noexcept;
namespace {
void* high(size_t size) {  // from 20 GB on
    static uint8_t* next=static_cast<uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(0x500000000),16<<20,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    void* p=next;next+=(size+15)&~size_t(15);return p;
}
struct Object {
    std::string kind,text;std::vector<Object*> items;std::vector<uint8_t> bytes;size_t element=0;void* address=nullptr;jlong capacity=0;std::map<void*,jvalue> fields;
};
struct Method {std::string name,signature;const void* code=nullptr;};
struct Reference {Object* object;jobjectRefType type;};
Object* make(const char* kind){auto* o=new(high(sizeof(Object))) Object;o->kind=kind;return o;}
template <class T=jobject> T refer(Object* o,jobjectRefType type=JNILocalRefType){if(!o)return nullptr;auto* r=static_cast<Reference*>(high(sizeof(Reference)));*r={o,type};return static_cast<T>(reinterpret_cast<jobject>(r));}
Object* object(jobject r){return r?reinterpret_cast<Reference*>(r)->object:nullptr;}
Object* class_of(const std::string& name){static std::map<std::string,Object*> known;auto& c=known[name];if(!c){c=make("class");c->text=name;}return c;}
Object* string_of(const std::string& text){auto* o=make("string");o->text=text;return o;}
Method* method_of(const std::string& name,const std::string& signature){static std::map<std::string,Method*> known;auto& m=known[name+signature];if(!m){m=new(high(sizeof(Method))) Method;m->name=name;m->signature=signature;}return m;}
std::string shorty_of(const std::string& s) {
    std::string out;const size_t end=s.find(')');auto one=[&](size_t& i){char c=s[i];if(c=='L'){i=s.find(';',i);out+='L';}else out+=c;++i;};
    size_t r=end+1;one(r);for(size_t i=1;i<end;)one(i);return out;
}
Object* self=nullptr;bool pending=false;int failures=0;
extern JNIEnv env;extern JavaVM vm;
jvalue run(Method* m,const jvalue* a) {
    jvalue r{};
    if(m->name=="getParameterTypes"){auto* list=make("array");const std::string shorty=shorty_of(self->items[0]->text);
        static const std::map<char,const char*> names={{'I',"int"},{'J',"long"},{'F',"float"},{'D',"double"},{'Z',"boolean"},{'B',"byte"},{'C',"char"},{'S',"short"},{'L',"java.lang.String"}};
        for(char c:shorty.substr(1))list->items.push_back(class_of(names.at(c)));r.l=refer(list);}
    else if(m->name=="join") {
        char line[256];std::snprintf(line,sizeof line,"%d|%lld|%s|%g|%g|%d|%d|%d|%d|%lld",a[0].i,(long long)a[1].j,object(a[2].l)?object(a[2].l)->text.c_str():"null",a[3].f,a[4].d,a[5].z,a[6].b,a[7].c,a[8].s,(long long)a[9].j);
        r.l=refer(string_of(line));
    }
    else if(m->name=="back")r.j=a[0].j*static_cast<jlong>(a[1].d);
    else if(m->name=="half")r.d=a[0].d/2;
    else if(m->name=="third")r.f=a[0].f/3;
    else if(m->name=="yes")r.z=JNI_TRUE;else if(m->name=="low")r.b=-100;else if(m->name=="wide")r.c=60000;else if(m->name=="short")r.s=-30000;
    else if(m->name=="nested") {
        using Registered=jdouble (__attribute__((sysv_abi))*)(JNIEnv*,jclass,jint,jlong,jfloat,jdouble,jbyte,jshort,jchar,jboolean,jstring,jlong);
        const Method* registered=method_of("registered","(IJFDBSCZLjava/lang/String;J)D");
        r.d=reinterpret_cast<Registered>(const_cast<void*>(registered->code))(&env,refer<jclass>(class_of("test/Test")),-1,-(1ll<<33),0.75f,1.5,-2,-3,65535,JNI_TRUE,refer<jstring>(string_of("inner")),1ll<<60);
    } else {std::fprintf(stderr,"PROBE jni: an unknown method %s\n",m->name.c_str());++failures;}
    return r;
}
template <class R> R as(const jvalue& v){R r;std::memcpy(&r,&v,sizeof r);return r;}
#define JAVA_CALLS(Type,type) \
    t.Call##Type##MethodA=[](JNIEnv*,jobject,jmethodID m,const jvalue* a){return as<type>(run(reinterpret_cast<Method*>(m),a));}; \
    t.CallNonvirtual##Type##MethodA=[](JNIEnv*,jobject,jclass,jmethodID m,const jvalue* a){return as<type>(run(reinterpret_cast<Method*>(m),a));}; \
    t.CallStatic##Type##MethodA=[](JNIEnv*,jclass,jmethodID m,const jvalue* a){return as<type>(run(reinterpret_cast<Method*>(m),a));}; \
    t.Get##Type##Field=[](JNIEnv*,jobject o,jfieldID f){return as<type>(object(o)->fields[f]);}; \
    t.Set##Type##Field=[](JNIEnv*,jobject o,jfieldID f,type v){jvalue x{};std::memcpy(&x,&v,sizeof v);object(o)->fields[f]=x;};
const JNINativeInterface* table() {
    static JNINativeInterface t{};
    t.FindClass=[](JNIEnv*,const char* name){return refer<jclass>(class_of(name));};
    t.GetObjectClass=[](JNIEnv*,jobject o){return refer<jclass>(class_of(object(o)==self?"test/Test":object(o)->kind));};
    t.GetMethodID=[](JNIEnv*,jclass c,const char* n,const char* s){auto* m=method_of(n,s);if(object(c)->text=="java/lang/Class" || object(c)->text=="java/lang/reflect/Executable")return reinterpret_cast<jmethodID>(m);return reinterpret_cast<jmethodID>(m);};
    t.GetStaticMethodID=[](JNIEnv*,jclass,const char* n,const char* s){return reinterpret_cast<jmethodID>(method_of(n,s));};
    t.GetFieldID=[](JNIEnv*,jclass,const char* n,const char* s){return reinterpret_cast<jfieldID>(method_of(n,s));};
    t.ToReflectedMethod=[](JNIEnv*,jclass,jmethodID m,jboolean){self->items[0]->text=reinterpret_cast<Method*>(m)->signature;return refer(self->items[0]);};
    JAVA_CALLS(Boolean,jboolean) JAVA_CALLS(Byte,jbyte) JAVA_CALLS(Char,jchar) JAVA_CALLS(Short,jshort) JAVA_CALLS(Int,jint) JAVA_CALLS(Long,jlong) JAVA_CALLS(Float,jfloat) JAVA_CALLS(Double,jdouble)
    t.CallStaticObjectMethodA=[](JNIEnv*,jclass,jmethodID m,const jvalue* a){return run(reinterpret_cast<Method*>(m),a).l;};
    t.CallObjectMethodA=[](JNIEnv*,jobject o,jmethodID m,const jvalue* a){if(reinterpret_cast<Method*>(m)->name=="getName")return refer(string_of(object(o)->text));return run(reinterpret_cast<Method*>(m),a).l;};
    t.GetObjectField=[](JNIEnv*,jobject o,jfieldID f){return refer(object(object(o)->fields[f].l));};
    t.SetObjectField=[](JNIEnv*,jobject o,jfieldID f,jobject v){object(o)->fields[f].l=refer(object(v),JNIGlobalRefType);};
    t.IsSameObject=[](JNIEnv*,jobject a,jobject b){return static_cast<jboolean>(object(a)==object(b));};
    t.IsInstanceOf=[](JNIEnv*,jobject o,jclass c){return static_cast<jboolean>(object(o)->kind==object(c)->text);};
    t.NewLocalRef=[](JNIEnv*,jobject o){static jobject one=refer(object(o));return object(one)==object(o)?one:refer(object(o));};
    t.DeleteLocalRef=[](JNIEnv*,jobject){};t.PushLocalFrame=[](JNIEnv*,jint){return JNI_OK;};t.PopLocalFrame=[](JNIEnv*,jobject o){return refer(object(o));};
    t.NewGlobalRef=[](JNIEnv*,jobject o){return refer(object(o),JNIGlobalRefType);};t.NewWeakGlobalRef=[](JNIEnv*,jobject o){return refer(object(o),JNIWeakGlobalRefType);};
    t.DeleteGlobalRef=[](JNIEnv*,jobject o){if(reinterpret_cast<Reference*>(o)->type!=JNIGlobalRefType)++failures;};t.DeleteWeakGlobalRef=[](JNIEnv*,jobject o){if(reinterpret_cast<Reference*>(o)->type!=JNIWeakGlobalRefType)++failures;};
    t.GetObjectRefType=[](JNIEnv*,jobject o){return reinterpret_cast<Reference*>(o)->type;};
    t.NewStringUTF=[](JNIEnv*,const char* s){return refer<jstring>(string_of(s));};
    t.GetStringUTFLength=[](JNIEnv*,jstring s){return static_cast<jsize>(object(s)->text.size());};t.GetStringLength=t.GetStringUTFLength;
    t.GetStringUTFChars=[](JNIEnv*,jstring s,jboolean* c){const auto& x=object(s)->text;char* p=static_cast<char*>(high(x.size()+1));std::memcpy(p,x.c_str(),x.size()+1);if(c)*c=JNI_TRUE;return static_cast<const char*>(p);};
    t.ReleaseStringUTFChars=[](JNIEnv*,jstring,const char* p){if(reinterpret_cast<uintptr_t>(p)<0x500000000)++failures;};
    t.GetStringChars=[](JNIEnv*,jstring s,jboolean*){const auto& x=object(s)->text;auto* p=static_cast<jchar*>(high(x.size()*2));for(size_t i=0;i<x.size();++i)p[i]=static_cast<unsigned char>(x[i]);return static_cast<const jchar*>(p);};
    t.ReleaseStringChars=[](JNIEnv*,jstring,const jchar*){};
    t.GetArrayLength=[](JNIEnv*,jarray a){auto* o=object(a);return static_cast<jsize>(o->element?o->bytes.size()/o->element:o->items.size());};
    t.NewIntArray=[](JNIEnv*,jsize n){auto* o=make("[I");o->element=4;o->bytes.resize(static_cast<size_t>(n)*4);return refer<jintArray>(o);};
    t.SetIntArrayRegion=[](JNIEnv*,jintArray a,jsize s,jsize n,const jint* v){std::memcpy(object(a)->bytes.data()+s*4,v,static_cast<size_t>(n)*4);};
    t.GetIntArrayRegion=[](JNIEnv*,jintArray a,jsize s,jsize n,jint* v){std::memcpy(v,object(a)->bytes.data()+s*4,static_cast<size_t>(n)*4);};
    t.GetPrimitiveArrayCritical=[](JNIEnv*,jarray a,jboolean* c){auto& b=object(a)->bytes;void* p=high(b.size());std::memcpy(p,b.data(),b.size());if(c)*c=JNI_TRUE;return p;};
    t.ReleasePrimitiveArrayCritical=[](JNIEnv*,jarray a,void* p,jint mode){auto& b=object(a)->bytes;if(reinterpret_cast<uintptr_t>(p)<0x500000000)++failures;if(mode!=JNI_ABORT)std::memcpy(b.data(),p,b.size());};
    t.GetIntArrayElements=[](JNIEnv* e,jintArray a,jboolean* c){return static_cast<jint*>(e->GetPrimitiveArrayCritical(a,c));};
    t.ReleaseIntArrayElements=[](JNIEnv* e,jintArray a,jint* p,jint mode){e->ReleasePrimitiveArrayCritical(a,p,mode);};
    t.NewObjectArray=[](JNIEnv*,jsize n,jclass,jobject o){auto* a=make("array");a->items.assign(static_cast<size_t>(n),object(o));return refer<jobjectArray>(a);};
    t.GetObjectArrayElement=[](JNIEnv*,jobjectArray a,jsize i){return refer(object(a)->items[static_cast<size_t>(i)]);};
    t.SetObjectArrayElement=[](JNIEnv*,jobjectArray a,jsize i,jobject o){object(a)->items[static_cast<size_t>(i)]=object(o);};
    t.ThrowNew=[](JNIEnv*,jclass,const char* m){pending=!std::strcmp(m,"thrown");return JNI_OK;};t.ExceptionCheck=[](JNIEnv*){return static_cast<jboolean>(pending);};
    t.ExceptionOccurred=[](JNIEnv*){return pending?refer<jthrowable>(self):nullptr;};t.ExceptionClear=[](JNIEnv*){pending=false;};
    t.NewDirectByteBuffer=[](JNIEnv*,void* p,jlong n){auto* o=make("buffer");o->address=p;o->capacity=n;return refer(o);};
    t.GetDirectBufferAddress=[](JNIEnv*,jobject o){return object(o)->address;};t.GetDirectBufferCapacity=[](JNIEnv*,jobject o){return object(o)->capacity;};
    t.RegisterNatives=[](JNIEnv*,jclass,const JNINativeMethod* m,jint n){for(jint i=0;i<n;++i)method_of(m[i].name,m[i].signature)->code=AndroDosNativeMethodEntry(m[i].fnPtr,shorty_of(m[i].signature).c_str(),false);return JNI_OK;};
    t.GetJavaVM=[](JNIEnv*,JavaVM** v){*v=&vm;return JNI_OK;};
    return &t;
}
const JNIInvokeInterface* machine_table() {
    static JNIInvokeInterface t{};
    t.GetEnv=[](JavaVM*,void** e,jint){*e=&env;return JNI_OK;};t.AttachCurrentThread=[](JavaVM*,JNIEnv** e,void*){*e=&env;return JNI_OK;};t.DetachCurrentThread=[](JavaVM*){return JNI_OK;};
    return &t;
}
JNIEnv env{table()};JavaVM vm{machine_table()};
const char expected[]=
    "given a word, length 6\nvariadic -7|1099511627776|a word|1.5|2.25|1|-3|1488|-300|-5\nlist -7|1099511627776|a word|1.5|2.25|1|-3|1488|-300|-5\narray -7|1099511627776|a word|1.5|2.25|1|-3|1488|-300|-5\n"
    "long 60047995031604\nnonvirtual 60047995031604\ndouble 2.5 float 2\nsmall 1 -100 60000 -30000\nfields -1125899906842624 0.125 -0.5 1\nwide 97 32 6\nints 100 200 3 4 5 copied=1\nobjects 2 1 1\nkept a word\n"
    "types 1 2 3 same=11 null=0\nthrown 1 1\nbuffer 1 64\nmachine 0 1 1\nregistered -1 -8589934592 0.75 1.5 -2 -3 65535 1 inner 1152921504606846976 class=1\nnested 3\nstill a word\n";
}  // namespace
int jni_check(const wchar_t* path) {
    char error[1024]="";self=make("test/Test");self->items.push_back(make("reflected"));
    void* library=AndroDosAppElfOpen(path,error,sizeof error);if(!library){std::fprintf(stderr,"PROBE load failed: %s\n",error);return 1;}
    using Load=jint (__attribute__((sysv_abi))*)(JavaVM*,void*);using Calls=jstring (__attribute__((sysv_abi))*)(JNIEnv*,jobject,jstring);
    const auto load=reinterpret_cast<Load>(AndroDosAppElfSymbol(library,"JNI_OnLoad"));
    const auto calls=reinterpret_cast<Calls>(const_cast<void*>(AndroDosNativeMethodEntry(AndroDosAppElfSymbol(library,"Java_test_Test_calls"),"LL",false)));
    if(!load || !calls || load(&vm,nullptr)!=JNI_VERSION_1_6){std::fprintf(stderr,"PROBE jni: JNI_OnLoad\n");return 1;}
    const jstring result=calls(&env,refer(self),refer<jstring>(string_of("a word")));const std::string text=object(result)?object(result)->text:"(null)";
    std::printf("%s",text.c_str());
    const bool good=text==expected && !failures;std::fprintf(stderr,"PROBE jni %s, %d wrong releases\n",good?"passed":"DIFFERENT",failures);
    return good?0:3;
}
