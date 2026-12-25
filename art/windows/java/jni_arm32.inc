// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Part of app_native.cpp: JNI for 32-bit ARM libraries (guest_arm32.hpp).
//
// The library sees a JNIEnv and a JavaVM of its own, in memory below 4 GB: a pointer to a table of
// words, one for each function of jni.h, whose calls arrive here. What crosses is converted by its C++
// type, so that jni.h itself says how:
//   references    32-bit tokens. ART's own are 64-bit addresses. A local one is an index into the
//                 calling thread's table, which is cut back when the native method returns, as ART's is;
//                 global and weak ones have one table for the process.
//   method, field IDs   handles (guest_arm32.hpp).
//   array elements, characters   Java's heap is below 4 GB and what lies in it is given as it is;
//                 ART's own copies are not, and are copied once more into the library's memory.
//
// The other direction: ART asks for a native method by name, or is told its address by RegisterNatives,
// and either way gets the guest's address. When ART links it to its method (RegisterNativeMethod,
// compiled_introspect.cpp), the method's shorty makes the signature that converts its arguments.
namespace sles32 {uint32_t guest_interface(void* host);void* host_interface(uint32_t guest);}  // sles_arm32.inc
namespace jni32 {
using sles32::guest_interface;using sles32::host_interface;
using adr_arm32::State;using adr_arm32::Arguments;
constexpr uint32_t kTokens=0xe0000000u,kLocal=1,kGlobal=2,kWeak=3,kMaxIndex=1u<<26;

// ---- references
struct Locals {std::vector<jobject> refs;std::vector<uint32_t> free,frames;uint32_t base=0;};
Locals& locals(){thread_local Locals l;return l;}
constexpr size_t kGlobals=1u<<20;
std::mutex globals_lock;std::atomic<jobject>* globals=nullptr;size_t globals_used=0;std::deque<uint32_t> globals_free;
uint32_t local_token(jobject ref) {
    if(!ref)return 0;
    Locals& l=locals();
    while(!l.free.empty()) {
        const uint32_t n=l.free.back();l.free.pop_back();
        if(n>=l.base && n<l.refs.size() && !l.refs[n]){l.refs[n]=ref;return kTokens|(n<<2)|kLocal;}
    }
    if(l.refs.size()>=kMaxIndex)adr_bionic::fatal("ANDRODOS_ARM too many local references");
    l.refs.push_back(ref);return kTokens|(static_cast<uint32_t>(l.refs.size()-1)<<2)|kLocal;
}
uint32_t global_token(jobject ref,uint32_t kind) {
    if(!ref)return 0;
    std::lock_guard<std::mutex> guard(globals_lock);uint32_t n;
    if(!globals)globals=static_cast<std::atomic<jobject>*>(VirtualAlloc(nullptr,kGlobals*sizeof(jobject),MEM_RESERVE,PAGE_READWRITE));
    // A freed one is used again as late as possible: a library that still holds it then finds nothing.
    if(globals_free.size()>256 || globals_used==kGlobals) {
        if(globals_free.empty())adr_bionic::fatal("ANDRODOS_ARM too many global references");
        n=globals_free.front();globals_free.pop_front();
    } else {
        if(globals_used%512==0 && !(globals && VirtualAlloc(globals+globals_used,4096,MEM_COMMIT,PAGE_READWRITE)))adr_bionic::fatal("ANDRODOS_ARM no memory for global references");
        n=static_cast<uint32_t>(globals_used++);
    }
    globals[n].store(ref,std::memory_order_release);return kTokens|(n<<2)|kind;
}
// The reference that a token stands for. free: the token ends here.
jobject reference(uint32_t token,bool free=false) {
    if(!token)return nullptr;
    const uint32_t kind=token&3,n=(token&~kTokens)>>2;jobject found=nullptr;
    if((token&kTokens)==kTokens && kind==kLocal) {
        Locals& l=locals();
        if(n<l.refs.size())found=l.refs[n];
        if(free && found){l.refs[n]=nullptr;l.free.push_back(n);while(l.refs.size()>l.base && !l.refs.back())l.refs.pop_back();}
    } else if((token&kTokens)==kTokens && kind && globals && n<kGlobals) {
        std::unique_lock<std::mutex> guard(globals_lock,std::defer_lock);if(free)guard.lock();
        MEMORY_BASIC_INFORMATION m{};
        if(n<globals_used || (VirtualQuery(globals+n,&m,sizeof m) && m.State==MEM_COMMIT))found=globals[n].load(std::memory_order_acquire);
        if(free && found){globals[n].store(nullptr,std::memory_order_release);globals_free.push_back(n);}
    }
    if(!found)adr_bionic::log_line("ANDRODOS_ARM JNI reference 0x%x stands for no object",token);
    return found;
}

// ---- the library's JNIEnv and JavaVM
struct GuestEnv {uint32_t table,padding;JNIEnv* real;};
struct GuestVm {uint32_t table,padding;JavaVM* real;};
uint32_t env_table(),vm_table();
template <class Guest,class Real> uint32_t guest_of(Real* real,uint32_t (*table)()) {
    static std::mutex lock;static auto& known=*new std::unordered_map<Real*,uint32_t>;static Guest* block=nullptr;static size_t left=0;
    std::lock_guard<std::mutex> guard(lock);auto& slot=known[real];
    if(!slot) {
        if(!left){block=static_cast<Guest*>(adr_arm32::low_reserve(65536,MEM_COMMIT,PAGE_READWRITE));if(!block)adr_bionic::fatal("ANDRODOS_ARM no memory below 4 GB for a JNIEnv");left=65536/sizeof(Guest);}
        *block={table(),0,real};slot=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(block));++block;--left;
    }
    return slot;
}
uint32_t guest_env(JNIEnv* real) {
    if(!real)return 0;
    thread_local JNIEnv* last=nullptr;thread_local uint32_t guest=0;
    if(real!=last){guest=guest_of<GuestEnv>(real,&env_table);last=real;}
    return guest;
}
uint32_t guest_vm(JavaVM* real){return real?guest_of<GuestVm>(real,&vm_table):0;}
JNIEnv* env_of(uint32_t guest){return guest?reinterpret_cast<const GuestEnv*>(static_cast<uintptr_t>(guest))->real:nullptr;}
JavaVM* vm_of(uint32_t guest){return guest?reinterpret_cast<const GuestVm*>(static_cast<uintptr_t>(guest))->real:nullptr;}

// The library's own heap.
uint32_t allocate(size_t size) {
    static const uint32_t function=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(AndroDosAppLibcSymbol("malloc")));
    return size<0x80000000u?adr_arm32::call(function,size?size:1):0;
}
void release(uint32_t memory) {
    static const uint32_t function=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(AndroDosAppLibcSymbol("free")));
    if(memory)adr_arm32::call(function,memory);
}
template <class T=void> T* low(uint32_t address){return reinterpret_cast<T*>(static_cast<uintptr_t>(address));}

// ---- any function of the table, by its type
template <class T> T take(Arguments& in) {
    if constexpr(std::is_convertible_v<T,jobject> && std::is_pointer_v<T>)return static_cast<T>(reference(in.word()));
    else if constexpr(std::is_same_v<T,jmethodID> || std::is_same_v<T,jfieldID>)return reinterpret_cast<T>(adr_arm32::object_of(in.word()));
    else if constexpr(std::is_pointer_v<T>)return reinterpret_cast<T>(low(in.word()));
    else if constexpr(sizeof(T)==8){const uint64_t v=in.pair();T t;std::memcpy(&t,&v,8);return t;}
    else if constexpr(std::is_same_v<T,jfloat>){const uint32_t v=in.word();T t;std::memcpy(&t,&v,4);return t;}
    else return static_cast<T>(in.word());
}
template <class T> void give(State& s,T value) {
    if constexpr(std::is_convertible_v<T,jobject> && std::is_pointer_v<T>)adr_arm32::set_result(s,local_token(value));
    else if constexpr(std::is_same_v<T,jmethodID> || std::is_same_v<T,jfieldID>)adr_arm32::set_result(s,adr_arm32::handle_of(value));
    else if constexpr(std::is_same_v<T,jfloat>){uint32_t v;std::memcpy(&v,&value,4);adr_arm32::set_result(s,v);}
    else if constexpr(sizeof(T)==8 && !std::is_pointer_v<T>){uint64_t v;std::memcpy(&v,&value,8);adr_arm32::set_result64(s,v);}
    else if constexpr(!std::is_pointer_v<T>)adr_arm32::set_result(s,static_cast<uint32_t>(static_cast<int32_t>(value)));  // jboolean and jchar are unsigned, the rest signed
    else static_assert(sizeof(T)==0,"a function that returns a pointer needs one of its own below");
}
template <auto Member> struct Slot;
template <class R,class... A,R (*JNINativeInterface::*Member)(JNIEnv*,A...)> struct Slot<Member> {
    static void run(State& s,uint64_t) {
        Arguments in(s);JNIEnv* env=env_of(in.word());
        std::tuple<A...> values{take<A>(in)...};  // in order, as braces are
        const auto function=env->functions->*Member;
        if constexpr(std::is_void_v<R>)std::apply([&](A... a){function(env,a...);},values);
        else give<R>(s,std::apply([&](A... a){return function(env,a...);},values));
    }
};

// ---- calls with a variable number of arguments, by the method's parameters
struct Words {  // the arguments after the named ones: r3 and the stack, or what a va_list points at
    const State* s;uint32_t next;
    uint32_t word(){const uint32_t n=next++;if(!s)return low<const uint32_t>(n*4)[0];return n<4?s->r[n]:low<const uint32_t>(s->r[13])[n-4];}
    uint64_t pair(){next+=next&1;const uint64_t l=word();return l|(static_cast<uint64_t>(word())<<32);}
};
std::vector<jvalue> values_of(const std::string& kinds,Words in) {
    std::vector<jvalue> values(kinds.size()+1);
    for(size_t i=0;i<kinds.size();++i) {
        jvalue& v=values[i];v.j=0;
        switch(kinds[i]) {
        case 'Z':v.z=static_cast<jboolean>(in.word());break;case 'B':v.b=static_cast<jbyte>(in.word());break;
        case 'C':v.c=static_cast<jchar>(in.word());break;case 'S':v.s=static_cast<jshort>(in.word());break;
        case 'I':v.i=static_cast<jint>(in.word());break;case 'J':v.j=static_cast<jlong>(in.pair());break;
        case 'F':{const uint64_t raw=in.pair();double d;std::memcpy(&d,&raw,8);v.f=static_cast<jfloat>(d);break;}  // promoted
        case 'D':{const uint64_t raw=in.pair();std::memcpy(&v.d,&raw,8);break;}
        default:v.l=reference(in.word());
        }
    }
    return values;
}
std::vector<jvalue> values_of(const std::string& kinds,const jvalue* user) {
    std::vector<jvalue> values(kinds.size()+1);
    for(size_t i=0;i<kinds.size();++i){values[i]=user[i];if(kinds[i]=='L'){uint32_t token;std::memcpy(&token,user+i,4);values[i].l=reference(token);}}
    return values;
}
void call_method(State& s,uint64_t slot) {
    constexpr size_t instance=env_slot(offsetof(JNINativeInterface,CallObjectMethod)),nonvirtual=env_slot(offsetof(JNINativeInterface,CallNonvirtualObjectMethod)),
        statics=env_slot(offsetof(JNINativeInterface,CallStaticObjectMethod)),construct=env_slot(offsetof(JNINativeInterface,NewObject));
    const bool is_new=slot>=construct && slot<construct+3,is_static=slot>=statics && slot<statics+30,is_nonvirtual=slot>=nonvirtual && slot<nonvirtual+30;
    const size_t base=is_new?construct:is_static?statics:is_nonvirtual?nonvirtual:instance,type=(slot-base)/3,form=(slot-base)%3;
    JNIEnv* e=env_of(s.r[0]);Arguments in(s);in.word();
    const jobject object=reference(in.word());const jclass clazz=is_nonvirtual?static_cast<jclass>(reference(in.word())):static_cast<jclass>(object);
    const auto method=reinterpret_cast<jmethodID>(adr_arm32::object_of(in.word()));const uint32_t named=is_nonvirtual?4:3;
    std::string kinds;
    if(is_new || is_static || is_nonvirtual)kinds=parameter_kinds(e,clazz,method,is_static);
    else {jclass c=e->GetObjectClass(object);kinds=parameter_kinds(e,c,method,false);e->DeleteLocalRef(c);}
    const auto values=form==0?values_of(kinds,Words{&s,named}):form==1?values_of(kinds,Words{nullptr,in.word()/4}):values_of(kinds,low<const jvalue>(in.word()));
    const jvalue* p=values.data();
    if(is_new){give<jobject>(s,e->NewObjectA(clazz,method,p));return;}
#define ADR_ARM32_CALL(Type) (is_static?e->CallStatic##Type##MethodA(clazz,method,p):is_nonvirtual?e->CallNonvirtual##Type##MethodA(object,clazz,method,p):e->Call##Type##MethodA(object,method,p))
    switch(type) {
    case 0:give(s,ADR_ARM32_CALL(Object));break;case 1:give(s,ADR_ARM32_CALL(Boolean));break;case 2:give(s,ADR_ARM32_CALL(Byte));break;
    case 3:give(s,ADR_ARM32_CALL(Char));break;case 4:give(s,ADR_ARM32_CALL(Short));break;case 5:give(s,ADR_ARM32_CALL(Int));break;
    case 6:give(s,ADR_ARM32_CALL(Long));break;case 7:give(s,ADR_ARM32_CALL(Float));break;case 8:give(s,ADR_ARM32_CALL(Double));break;
    default:ADR_ARM32_CALL(Void);break;
    }
#undef ADR_ARM32_CALL
}

// ---- memory that ART hands out
struct Copy {void* host;size_t bytes;};
std::mutex copies_lock;std::unordered_map<uint32_t,Copy> copies;
// What the library gets for ART's memory; kept: ART's own is still in use until the release.
uint32_t lend(const void* host,size_t bytes,bool kept) {
    const uint32_t memory=allocate(bytes);if(!memory)return 0;
    std::memcpy(low(memory),host,bytes);
    std::lock_guard<std::mutex> guard(copies_lock);copies[memory]={kept?const_cast<void*>(host):nullptr,bytes};return memory;
}
bool fits(const void* p){return reinterpret_cast<uintptr_t>(p)<adr_arm32::kTop;}
void out_of_memory(JNIEnv* e){if(jclass c=e->FindClass("java/lang/OutOfMemoryError")){e->ThrowNew(c,"no memory below 4 GB for 32-bit code");e->DeleteLocalRef(c);}}
template <auto Get,auto Release,class Char> void get_characters(State& s,uint64_t) {
    Arguments in(s);JNIEnv* e=env_of(in.word());const auto string=static_cast<jstring>(reference(in.word()));auto* is_copy=in.pointer<jboolean>();
    const Char* host=(e->functions->*Get)(e,string,is_copy);
    if(!host || fits(host)){adr_arm32::set_result(s,static_cast<uint32_t>(reinterpret_cast<uintptr_t>(host)));return;}
    size_t bytes;if constexpr(sizeof(Char)==1)bytes=std::strlen(host)+1;else bytes=static_cast<size_t>(e->GetStringLength(string))*2+2;
    const uint32_t memory=lend(host,bytes-(sizeof(Char)==2?2:0),false);
    (e->functions->*Release)(e,string,host);
    if(!memory)out_of_memory(e);else if(is_copy)*is_copy=JNI_TRUE;
    adr_arm32::set_result(s,memory);
}
template <auto Release,class Char> void release_characters(State& s,uint64_t) {
    Arguments in(s);JNIEnv* e=env_of(in.word());const auto string=static_cast<jstring>(reference(in.word()));const uint32_t memory=in.word();bool ours;
    {std::lock_guard<std::mutex> guard(copies_lock);ours=copies.erase(memory)!=0;}
    if(ours)release(memory);else (e->functions->*Release)(e,string,low<const Char>(memory));
}
size_t element_bytes(JNIEnv* e,jarray array) {  // of a primitive array of any type
    static const std::pair<const char*,size_t> types[]={{"[B",1},{"[Z",1},{"[C",2},{"[S",2},{"[I",4},{"[F",4},{"[J",8},{"[D",8}};
    size_t found=8;
    for(const auto& t:types)if(jclass c=e->FindClass(t.first)){const bool is=e->IsInstanceOf(array,c);e->DeleteLocalRef(c);if(is){found=t.second;break;}}
    return found;
}
template <auto Get,auto Release,size_t Size> void get_elements(State& s,uint64_t) {
    Arguments in(s);JNIEnv* e=env_of(in.word());const jobject array=reference(in.word());auto* is_copy=in.pointer<jboolean>();
    using Array=std::conditional_t<Size==0,jarray,jarray>;
    const size_t bytes=[&]{if(!array)return size_t{0};const size_t size=Size?Size:element_bytes(e,static_cast<Array>(array));return size*static_cast<size_t>(e->GetArrayLength(static_cast<Array>(array)));}();
    void* host=reinterpret_cast<void* (*)(JNIEnv*,jobject,jboolean*)>(e->functions->*Get)(e,array,is_copy);
    if(!host || fits(host)){adr_arm32::set_result(s,static_cast<uint32_t>(reinterpret_cast<uintptr_t>(host)));return;}
    const uint32_t memory=lend(host,bytes,true);
    if(!memory){reinterpret_cast<void (*)(JNIEnv*,jobject,void*,jint)>(e->functions->*Release)(e,array,host,JNI_ABORT);out_of_memory(e);}
    else if(is_copy)*is_copy=JNI_TRUE;
    adr_arm32::set_result(s,memory);
}
template <auto Release> void release_elements(State& s,uint64_t) {
    Arguments in(s);JNIEnv* e=env_of(in.word());const jobject array=reference(in.word());const uint32_t memory=in.word();const auto mode=static_cast<jint>(in.word());
    const auto done=reinterpret_cast<void (*)(JNIEnv*,jobject,void*,jint)>(e->functions->*Release);Copy copy{nullptr,0};bool ours=false;
    {std::lock_guard<std::mutex> guard(copies_lock);const auto it=copies.find(memory);if(it!=copies.end()){ours=true;copy=it->second;if(mode!=JNI_COMMIT)copies.erase(it);}}
    if(!ours){done(e,array,low(memory),mode);return;}
    if(mode!=JNI_ABORT)std::memcpy(copy.host,low(memory),copy.bytes);
    done(e,array,copy.host,mode);
    if(mode!=JNI_COMMIT)release(memory);
}

// ---- the rest
void new_global(State& s,uint64_t kind){Arguments in(s);JNIEnv* e=env_of(in.word());const jobject o=reference(in.word());adr_arm32::set_result(s,global_token(kind==kWeak?e->NewWeakGlobalRef(o):e->NewGlobalRef(o),static_cast<uint32_t>(kind)));}
void delete_reference(State& s,uint64_t kind) {
    Arguments in(s);JNIEnv* e=env_of(in.word());const uint32_t token=in.word();if(!token)return;
    if((token&3)!=kind){adr_bionic::log_line("ANDRODOS_ARM JNI reference 0x%x deleted as one of another kind",token);return;}
    const jobject ref=reference(token,true);if(!ref)return;
    if(kind==kLocal)e->DeleteLocalRef(ref);else if(kind==kGlobal)e->DeleteGlobalRef(ref);else e->DeleteWeakGlobalRef(ref);
}
void push_frame(State& s,uint64_t) {
    Arguments in(s);JNIEnv* e=env_of(in.word());const jint r=e->PushLocalFrame(static_cast<jint>(in.word()));
    if(r==JNI_OK){Locals& l=locals();l.frames.push_back(l.base);l.base=static_cast<uint32_t>(l.refs.size());l.frames.push_back(l.base);}
    adr_arm32::set_result(s,static_cast<uint32_t>(r));
}
void pop_frame(State& s,uint64_t) {
    Arguments in(s);JNIEnv* e=env_of(in.word());const jobject kept=e->PopLocalFrame(reference(in.word()));Locals& l=locals();
    if(l.frames.size()>=2){l.refs.resize(std::min<size_t>(l.refs.size(),l.frames.back()));l.frames.pop_back();l.base=l.frames.back();l.frames.pop_back();}
    adr_arm32::set_result(s,local_token(kept));
}
void register_natives(State& s,uint64_t) {
    struct Method32 {uint32_t name,signature,function;};
    Arguments in(s);JNIEnv* e=env_of(in.word());const auto c=static_cast<jclass>(reference(in.word()));const auto* user=in.pointer<const Method32>();const auto count=static_cast<jint>(in.word());
    if(count<0 || (count && !user)){adr_arm32::set_result(s,static_cast<uint32_t>(JNI_ERR));return;}
    std::vector<JNINativeMethod> methods;for(jint i=0;i<count;++i)methods.push_back({low<const char>(user[i].name),low<const char>(user[i].signature),low(user[i].function)});
    adr_arm32::set_result(s,static_cast<uint32_t>(e->RegisterNatives(c,methods.data(),count)));
}
void get_java_vm(State& s,uint64_t) {
    Arguments in(s);JNIEnv* e=env_of(in.word());auto* out=in.pointer<uint32_t>();JavaVM* vm=nullptr;const jint r=e->GetJavaVM(&vm);
    if(out)*out=r==JNI_OK?guest_vm(vm):0;adr_arm32::set_result(s,static_cast<uint32_t>(r));
}
void get_direct_buffer(State& s,uint64_t) {
    Arguments in(s);JNIEnv* e=env_of(in.word());void* p=e->GetDirectBufferAddress(reference(in.word()));
    if(!fits(p)){adr_bionic::log_line("ANDRODOS_ARM a direct buffer lies above 4 GB: the library gets no address");p=nullptr;}
    adr_arm32::set_result(s,static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p)));
}
void no_function(State&,uint64_t slot){adr_bionic::log_line("ANDRODOS_ARM a call of the JNI table's reserved entry %llu",static_cast<unsigned long long>(slot));adr_bionic::fatal("ANDRODOS_ARM a reserved JNI function");}
uint32_t* new_table(size_t count) {
    auto* t=static_cast<uint32_t*>(adr_arm32::low_reserve(65536,MEM_COMMIT,PAGE_READWRITE));if(!t)adr_bionic::fatal("ANDRODOS_ARM no memory below 4 GB for the JNI table");
    for(size_t i=0;i<count;++i)t[i]=0;
    return t;
}
uint32_t env_table() {
    static const uint32_t table=[] {
        constexpr size_t slots=sizeof(JNINativeInterface)/sizeof(void*);uint32_t* t=new_table(slots);
        const auto set=[&](size_t slot,adr_arm32::Handler handler,uint64_t data=0){t[slot]=adr_arm32::guest_function(handler,data);};
        for(size_t i=0;i<slots;++i)if(i<4)t[i]=0;else set(i,&no_function,i);
#define ADR_AT(member) env_slot(offsetof(JNINativeInterface,member))
#define ADR_PLAIN(member) set(ADR_AT(member),&Slot<&JNINativeInterface::member>::run);
        ADR_PLAIN(GetVersion) ADR_PLAIN(DefineClass) ADR_PLAIN(FindClass) ADR_PLAIN(FromReflectedMethod) ADR_PLAIN(FromReflectedField) ADR_PLAIN(ToReflectedMethod)
        ADR_PLAIN(GetSuperclass) ADR_PLAIN(IsAssignableFrom) ADR_PLAIN(ToReflectedField) ADR_PLAIN(Throw) ADR_PLAIN(ThrowNew) ADR_PLAIN(ExceptionOccurred)
        ADR_PLAIN(ExceptionDescribe) ADR_PLAIN(ExceptionClear) ADR_PLAIN(FatalError) ADR_PLAIN(IsSameObject) ADR_PLAIN(NewLocalRef) ADR_PLAIN(EnsureLocalCapacity)
        ADR_PLAIN(AllocObject) ADR_PLAIN(GetObjectClass) ADR_PLAIN(IsInstanceOf) ADR_PLAIN(GetMethodID) ADR_PLAIN(GetFieldID) ADR_PLAIN(GetStaticMethodID) ADR_PLAIN(GetStaticFieldID)
        ADR_PLAIN(NewString) ADR_PLAIN(GetStringLength) ADR_PLAIN(NewStringUTF) ADR_PLAIN(GetStringUTFLength) ADR_PLAIN(GetArrayLength) ADR_PLAIN(NewObjectArray)
        ADR_PLAIN(GetObjectArrayElement) ADR_PLAIN(SetObjectArrayElement) ADR_PLAIN(UnregisterNatives) ADR_PLAIN(MonitorEnter) ADR_PLAIN(MonitorExit)
        ADR_PLAIN(GetStringRegion) ADR_PLAIN(GetStringUTFRegion) ADR_PLAIN(ExceptionCheck) ADR_PLAIN(NewDirectByteBuffer) ADR_PLAIN(GetDirectBufferCapacity) ADR_PLAIN(GetObjectRefType)
        ADR_PLAIN(GetObjectField) ADR_PLAIN(SetObjectField) ADR_PLAIN(GetStaticObjectField) ADR_PLAIN(SetStaticObjectField)
#define ADR_PRIMITIVE(Type,size) ADR_PLAIN(Get##Type##Field) ADR_PLAIN(Set##Type##Field) ADR_PLAIN(GetStatic##Type##Field) ADR_PLAIN(SetStatic##Type##Field) \
        ADR_PLAIN(New##Type##Array) ADR_PLAIN(Get##Type##ArrayRegion) ADR_PLAIN(Set##Type##ArrayRegion) \
        set(ADR_AT(Get##Type##ArrayElements),&get_elements<&JNINativeInterface::Get##Type##ArrayElements,&JNINativeInterface::Release##Type##ArrayElements,size>); \
        set(ADR_AT(Release##Type##ArrayElements),&release_elements<&JNINativeInterface::Release##Type##ArrayElements>);
        ADR_PRIMITIVE(Boolean,1) ADR_PRIMITIVE(Byte,1) ADR_PRIMITIVE(Char,2) ADR_PRIMITIVE(Short,2) ADR_PRIMITIVE(Int,4) ADR_PRIMITIVE(Long,8) ADR_PRIMITIVE(Float,4) ADR_PRIMITIVE(Double,8)
#undef ADR_PRIMITIVE
        set(ADR_AT(GetPrimitiveArrayCritical),&get_elements<&JNINativeInterface::GetPrimitiveArrayCritical,&JNINativeInterface::ReleasePrimitiveArrayCritical,0>);
        set(ADR_AT(ReleasePrimitiveArrayCritical),&release_elements<&JNINativeInterface::ReleasePrimitiveArrayCritical>);
        set(ADR_AT(GetStringChars),&get_characters<&JNINativeInterface::GetStringChars,&JNINativeInterface::ReleaseStringChars,jchar>);
        set(ADR_AT(GetStringCritical),&get_characters<&JNINativeInterface::GetStringCritical,&JNINativeInterface::ReleaseStringCritical,jchar>);
        set(ADR_AT(GetStringUTFChars),&get_characters<&JNINativeInterface::GetStringUTFChars,&JNINativeInterface::ReleaseStringUTFChars,char>);
        set(ADR_AT(ReleaseStringChars),&release_characters<&JNINativeInterface::ReleaseStringChars,jchar>);
        set(ADR_AT(ReleaseStringCritical),&release_characters<&JNINativeInterface::ReleaseStringCritical,jchar>);
        set(ADR_AT(ReleaseStringUTFChars),&release_characters<&JNINativeInterface::ReleaseStringUTFChars,char>);
        set(ADR_AT(NewGlobalRef),&new_global,kGlobal);set(ADR_AT(NewWeakGlobalRef),&new_global,kWeak);
        set(ADR_AT(DeleteGlobalRef),&delete_reference,kGlobal);set(ADR_AT(DeleteWeakGlobalRef),&delete_reference,kWeak);set(ADR_AT(DeleteLocalRef),&delete_reference,kLocal);
        set(ADR_AT(PushLocalFrame),&push_frame);set(ADR_AT(PopLocalFrame),&pop_frame);
        set(ADR_AT(RegisterNatives),&register_natives);set(ADR_AT(GetJavaVM),&get_java_vm);set(ADR_AT(GetDirectBufferAddress),&get_direct_buffer);
        for(size_t family:{ADR_AT(CallObjectMethod),ADR_AT(CallNonvirtualObjectMethod),ADR_AT(CallStaticObjectMethod)})for(size_t i=0;i<30;++i)set(family+i,&call_method,family+i);
        for(size_t i=0;i<3;++i)set(ADR_AT(NewObject)+i,&call_method,ADR_AT(NewObject)+i);
#undef ADR_PLAIN
#undef ADR_AT
        return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(t));
    }();
    return table;
}

// ---- JavaVM
void vm_attach(State& s,uint64_t daemon) {
    struct Attach32 {jint version;uint32_t name,group;};
    Arguments in(s);JavaVM* vm=vm_of(in.word());auto* out=in.pointer<uint32_t>();const auto* user=in.pointer<const Attach32>();
    JavaVMAttachArgs args{};if(user){args.version=user->version;args.name=low<char>(user->name);args.group=reference(user->group);}
    JNIEnv* env=nullptr;const jint r=daemon?vm->AttachCurrentThreadAsDaemon(&env,user?&args:nullptr):vm->AttachCurrentThread(&env,user?&args:nullptr);
    if(out)*out=r==JNI_OK?guest_env(env):0;adr_arm32::set_result(s,static_cast<uint32_t>(r));
}
void vm_detach(State& s,uint64_t) {
    const jint r=vm_of(s.r[0])->DetachCurrentThread();if(r==JNI_OK)locals()=Locals{};
    adr_arm32::set_result(s,static_cast<uint32_t>(r));
}
void vm_get_env(State& s,uint64_t) {
    Arguments in(s);JavaVM* vm=vm_of(in.word());auto* out=in.pointer<uint32_t>();void* env=nullptr;const jint r=vm->GetEnv(&env,static_cast<jint>(in.word()));
    if(out)*out=r==JNI_OK?guest_env(static_cast<JNIEnv*>(env)):0;adr_arm32::set_result(s,static_cast<uint32_t>(r));
}
void vm_destroy(State& s,uint64_t){adr_arm32::set_result(s,static_cast<uint32_t>(vm_of(s.r[0])->DestroyJavaVM()));}
uint32_t vm_table() {
    static const uint32_t table=[] {
        constexpr size_t slots=sizeof(JNIInvokeInterface)/sizeof(void*);uint32_t* t=new_table(slots);
        const auto set=[&](size_t offset,adr_arm32::Handler handler,uint64_t data=0){t[offset/sizeof(void*)]=adr_arm32::guest_function(handler,data);};
        set(offsetof(JNIInvokeInterface,DestroyJavaVM),&vm_destroy);set(offsetof(JNIInvokeInterface,AttachCurrentThread),&vm_attach,0);set(offsetof(JNIInvokeInterface,AttachCurrentThreadAsDaemon),&vm_attach,1);
        set(offsetof(JNIInvokeInterface,DetachCurrentThread),&vm_detach);set(offsetof(JNIInvokeInterface,GetEnv),&vm_get_env);
        return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(t));
    }();
    return table;
}

// ---- a native method called by Java: its references last until it returns
uint64_t enter_method(){Locals& l=locals();const uint64_t before=l.base|(static_cast<uint64_t>(l.frames.size())<<32);l.base=static_cast<uint32_t>(l.refs.size());return before;}
void leave_method(uint64_t before){Locals& l=locals();l.refs.resize(std::min<size_t>(l.refs.size(),l.base));l.base=static_cast<uint32_t>(before);l.frames.resize(std::min<size_t>(l.frames.size(),before>>32));}
void start() {
    adr_arm32::set_references({[](void* ref){return local_token(static_cast<jobject>(ref));},[](uint32_t token){return static_cast<void*>(reference(token));},
        [](void* env){return guest_env(static_cast<JNIEnv*>(env));},[](uint32_t env){return static_cast<void*>(env_of(env));},
        [](void* vm){return guest_vm(static_cast<JavaVM*>(vm));},&enter_method,&leave_method,[](void* host){return guest_interface(host);},[](uint32_t guest){return host_interface(guest);}});
}
}  // namespace jni32
