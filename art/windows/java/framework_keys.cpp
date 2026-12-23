// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.view.KeyCharacterMap natives and KeyEvent key-code labels. The
// original JNI wraps libinput's KeyCharacterMap (which also links libbinder);
// AndroDos implements the same natives with libinput's rules: the .kcm text
// format (type, key blocks, label/number/modifier properties, character
// literals with escapes, none, fallback and replace), behaviors searched
// newest first with matchesMetaState's exact CTRL/ALT/META rule, the default
// number property, getMatch, findKey for getEvents, and overlays. Maps come
// from .kcm text (the host loads the original Virtual.kcm).
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <new>
#include <string>
#include <vector>
#include "framework_parcel.h"

int64_t AndroDosUptimeNanos();
namespace androdos::input {int32_t next_event_id();}

namespace {
#define ADR_KEYCODE_LABELS(...) const char* const kKeyCodeLabels[]={__VA_ARGS__};
#include "keycode_labels.inc"
#undef ADR_KEYCODE_LABELS
constexpr int kKeyCodeCount=static_cast<int>(sizeof(kKeyCodeLabels)/sizeof(kKeyCodeLabels[0]));
int key_code_by_label(const std::string& label) {
    for(int i=0;i<kKeyCodeCount;++i)if(label==kKeyCodeLabels[i])return i;
    return -1;
}
// AMETA_* values.
constexpr int32_t kShift=0x1,kShiftL=0x40,kShiftR=0x80,kAlt=0x2,kAltL=0x10,kAltR=0x20,kCtrl=0x1000,kCtrlL=0x2000,kCtrlR=0x4000,
    kMeta=0x10000,kMetaL=0x20000,kMetaR=0x40000,kSym=0x4,kFunction=0x8,kCapsLock=0x100000,kNumLock=0x200000,kScrollLock=0x400000;
struct Modifier{const char* label;int32_t meta;};
const Modifier kModifiers[]={{"shift",kShift},{"lshift",kShiftL},{"rshift",kShiftR},{"alt",kAlt},{"lalt",kAltL},{"ralt",kAltR},
    {"ctrl",kCtrl},{"lctrl",kCtrlL},{"rctrl",kCtrlR},{"meta",kMeta},{"lmeta",kMetaL},{"rmeta",kMetaR},{"sym",kSym},{"fn",kFunction},
    {"capslock",kCapsLock},{"numlock",kNumLock},{"scrolllock",kScrollLock}};
// KeyboardType: NUMERIC 1, PREDICTIVE 2, ALPHA 3, FULL 4, SPECIAL_FUNCTION 5, OVERLAY 6.
enum Type{kUnknown=0,kNumeric=1,kPredictive=2,kAlpha=3,kFull=4,kSpecialFunction=5,kOverlay=6};
struct Behavior{int32_t meta=0;char16_t character=0;int32_t fallback=0,replacement=0;};
struct Key{char16_t label=0,number=0;std::deque<Behavior> behaviors;};
struct Map{int type=kUnknown;std::map<int32_t,Key> keys;};
// The Java object's native peer (NativeKeyCharacterMap): a device id and an
// optional map (an empty map has none).
struct Peer{int32_t device=0;std::unique_ptr<Map> map;};
Peer* peer(jlong value){return reinterpret_cast<Peer*>(static_cast<uintptr_t>(value));}

bool matches_meta(int32_t event,int32_t behavior) {
    if((event&behavior)!=behavior)return false;
    const int32_t exact=kCtrl|kCtrlL|kCtrlR|kAlt|kAltL|kAltR|kMeta|kMetaL|kMetaR;
    int32_t unmatched=event&~behavior&exact;
    if(behavior&kCtrl)unmatched&=~(kCtrlL|kCtrlR);else if(behavior&(kCtrlL|kCtrlR))unmatched&=~kCtrl;
    if(behavior&kAlt)unmatched&=~(kAltL|kAltR);else if(behavior&(kAltL|kAltR))unmatched&=~kAlt;
    if(behavior&kMeta)unmatched&=~(kMetaL|kMetaR);else if(behavior&(kMetaL|kMetaR))unmatched&=~kMeta;
    return !unmatched;
}
const Behavior* behavior_for(const Map& map,int32_t key_code,int32_t meta) {
    auto it=map.keys.find(key_code);if(it==map.keys.end())return nullptr;
    for(const auto& b:it->second.behaviors)if(matches_meta(meta,b.meta))return &b;
    return nullptr;
}

// The .kcm parser (libinput's Parser over its Tokenizer, line by line).
class Parser {
public:
    Parser(Map& map,const std::string& text):map_(map),text_(text){}
    bool parse(bool overlay) {
        size_t start=0;
        while(start<=text_.size()) {
            size_t end=text_.find('\n',start);if(end==std::string::npos)end=text_.size();
            line_=text_.substr(start,end-start);pos_=0;
            skip(" \t\r");
            if(!eol() && peek()!='#') {
                if(state_==kTop) {
                    const auto word=token(" \t\r");
                    if(word=="type"){skip(" \t\r");if(!parse_type())return false;}
                    else if(word=="key"){skip(" \t\r");if(!parse_key())return false;}
                    else if(word=="map")return false;  // scan-code maps only belong to device layouts
                    else return false;
                } else if(!parse_property())return false;
                skip(" \t\r");
                if(!eol() && peek()!='#')return false;
            }
            if(end==text_.size())break;
            start=end+1;
        }
        if(state_!=kTop || map_.type==kUnknown)return false;
        return overlay?map_.type==kOverlay:map_.type!=kOverlay;
    }
private:
    enum{kTop,kKey};
    Map& map_;const std::string& text_;std::string line_;size_t pos_=0;int state_=kTop;int32_t key_=0;
    bool eol() const {return pos_>=line_.size();}
    char peek() const {return eol()?'\0':line_[pos_];}
    char next(){return eol()?'\0':line_[pos_++];}
    void skip(const char* set){while(!eol() && std::strchr(set,line_[pos_]))++pos_;}
    std::string token(const char* delimiters) {
        const size_t begin=pos_;while(!eol() && !std::strchr(delimiters,line_[pos_]))++pos_;
        return line_.substr(begin,pos_-begin);
    }
    bool parse_type() {
        if(map_.type!=kUnknown)return false;
        const auto word=token(" \t\r");
        if(word=="NUMERIC")map_.type=kNumeric;else if(word=="PREDICTIVE")map_.type=kPredictive;
        else if(word=="ALPHA")map_.type=kAlpha;else if(word=="FULL")map_.type=kFull;
        else if(word=="SPECIAL_FUNCTION")map_.type=kSpecialFunction;else if(word=="OVERLAY")map_.type=kOverlay;
        else return false;
        return true;
    }
    bool parse_key() {
        const auto label=token(" \t\r");const int code=key_code_by_label(label);
        if(code<0 || map_.keys.count(code))return false;
        skip(" \t\r");
        if(next()!='{')return false;
        key_=code;map_.keys[code]=Key{};state_=kKey;return true;
    }
    bool parse_modifier(const std::string& word,int32_t& meta) {
        if(word=="base"){meta=0;return true;}
        int32_t combined=0;size_t begin=0;
        for(;;) {
            const size_t plus=word.find('+',begin);
            const auto part=word.substr(begin,plus==std::string::npos?std::string::npos:plus-begin);
            int32_t value=0;for(const auto& m:kModifiers)if(part==m.label){value=m.meta;break;}
            if(!value || (combined&value))return false;
            combined|=value;
            if(plus==std::string::npos)break;
            begin=plus+1;
        }
        meta=combined;return true;
    }
    bool parse_literal(char16_t& out) {
        if(next()!='\'')return false;
        char c=next();
        if(c=='\\') {
            c=next();
            if(c=='n')out='\n';else if(c=='t')out='\t';else if(c=='\\')out='\\';else if(c=='\'')out='\'';else if(c=='"')out='"';
            else if(c=='u') {
                out=0;
                for(int i=0;i<4;++i) {
                    c=next();int digit;
                    if(c>='0' && c<='9')digit=c-'0';else if(c>='A' && c<='F')digit=c-'A'+10;else if(c>='a' && c<='f')digit=c-'a'+10;else return false;
                    out=static_cast<char16_t>((out<<4)|digit);
                }
            } else return false;
        } else if(c>=32 && c<=126 && c!='\'')out=static_cast<char16_t>(c);
        else return false;
        if(next()!='\'')return false;
        return token(" \t\r").empty();
    }
    bool parse_property() {
        Key& key=map_.keys[key_];
        auto word=token(" \t\r,:");
        if(word=="}") {
            state_=kTop;
            if(!key.number) {  // default number property
                char16_t digit=0,symbol=0;
                for(const auto& b:key.behaviors) {
                    const char16_t ch=b.character;
                    if(ch>='0' && ch<='9')digit=ch;
                    else if(ch>0 && ch<128 && std::strchr("()#*-+,.':;/",static_cast<char>(ch)))symbol=ch;
                }
                key.number=digit?digit:symbol;
            }
            return true;
        }
        enum Kind{kLabel,kNumber,kMetaProperty};
        std::vector<std::pair<Kind,int32_t>> properties;
        for(;;) {
            if(word=="label")properties.emplace_back(kLabel,0);
            else if(word=="number")properties.emplace_back(kNumber,0);
            else {int32_t meta;if(!parse_modifier(word,meta))return false;properties.emplace_back(kMetaProperty,meta);}
            skip(" \t\r");
            if(eol())return false;
            const char c=next();
            if(c==':')break;
            if(c!=',')return false;
            skip(" \t\r");word=token(" \t\r,:");
        }
        skip(" \t\r");
        Behavior behavior;bool character=false,fallback=false,replacement=false;
        do {
            if(peek()=='\'') {
                char16_t ch;if(!parse_literal(ch) || !ch || character || replacement)return false;
                behavior.character=ch;character=true;
            } else {
                const auto action=token(" \t\r");
                if(action=="none"){if(character || replacement)return false;character=true;}
                else if(action=="fallback" || action=="replace") {
                    skip(" \t\r");const int code=key_code_by_label(token(" \t\r"));
                    if(code<0 || fallback || replacement)return false;
                    if(action=="fallback"){behavior.fallback=code;fallback=true;}
                    else {if(character)return false;behavior.replacement=code;replacement=true;}
                } else return false;
            }
            skip(" \t\r");
        } while(!eol() && peek()!='#');
        for(const auto& [kind,meta]:properties) {
            if(kind==kLabel){if(key.label)return false;key.label=behavior.character;}
            else if(kind==kNumber){if(key.number)return false;key.number=behavior.character;}
            else {
                for(const auto& b:key.behaviors)if(b.meta==meta)return false;
                Behavior added=behavior;added.meta=meta;key.behaviors.push_front(added);
            }
        }
        return true;
    }
};

std::string utf8(JNIEnv* env,jstring text) {
    std::string result;if(!text)return result;
    const char* chars=env->GetStringUTFChars(text,nullptr);if(!chars)return result;
    result=chars;env->ReleaseStringUTFChars(text,chars);return result;
}
jclass map_class=nullptr;jmethodID map_ctor=nullptr;jclass key_event_class=nullptr;jmethodID key_event_obtain=nullptr;
jfieldID fallback_key_code=nullptr,fallback_meta=nullptr;
jobject new_java_map(JNIEnv* env,int32_t device,std::unique_ptr<Map> map) {
    auto* p=new(std::nothrow) Peer{device,std::move(map)};
    if(!p){jclass e=env->FindClass("java/lang/OutOfMemoryError");if(e)env->ThrowNew(e,"KeyCharacterMap");return nullptr;}
    auto object=env->NewObject(map_class,map_ctor,static_cast<jlong>(reinterpret_cast<uintptr_t>(p)));
    if(!object)delete p;
    return object;
}
jobject obtain_empty(JNIEnv* env,jclass,jint device){return new_java_map(env,device,nullptr);}
void dispose(JNIEnv*,jclass,jlong ptr){delete peer(ptr);}
jchar get_character(JNIEnv*,jclass,jlong ptr,jint key_code,jint meta) {
    auto* p=peer(ptr);if(!p || !p->map)return 0;
    const auto* b=behavior_for(*p->map,key_code,meta);return b?b->character:0;
}
jboolean get_fallback(JNIEnv* env,jclass,jlong ptr,jint key_code,jint meta,jobject out) {
    auto* p=peer(ptr);if(!p || !p->map)return JNI_FALSE;
    const auto* b=behavior_for(*p->map,key_code,meta);
    const bool found=b && b->fallback;
    env->SetIntField(out,fallback_key_code,found?b->fallback:0);
    env->SetIntField(out,fallback_meta,found?(meta&~b->meta):0);
    return found?JNI_TRUE:JNI_FALSE;
}
jchar get_number(JNIEnv*,jclass,jlong ptr,jint key_code) {
    auto* p=peer(ptr);if(!p || !p->map)return 0;
    auto it=p->map->keys.find(key_code);return it!=p->map->keys.end()?it->second.number:0;
}
jchar get_display_label(JNIEnv*,jclass,jlong ptr,jint key_code) {
    auto* p=peer(ptr);if(!p || !p->map)return 0;
    auto it=p->map->keys.find(key_code);return it!=p->map->keys.end()?it->second.label:0;
}
jchar get_match(JNIEnv* env,jclass,jlong ptr,jint key_code,jcharArray chars,jint meta) {
    auto* p=peer(ptr);if(!p || !p->map || !chars)return 0;
    auto it=p->map->keys.find(key_code);if(it==p->map->keys.end())return 0;
    const jsize n=env->GetArrayLength(chars);std::vector<jchar> wanted(static_cast<size_t>(n));
    if(n)env->GetCharArrayRegion(chars,0,n,wanted.data());
    jchar result=0;
    for(const auto& b:it->second.behaviors) {
        if(!b.character)continue;
        for(auto c:wanted)if(b.character==c) {
            result=c;
            if((b.meta&meta)==b.meta)return result;
            break;
        }
    }
    return result;
}
jint get_keyboard_type(JNIEnv*,jclass,jlong ptr){auto* p=peer(ptr);return p && p->map?p->map->type:0;}
jint get_mapped_key(JNIEnv*,jclass,jlong,jint key_code){return key_code;}  // no key remapping
jboolean equals(JNIEnv*,jclass,jlong a,jlong b) {
    auto* x=peer(a);auto* y=peer(b);
    if(!x || !y || !x->map || !y->map)return (x && x->map)==(y && y->map)?JNI_TRUE:JNI_FALSE;
    if(x->map->type!=y->map->type || x->map->keys.size()!=y->map->keys.size())return JNI_FALSE;
    for(const auto& [code,key]:x->map->keys) {
        auto it=y->map->keys.find(code);if(it==y->map->keys.end())return JNI_FALSE;
        const auto& other=it->second;
        if(key.label!=other.label || key.number!=other.number || key.behaviors.size()!=other.behaviors.size())return JNI_FALSE;
        for(size_t i=0;i<key.behaviors.size();++i) {
            const auto& p=key.behaviors[i];const auto& q=other.behaviors[i];
            if(p.meta!=q.meta || p.character!=q.character || p.fallback!=q.fallback || p.replacement!=q.replacement)return JNI_FALSE;
        }
    }
    return JNI_TRUE;
}
// getEvents: for each character the key and the most general meta state that
// produce it (findKey), as a down/up pair. Meta keys are not synthesized.
jobjectArray get_events(JNIEnv* env,jclass,jlong ptr,jcharArray chars) {
    auto* p=peer(ptr);
    if(!p || !p->map)return env->NewObjectArray(0,key_event_class,nullptr);
    const jsize n=env->GetArrayLength(chars);std::vector<jchar> text(static_cast<size_t>(n));
    if(n)env->GetCharArrayRegion(chars,0,n,text.data());
    std::vector<std::pair<int32_t,int32_t>> keys;
    for(auto ch:text) {
        bool found=false;
        for(const auto& [code,key]:p->map->keys) {
            const Behavior* last=nullptr;
            for(const auto& b:key.behaviors)if(b.character==ch)last=&b;
            if(last){keys.emplace_back(code,last->meta);found=true;break;}
        }
        if(!ch || !found)return nullptr;
    }
    auto result=env->NewObjectArray(static_cast<jsize>(keys.size()*2),key_event_class,nullptr);if(!result)return nullptr;
    const jlong now=AndroDosUptimeNanos();jsize index=0;
    for(const auto& [code,meta]:keys)for(int action=0;action<2;++action) {
        auto event=env->CallStaticObjectMethod(key_event_class,key_event_obtain,androdos::input::next_event_id(),now,now,action,code,0,meta,
            p->device,0,0,0x101,0,static_cast<jbyteArray>(nullptr),static_cast<jstring>(nullptr));
        if(!event)return nullptr;
        env->SetObjectArrayElement(result,index++,event);env->DeleteLocalRef(event);
    }
    return result;
}
// Applies an overlay layout (type OVERLAY) over the map: its keys replace the base keys.
void apply_overlay(JNIEnv* env,jclass,jlong ptr,jstring,jstring contents) {
    auto* p=peer(ptr);if(!p)return;
    const auto text=utf8(env,contents);Map overlay;
    if(!Parser(overlay,text).parse(true)){jclass e=env->FindClass("java/lang/IllegalArgumentException");if(e)env->ThrowNew(e,"Invalid key layout overlay");return;}
    if(!p->map){p->map=std::make_unique<Map>();p->map->type=kFull;}
    for(auto& [code,key]:overlay.keys)p->map->keys[code]=key;
}
// Parcels: the device, and its map as numbers (the byte layout is this engine's).
void write_map(JNIEnv* env,jclass,jlong ptr,jobject parcel) {
    androdos_parcel::Data data(env,parcel);if(!data)return;
    const auto* p=peer(ptr);const Map* map=p?p->map.get():nullptr;
    const int32_t head[]={p?p->device:0,map?1:0,map?map->type:0,map?static_cast<int32_t>(map->keys.size()):0};data.write(head);
    if(map)for(const auto& [code,key]:map->keys) {
        const int32_t numbers[]={code,key.label,key.number,static_cast<int32_t>(key.behaviors.size())};data.write(numbers);
        for(const auto& b:key.behaviors){const int32_t values[]={b.meta,b.character,b.fallback,b.replacement};data.write(values);}
    }
}
jlong read_map(JNIEnv* env,jclass,jobject parcel) {
    androdos_parcel::Data data(env,parcel);int32_t head[4]{};if(!data || !data.read(head))return 0;
    auto p=std::make_unique<Peer>();p->device=head[0];
    if(head[1]) {
        p->map=std::make_unique<Map>();p->map->type=head[2];
        for(int32_t i=0;i<head[3];++i) {
            int32_t numbers[4]{};if(!data.read(numbers))return 0;
            auto& key=p->map->keys[numbers[0]];key.label=static_cast<char16_t>(numbers[1]);key.number=static_cast<char16_t>(numbers[2]);
            for(int32_t j=0;j<numbers[3];++j) {
                int32_t values[4]{};if(!data.read(values))return 0;
                key.behaviors.push_back({values[0],static_cast<char16_t>(values[1]),values[2],values[3]});
            }
        }
    }
    return static_cast<jlong>(reinterpret_cast<uintptr_t>(p.release()));
}
JNINativeMethod map_methods[]={
    MAKE_JNI_NATIVE_METHOD("nativeWriteToParcel","(JLandroid/os/Parcel;)V",write_map),
    MAKE_JNI_NATIVE_METHOD("nativeReadFromParcel","(Landroid/os/Parcel;)J",read_map),
    MAKE_JNI_NATIVE_METHOD("nativeObtainEmptyKeyCharacterMap","(I)Landroid/view/KeyCharacterMap;",obtain_empty),
    MAKE_JNI_NATIVE_METHOD("nativeDispose","(J)V",dispose),
    MAKE_JNI_NATIVE_METHOD("nativeGetCharacter","(JII)C",get_character),
    MAKE_JNI_NATIVE_METHOD("nativeGetFallbackAction","(JIILandroid/view/KeyCharacterMap$FallbackAction;)Z",get_fallback),
    MAKE_JNI_NATIVE_METHOD("nativeGetNumber","(JI)C",get_number),
    MAKE_JNI_NATIVE_METHOD("nativeGetMatch","(JI[CI)C",get_match),
    MAKE_JNI_NATIVE_METHOD("nativeGetDisplayLabel","(JI)C",get_display_label),
    MAKE_JNI_NATIVE_METHOD("nativeGetKeyboardType","(J)I",get_keyboard_type),
    MAKE_JNI_NATIVE_METHOD("nativeGetMappedKey","(JI)I",get_mapped_key),
    MAKE_JNI_NATIVE_METHOD("nativeEquals","(JJ)Z",equals),
    MAKE_JNI_NATIVE_METHOD("nativeGetEvents","(J[C)[Landroid/view/KeyEvent;",get_events),
    MAKE_JNI_NATIVE_METHOD("nativeApplyOverlay","(JLjava/lang/String;Ljava/lang/String;)V",apply_overlay)
};
// com.androdos.host.HostKeyboard.load: a key character map from .kcm text
// (a base layout), for the host's virtual keyboard device.
jobject host_load(JNIEnv* env,jclass,jint device,jstring contents) {
    auto map=std::make_unique<Map>();
    if(!Parser(*map,utf8(env,contents)).parse(false)){jclass e=env->FindClass("java/lang/IllegalArgumentException");if(e)env->ThrowNew(e,"Invalid key character map");return nullptr;}
    return new_java_map(env,device,std::move(map));
}
JNINativeMethod host_methods[]={MAKE_JNI_NATIVE_METHOD("load","(ILjava/lang/String;)Landroid/view/KeyCharacterMap;",host_load)};
jclass global(JNIEnv* env,const char* name) {
    auto local=env->FindClass(name);if(!local)return nullptr;
    auto g=static_cast<jclass>(env->NewGlobalRef(local));env->DeleteLocalRef(local);return g;
}
}

// KeyEvent.keyCodeToString/keyCodeFromString labels (framework_motion.cpp).
const char* AndroDosKeyCodeLabel(int32_t code){return code>=0 && code<kKeyCodeCount?kKeyCodeLabels[code]:nullptr;}
int32_t AndroDosKeyCodeFromLabel(const char* label){return label?key_code_by_label(label):-1;}

bool AndroDosRegisterFrameworkKeys(JNIEnv* env) {
    map_class=global(env,"android/view/KeyCharacterMap");if(!map_class)return false;
    if(env->RegisterNatives(map_class,map_methods,sizeof(map_methods)/sizeof(map_methods[0]))!=JNI_OK)return false;
    key_event_class=global(env,"android/view/KeyEvent");if(!key_event_class)return false;
    // Method and field lookups initialize their classes; neither depends on
    // natives registered later.
    map_ctor=env->GetMethodID(map_class,"<init>","(J)V");
    key_event_obtain=env->GetStaticMethodID(key_event_class,"obtain","(IJJIIIIIIIII[BLjava/lang/String;)Landroid/view/KeyEvent;");
    auto fallback=env->FindClass("android/view/KeyCharacterMap$FallbackAction");if(!fallback)return false;
    fallback_key_code=env->GetFieldID(fallback,"keyCode","I");fallback_meta=env->GetFieldID(fallback,"metaState","I");
    env->DeleteLocalRef(fallback);
    return map_ctor && key_event_obtain && fallback_key_code && fallback_meta && !env->ExceptionCheck();
}
// Host keyboard natives, registered by the activity host (the host jar).
bool AndroDosRegisterHostKeyboard(JNIEnv* env) {
    auto type=env->FindClass("com/androdos/host/HostKeyboard");if(!type)return false;
    const bool okay=env->RegisterNatives(type,host_methods,1)==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
