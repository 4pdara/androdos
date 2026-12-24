// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// android.renderscript (the library librs_jni of a device) on the processor:
// art/framework/RENDERSCRIPT-HOST.md. Contexts with their messages, elements,
// types, allocations and the script intrinsics. What needs a compiler of
// scripts or a GL surface fails with the exception an app can catch.
// The rules are those of AOSP's frameworks/rs (rsAllocation.cpp,
// rsdAllocation.cpp, rsElement.cpp, rsScriptGroup.cpp ..., Copyright (C) The
// Android Open Source Project, Apache License 2.0); the arithmetic is in
// renderscript_intrinsics.h. Java holds the context's lock around every call
// here but the message thread's and an object's release, and each call has done
// its work when it returns, so there is no queue of commands.
#include <jni.h>
#include <nativehelper/JNIHelp.h>
#include <nativehelper/ScopedLocalRef.h>
#include <nativehelper/ScopedUtfChars.h>
#if defined(ANDRODOS_JAVA_CANVAS)
#include "GraphicsJNI.h"
#include <hwui/Bitmap.h>
#endif
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include "absent_natives.h"
#include "renderscript_intrinsics.h"

namespace {
constexpr char kRuntimeException[] = "android/renderscript/RSRuntimeException";
constexpr char kArgumentException[] = "android/renderscript/RSIllegalArgumentException";
enum : int { kFloat32 = 2, kUnsigned8 = 8, kMatrix4 = 16, kMatrix3 = 17, kMatrix2 = 18, kObjectTypes = 1000 };  // Element.DataType
enum : int { kYuvNv21 = 0x11, kYuv420 = 0x23, kYuvYv12 = 0x32315659 };
enum : int { kUsageShared = 0x80, kUsageIo = 0x20 | 0x40 };
enum : int { kErrorBadScript = 2, kErrorBadValue = 3 };  // below 0x800: Java tells the app's handler, or logs it
enum : int { kMessageNone = 0, kMessageResize = 2, kMessageError = 3, kMessageUser = 4 };  // RenderScript.MessageThread

// ---- Objects. Java's number of one is its address, which is looked up before
// it is used: a number that is not (any more) an object of this context gives null.
struct Context;
enum class Kind { element, type, allocation, sampler, script, kernel_id, invoke_id, field_id, group, closure, group2 };
struct Object {
    Context& context; const Kind kind; int references = 0; std::string name;
    Object(Context& c, Kind k) : context(c), kind(k) {}
    virtual ~Object() = default;
    virtual void release_others() {}  // lets go of the objects it holds
};
struct Message { int type, id; std::vector<uint8_t> data; };
struct Context {
    std::recursive_mutex lock;  // the objects and their counts
    std::unordered_set<Object*> objects;
    bool ending = false;
    std::mutex message_lock;
    std::condition_variable message_added;
    std::deque<Message> messages;
    bool closed = false;

    ~Context() {
        ending = true;  // from here a Ref only forgets
        for (Object* object : objects) object->release_others();
        for (Object* object : objects) delete object;
    }
    void acquire(Object* object) { std::lock_guard hold(lock); ++object->references; }
    void drop(Object* object) {
        std::lock_guard hold(lock);
        if (ending || --object->references > 0) return;
        objects.erase(object);
        delete object;
    }
    void send(int type, int id, const void* data, size_t size) {
        const auto* bytes = static_cast<const uint8_t*>(data);
        { std::lock_guard hold(message_lock); if (!closed) messages.push_back({type, id, std::vector<uint8_t>(bytes, bytes + size)}); }
        message_added.notify_all();
    }
    void error(int code, const char* text) { send(kMessageError, code, text, std::strlen(text) + 1); }
    void close() {
        { std::lock_guard hold(message_lock); closed = true; messages.clear(); }
        message_added.notify_all();
    }
};
template <class T> class Ref {
public:
    Ref() = default;
    Ref(T* object) : object_(object) { if (object_) object_->context.acquire(object_); }
    Ref(const Ref& other) : Ref(other.object_) {}
    Ref(Ref&& other) noexcept : object_(std::exchange(other.object_, nullptr)) {}
    Ref& operator=(Ref other) noexcept { std::swap(object_, other.object_); return *this; }
    ~Ref() { if (object_) object_->context.drop(object_); }
    T* get() const { return object_; }
    T* operator->() const { return object_; }
    explicit operator bool() const { return object_ != nullptr; }
private:
    T* object_ = nullptr;
};

struct Element : Object {
    static constexpr Kind kKind = Kind::element;
    struct Field { Ref<Element> element; std::string name; uint32_t count; size_t offset; };
    int type = 0, data_kind = 0, vec = 1;
    bool normalized = false;
    size_t size = 0;
    std::vector<Field> fields;
    explicit Element(Context& c) : Object(c, kKind) {}
    void release_others() override { fields.clear(); }
};
struct Type : Object {
    static constexpr Kind kKind = Kind::type;
    Ref<Element> element;
    uint32_t x = 0, y = 0, z = 0;
    bool mips = false, faces = false;
    int yuv = 0;
    explicit Type(Context& c) : Object(c, kKind) {}
    void release_others() override { element = {}; }
    int levels() const {
        if (!mips) return 1;
        int count = 1;
        for (uint32_t most = std::max({x, y, z}); most > 1; most >>= 1) ++count;
        return count;
    }
    bool same_size(const Type& other) const { return x == other.x && y == other.y && z == other.z; }
};
struct Level { uint8_t* data = nullptr; size_t stride = 0; uint32_t x = 0, y = 0, z = 0; };
struct Allocation : Object {
    static constexpr Kind kKind = Kind::allocation;
    static constexpr int kLevels = 16;
    Ref<Type> type;
    Ref<Allocation> base;  // of an AllocationAdapter
    Level level[kLevels];
    int levels = 1, usage = 0, mip_control = 0, chroma_step = 1;
    size_t face = 0;             // bytes from one face of a cube to the next
    uint8_t* end = nullptr;      // of the memory
    std::unique_ptr<uint8_t, decltype(&std::free)> memory{nullptr, &std::free};
#if defined(ANDRODOS_JAVA_CANVAS)
    sk_sp<android::Bitmap> bitmap;  // whose pixels these are (USAGE_SHARED)
#endif
    explicit Allocation(Context& c) : Object(c, kKind) {}
    void release_others() override { type = {}; base = {}; }
    size_t cell() const { return type->element->size; }
    uint8_t* at(uint32_t x, uint32_t y, uint32_t z, int l, int f) const {
        const Level& v = level[l];
        return v.data + face * static_cast<size_t>(f) + v.stride * (static_cast<size_t>(z) * std::max(v.y, 1u) + y) + x * cell();
    }
    // Is this box inside level l of face f?
    bool holds(int64_t x, int64_t y, int64_t z, int l, int f, int64_t w, int64_t h, int64_t d) const {
        if (l < 0 || l >= levels || f < 0 || f >= (type->faces || (base && base->type->faces) ? 6 : 1) || x < 0 || y < 0 || z < 0 || w < 0 || h < 0 || d < 0) return false;
        const Level& v = level[l];
        return v.data && x + w <= v.x && y + h <= std::max(v.y, 1u) && z + d <= std::max(v.z, 1u);
    }
};
struct Sampler : Object {
    static constexpr Kind kKind = Kind::sampler;
    int values[5] = {};  // magnify, minify, wrap S, T, R: only a script's rsSample reads them
    float anisotropy = 1;
    explicit Sampler(Context& c) : Object(c, kKind) {}
};
enum : int { kConvolve3 = 1, kColorMatrix = 2, kLut = 3, kConvolve5 = 4, kBlur = 5, kYuvToRgb = 6, kBlend = 7, k3dLut = 8, kHistogram = 9, kResize = 12 };
struct Script : Object {
    static constexpr Kind kKind = Kind::script;
    int intrinsic = 0;
    Ref<Element> element;
    Ref<Allocation> allocation;  // the input, the tables or the histogram, by the intrinsic
    float radius = 5.f;
    float coefficients[25];
    float dot[4] = {0.299f, 0.587f, 0.114f, 0.f};
    adr_rs::Matrix matrix;
    explicit Script(Context& c) : Object(c, kKind) {}
    void release_others() override { element = {}; allocation = {}; }
};
struct ScriptPart : Object {  // Script.KernelID, InvokeID and FieldID
    Ref<Script> script; int slot = 0, signature = 0;
    ScriptPart(Context& c, Kind k) : Object(c, k) {}
    void release_others() override { script = {}; }
};
struct KernelId : ScriptPart { static constexpr Kind kKind = Kind::kernel_id; explicit KernelId(Context& c) : ScriptPart(c, kKind) {} };
struct InvokeId : ScriptPart { static constexpr Kind kKind = Kind::invoke_id; explicit InvokeId(Context& c) : ScriptPart(c, kKind) {} };
struct FieldId : ScriptPart { static constexpr Kind kKind = Kind::field_id; explicit FieldId(Context& c) : ScriptPart(c, kKind) {} };
struct Group : Object {  // ScriptGroup.Builder
    static constexpr Kind kKind = Kind::group;
    struct Link { Ref<KernelId> from, to_kernel; Ref<FieldId> to_field; Ref<Allocation> allocation; };
    struct End { Ref<KernelId> kernel; Ref<Allocation> allocation; };
    std::vector<Ref<KernelId>> kernels;  // in the order to run them
    std::vector<Link> links;
    std::vector<End> inputs, outputs;
    explicit Group(Context& c) : Object(c, kKind) {}
    void release_others() override { kernels.clear(); links.clear(); inputs.clear(); outputs.clear(); }
};
struct Closure : Object {  // ScriptGroup.Builder2
    static constexpr Kind kKind = Kind::closure;
    struct Global { Ref<FieldId> field; Ref<Allocation> allocation; jlong value; int size; };
    Ref<KernelId> kernel;
    Ref<Allocation> result;
    std::vector<Ref<Allocation>> arguments;
    std::vector<Global> globals;
    explicit Closure(Context& c) : Object(c, kKind) {}
    void release_others() override { kernel = {}; result = {}; arguments.clear(); globals.clear(); }
    void set(const Ref<FieldId>& field, jlong value, int size);
};
struct Group2 : Object {
    static constexpr Kind kKind = Kind::group2;
    std::vector<Ref<Closure>> closures;
    explicit Group2(Context& c) : Object(c, kKind) {}
    void release_others() override { closures.clear(); }
};

jlong number(const void* object) { return static_cast<jlong>(reinterpret_cast<uintptr_t>(object)); }
std::mutex contexts_lock;
std::unordered_map<jlong, std::shared_ptr<Context>>& contexts() { static auto* all = new std::unordered_map<jlong, std::shared_ptr<Context>>; return *all; }
std::shared_ptr<Context> context_of(jlong id) {
    std::lock_guard hold(contexts_lock);
    const auto found = contexts().find(id);
    return found == contexts().end() ? nullptr : found->second;
}
template <class T> Ref<T> find(Context& c, jlong id) {
    std::lock_guard hold(c.lock);
    auto* object = reinterpret_cast<Object*>(static_cast<uintptr_t>(id));
    return id && c.objects.contains(object) && object->kind == T::kKind ? Ref<T>(static_cast<T*>(object)) : Ref<T>();
}
template <class T> Ref<T> make(Context& c) {
    std::lock_guard hold(c.lock);
    auto* object = new T(c);
    c.objects.insert(object);
    return Ref<T>(object);
}
// Java's own reference, which rsnObjDestroy gives back.
template <class T> jlong give(const Ref<T>& object) {
    if (!object) return 0;
    object->context.acquire(object.get());
    return number(static_cast<Object*>(object.get()));
}
jlong fail(JNIEnv* env, const char* text) { jniThrowException(env, kRuntimeException, text); return 0; }

// ---- Contexts and their messages.
jlong context_create(JNIEnv*, jobject, jlong, jint, jint, jint) {
    auto context = std::make_shared<Context>();
    const jlong id = number(context.get());
    std::lock_guard hold(contexts_lock);
    contexts().emplace(id, std::move(context));
    return id;
}
void context_destroy(JNIEnv*, jobject, jlong id) {
    std::shared_ptr<Context> context;
    { std::lock_guard hold(contexts_lock); if (auto node = contexts().extract(id)) context = std::move(node.mapped()); }
    if (context) context->close();
}
void context_close(JNIEnv*, jobject, jlong id) { if (auto c = context_of(id)) c->close(); }
// The message thread waits here; the answer is 0 at once when the context ends.
jint peek_message(JNIEnv* env, jobject, jlong id, jintArray header) {
    const auto c = context_of(id);
    jint values[2] = {0, 0}, type = kMessageNone;
    if (c) {
        std::unique_lock hold(c->message_lock);
        c->message_added.wait(hold, [&] { return c->closed || !c->messages.empty(); });
        if (!c->closed) { type = c->messages.front().type; values[0] = c->messages.front().id; values[1] = static_cast<jint>(c->messages.front().data.size()); }
    }
    if (header && env->GetArrayLength(header) >= 2) env->SetIntArrayRegion(header, 0, 2, values);
    return type;
}
bool take_message(Context& c, Message& message) {
    std::lock_guard hold(c.message_lock);
    if (c.messages.empty()) return false;
    message = std::move(c.messages.front());
    c.messages.pop_front();
    return true;
}
jint user_message(JNIEnv* env, jobject, jlong id, jintArray to) {
    const auto c = context_of(id);
    if (!c || !to) return kMessageNone;
    {
        std::lock_guard hold(c->message_lock);
        if (c->messages.empty()) return kMessageNone;
        if (c->messages.front().data.size() > static_cast<size_t>(env->GetArrayLength(to)) * 4) return kMessageResize;
    }
    Message message;
    if (!take_message(*c, message)) return kMessageNone;
    env->SetIntArrayRegion(to, 0, static_cast<jsize>(message.data.size() / 4), reinterpret_cast<const jint*>(message.data.data()));
    return message.type;
}
jstring error_message(JNIEnv* env, jobject, jlong id) {
    const auto c = context_of(id);
    Message message;
    return env->NewStringUTF(c && take_message(*c, message) && message.type == kMessageError ? reinterpret_cast<const char*>(message.data.data()) : "");
}
void send_message(JNIEnv* env, jobject, jlong id, jint number, jintArray data) {
    const auto c = context_of(id);
    if (!c) return;
    std::vector<jint> values(data ? static_cast<size_t>(env->GetArrayLength(data)) : 0);
    if (!values.empty()) env->GetIntArrayRegion(data, 0, static_cast<jsize>(values.size()), values.data());
    c->send(kMessageUser, number, values.data(), values.size() * 4);
}
void object_destroy(JNIEnv*, jobject, jlong id, jlong object) {
    const auto c = context_of(id);
    if (!c || !object) return;
    std::lock_guard hold(c->lock);
    auto* it = reinterpret_cast<Object*>(static_cast<uintptr_t>(object));
    if (c->objects.contains(it)) c->drop(it);
}
Object* any_object(Context& c, jlong id) {
    auto* object = reinterpret_cast<Object*>(static_cast<uintptr_t>(id));
    return c.objects.contains(object) ? object : nullptr;
}
void assign_name(JNIEnv* env, jobject, jlong id, jlong object, jbyteArray text) {
    const auto c = context_of(id);
    if (!c || !text) return;
    std::string name(static_cast<size_t>(env->GetArrayLength(text)), '\0');
    env->GetByteArrayRegion(text, 0, static_cast<jsize>(name.size()), reinterpret_cast<jbyte*>(name.data()));
    std::lock_guard hold(c->lock);
    if (Object* it = any_object(*c, object)) it->name = std::move(name);
}
jstring get_name(JNIEnv* env, jobject, jlong id, jlong object) {
    const auto c = context_of(id);
    if (!c) return nullptr;
    std::string name;
    { std::lock_guard hold(c->lock); if (Object* it = any_object(*c, object)) name = it->name; }
    return name.empty() ? nullptr : env->NewStringUTF(name.c_str());
}

// ---- Elements and types. Java compares two of them by their numbers, so an
// equal one that exists is given again.
size_t element_size(int type, int vec) {
    static constexpr uint8_t kBytes[] = {0, 2, 4, 8, 1, 2, 4, 8, 1, 2, 4, 8, 1, 2, 2, 2, 64, 36, 16};
    if (type >= kObjectTypes) return 32;
    if (type < 0 || type >= static_cast<int>(sizeof kBytes)) return 0;
    const bool whole = type >= 13;  // 5_6_5 and its kind, and the matrices
    return static_cast<size_t>(kBytes[type]) * static_cast<size_t>(whole ? 1 : vec == 3 ? 4 : vec);
}
jlong element_create(JNIEnv* env, jobject, jlong id, jlong type, jint kind, jboolean normalized, jint vec) {
    const auto c = context_of(id);
    if (!c) return 0;
    if (vec < 1 || vec > 4 || type < 0 || type > 1010 || (type && !element_size(static_cast<int>(type), vec))) return fail(env, "Element is not known");
    std::lock_guard hold(c->lock);
    for (Object* object : c->objects) {
        if (object->kind != Kind::element) continue;
        auto* e = static_cast<Element*>(object);
        if (e->fields.empty() && e->type == type && e->data_kind == kind && e->normalized == (normalized != 0) && e->vec == vec) return give(Ref<Element>(e));
    }
    const auto e = make<Element>(*c);
    e->type = static_cast<int>(type); e->data_kind = kind; e->normalized = normalized != 0; e->vec = vec; e->size = element_size(e->type, vec);
    return give(e);
}
std::vector<jlong> longs(JNIEnv* env, jlongArray array) {
    std::vector<jlong> values(array ? static_cast<size_t>(env->GetArrayLength(array)) : 0);
    if (!values.empty()) env->GetLongArrayRegion(array, 0, static_cast<jsize>(values.size()), values.data());
    return values;
}
std::vector<jint> ints(JNIEnv* env, jintArray array) {
    std::vector<jint> values(array ? static_cast<size_t>(env->GetArrayLength(array)) : 0);
    if (!values.empty()) env->GetIntArrayRegion(array, 0, static_cast<jsize>(values.size()), values.data());
    return values;
}
jlong element_create_struct(JNIEnv* env, jobject, jlong id, jlongArray ids, jobjectArray names, jintArray counts) {
    const auto c = context_of(id);
    if (!c) return 0;
    const auto elements = longs(env, ids);
    const auto sizes = ints(env, counts);
    if (elements.empty() || !names || static_cast<size_t>(env->GetArrayLength(names)) != elements.size() || (counts && sizes.size() != elements.size())) return fail(env, "Element has no fields");
    std::vector<Element::Field> fields;
    size_t offset = 0;
    for (size_t i = 0; i < elements.size(); ++i) {
        ScopedLocalRef<jstring> name(env, static_cast<jstring>(env->GetObjectArrayElement(names, static_cast<jsize>(i))));
        ScopedUtfChars text(env, name.get());
        auto element = find<Element>(*c, elements[i]);
        if (!text.c_str() || !element) return env->ExceptionCheck() ? 0 : fail(env, "Element of a field is not known");
        const uint32_t count = counts ? static_cast<uint32_t>(std::max(sizes[i], 0)) : 1;
        const size_t size = element->size * count;
        fields.push_back({std::move(element), text.c_str(), count, offset});
        offset += size;
    }
    std::lock_guard hold(c->lock);
    for (Object* object : c->objects) {
        if (object->kind != Kind::element) continue;
        auto* e = static_cast<Element*>(object);
        if (e->fields.size() == fields.size() && std::equal(fields.begin(), fields.end(), e->fields.begin(), [](const auto& a, const auto& b) { return a.element.get() == b.element.get() && a.name == b.name && a.count == b.count; }))
            return give(Ref<Element>(e));
    }
    const auto e = make<Element>(*c);
    e->fields = std::move(fields); e->size = offset;
    return give(e);
}
void element_data(JNIEnv* env, jobject, jlong id, jlong element, jintArray to) {
    const auto c = context_of(id);
    const auto e = c ? find<Element>(*c, element) : Ref<Element>();
    if (!e || !to || env->GetArrayLength(to) < 5) return;
    const jint values[5] = {e->type, e->data_kind, e->normalized, e->vec, static_cast<jint>(e->fields.size())};
    env->SetIntArrayRegion(to, 0, 5, values);
}
void element_fields(JNIEnv* env, jobject, jlong id, jlong element, jlongArray ids, jobjectArray names, jintArray counts) {
    const auto c = context_of(id);
    const auto e = c ? find<Element>(*c, element) : Ref<Element>();
    if (!e || !ids || !names || !counts) return;
    const jsize count = std::min({env->GetArrayLength(ids), env->GetArrayLength(names), env->GetArrayLength(counts), static_cast<jsize>(e->fields.size())});
    for (jsize i = 0; i < count; ++i) {
        const auto& field = e->fields[static_cast<size_t>(i)];
        ScopedLocalRef<jstring> name(env, env->NewStringUTF(field.name.c_str()));
        if (!name.get()) return;
        env->SetObjectArrayElement(names, i, name.get());
        const jlong handle = give(field.element);
        const jint size = static_cast<jint>(field.count);
        env->SetLongArrayRegion(ids, i, 1, &handle);
        env->SetIntArrayRegion(counts, i, 1, &size);
    }
}
Ref<Type> type_of(Context& c, const Ref<Element>& element, uint32_t x, uint32_t y, uint32_t z, bool mips, bool faces, int yuv) {
    std::lock_guard hold(c.lock);
    for (Object* object : c.objects) {
        if (object->kind != Kind::type) continue;
        auto* t = static_cast<Type*>(object);
        if (t->element.get() == element.get() && t->x == x && t->y == y && t->z == z && t->mips == mips && t->faces == faces && t->yuv == yuv) return Ref<Type>(t);
    }
    auto t = make<Type>(c);
    t->element = element; t->x = x; t->y = y; t->z = z; t->mips = mips; t->faces = faces; t->yuv = yuv;
    return t;
}
jlong type_create(JNIEnv* env, jobject, jlong id, jlong element, jint x, jint y, jint z, jboolean mips, jboolean faces, jint yuv) {
    const auto c = context_of(id);
    if (!c) return 0;
    const auto e = find<Element>(*c, element);
    if (!e || x < 0 || y < 0 || z < 0) return fail(env, "Type creation failed.");
    if (yuv && ((yuv != kYuvNv21 && yuv != kYuv420 && yuv != kYuvYv12) || mips || faces || z || e->size != 1)) return fail(env, "Type creation failed: the YUV format is not supported");
    return give(type_of(*c, e, static_cast<uint32_t>(x), static_cast<uint32_t>(y), static_cast<uint32_t>(z), mips, faces, yuv));
}
void type_data(JNIEnv* env, jobject, jlong id, jlong type, jlongArray to) {
    const auto c = context_of(id);
    const auto t = c ? find<Type>(*c, type) : Ref<Type>();
    if (!t || !to || env->GetArrayLength(to) < 6) return;
    const jlong values[6] = {t->x, t->y, t->z, t->mips, t->faces, give(t->element)};
    env->SetLongArrayRegion(to, 0, 6, values);
}

// ---- Allocations: one block, rows on 16 bytes, then the smaller levels (or
// the chroma planes), for each face.
size_t round16(size_t v) { return (v + 15) & ~static_cast<size_t>(15); }
// The levels of `t` in memory that starts at `data`; the bytes of it all, or 0 when they are too many.
size_t lay_out(Allocation& a, const Type& t, uint8_t* data) {
    constexpr uint64_t kMost = uint64_t{1} << 40;
    a.levels = t.levels();
    uint64_t offset = 0;
    uint32_t x = t.x, y = t.y, z = t.z;
    const auto add = [&](int l) {
        const uint64_t row = round16(static_cast<uint64_t>(x) * t.element->size), rows = static_cast<uint64_t>(std::max(y, 1u)) * std::max(z, 1u);
        a.level[l] = {data + offset, static_cast<size_t>(row), x, y, z};
        if (row && rows > kMost / row) return false;
        return (offset += row * rows) <= kMost;
    };
    for (int l = 0; l < a.levels; ++l) {
        if (l) { x = std::max(x >> 1, 1u); y = y ? std::max(y >> 1, 1u) : 0; z = z ? std::max(z >> 1, 1u) : 0; }
        if (l >= Allocation::kLevels || !add(l)) return 0;
    }
    if (t.yuv) {
        const size_t rows = (t.y + 1) / 2, stride = t.yuv == kYuvYv12 ? round16(a.level[0].stride >> 1) : a.level[0].stride;
        const int first = t.yuv == kYuv420 ? 1 : 2;  // U before V only in the flexible format
        a.levels = 3;
        a.chroma_step = t.yuv == kYuvYv12 ? 1 : 2;
        a.level[first] = {data + offset, stride, t.x / 2, t.y / 2, 0};
        a.level[3 - first] = {data + offset + (t.yuv == kYuvYv12 ? stride * rows : 1), stride, t.x / 2, t.y / 2, 0};
        offset += static_cast<uint64_t>(stride) * rows * (t.yuv == kYuvYv12 ? 2 : 1);
    }
    a.face = static_cast<size_t>(offset);
    a.end = data + offset * (t.faces ? 6 : 1);
    return static_cast<size_t>(offset * (t.faces ? 6 : 1));
}
Ref<Allocation> allocate(Context& c, const Ref<Type>& type, int mip_control, int usage) {
    auto a = make<Allocation>(c);
    a->type = type; a->usage = usage; a->mip_control = mip_control;
    const size_t size = lay_out(*a.get(), *type.get(), nullptr);
    if (!size && type->x && type->element->size) return {};
    a->memory.reset(static_cast<uint8_t*>(std::calloc(1, std::max<size_t>(size, 16))));  // on 16 bytes, all zero
    if (!a->memory) return {};
    lay_out(*a.get(), *type.get(), a->memory.get());
    return a;
}
void copy_rows(uint8_t* to, size_t to_stride, const uint8_t* from, size_t from_stride, size_t bytes, size_t rows) {
    if (to == from && to_stride == from_stride) return;
    for (size_t i = 0; i < rows; ++i) std::memmove(to + i * to_stride, from + i * from_stride, bytes);
}
void make_mips(Allocation& a) {
    const size_t size = a.cell();
    if (a.type->yuv || (size != 4 && size != 2 && size != 1)) return;
    const auto row = [&](int l, int f, uint32_t y) { return a.at(0, std::min(y, std::max(a.level[l].y, 1u) - 1), 0, l, f); };
    for (int f = 0; f < (a.type->faces ? 6 : 1); ++f)
        for (int l = 0; l + 1 < a.levels; ++l)
            for (uint32_t y = 0; y < std::max(a.level[l + 1].y, 1u); ++y) {
                const uint8_t *r1 = row(l, f, y * 2), *r2 = row(l, f, y * 2 + 1);
                uint8_t* q = row(l + 1, f, y);
                for (uint32_t x = 0; x < a.level[l + 1].x; ++x) {
                    const size_t x1 = x * 2, x2 = std::min(x * 2 + 1, a.level[l].x - 1);
                    if (size == 2) {
                        const auto *s1 = reinterpret_cast<const uint16_t*>(r1), *s2 = reinterpret_cast<const uint16_t*>(r2);
                        uint32_t r = 0, g = 0, b = 0;
                        for (uint32_t v : {s1[x1], s1[x2], s2[x1], s2[x2]}) { r += v & 0x1f; g += v >> 5 & 0x3f; b += v >> 11; }
                        reinterpret_cast<uint16_t*>(q)[x] = static_cast<uint16_t>(r >> 2 | g >> 2 << 5 | b >> 2 << 11);
                    } else {
                        for (size_t i = 0; i < size; ++i) q[x * size + i] = static_cast<uint8_t>((r1[x1 * size + i] + r1[x2 * size + i] + r2[x1 * size + i] + r2[x2 * size + i]) >> 2);
                    }
                }
            }
}

// The pixels of an android.graphics.Bitmap; throws and gives false when it has none here.
struct Pixels {
    uint8_t* data = nullptr; size_t stride = 0, cell = 0; int width = 0, height = 0;
#if defined(ANDRODOS_JAVA_CANVAS)
    sk_sp<android::Bitmap> bitmap;
#endif
};
bool pixels_of(JNIEnv* env, jobject java, Pixels& p) {
#if defined(ANDRODOS_JAVA_CANVAS)
    if (android::Bitmap* bitmap = java ? GraphicsJNI::getNativeBitmap(env, java) : nullptr; bitmap && !bitmap->isHardware() && bitmap->pixels()) {
        p = {static_cast<uint8_t*>(bitmap->pixels()), bitmap->rowBytes(), static_cast<size_t>(bitmap->info().bytesPerPixel()), bitmap->width(), bitmap->height(), sk_ref_sp(bitmap)};
        return true;
    }
#endif
    static_cast<void>(java); static_cast<void>(p);
    jniThrowException(env, kArgumentException, "Bitmap has no pixels that a script can reach");
    return false;
}
void pixels_changed(Pixels& p) {
#if defined(ANDRODOS_JAVA_CANVAS)
    p.bitmap->notifyPixelsChanged();
#else
    static_cast<void>(p);
#endif
}
void from_pixels(Context& c, Allocation& a, const Pixels& p, int x, int y, int l, int f) {
    if (p.cell != a.cell() || !a.holds(x, y, 0, l, f, p.width, p.height, 1)) { c.error(kErrorBadValue, "Bitmap does not fit in the Allocation"); return; }
    copy_rows(a.at(static_cast<uint32_t>(x), static_cast<uint32_t>(y), 0, l, f), a.level[l].stride, p.data, p.stride, p.cell * static_cast<size_t>(p.width), static_cast<size_t>(p.height));
}

constexpr char kNoSurface[] = "Allocations with a Surface (USAGE_IO_INPUT, USAGE_IO_OUTPUT) are not available on this device";
Ref<Allocation> new_allocation(JNIEnv* env, Context& c, jlong type, jint mips, jint usage) {
    const auto t = find<Type>(c, type);
    if (usage & kUsageIo) { fail(env, kNoSurface); return {}; }
    auto a = t ? allocate(c, t, mips, usage) : Ref<Allocation>();
    if (!a) fail(env, "Allocation creation failed.");
    return a;
}
jlong allocation_create(JNIEnv* env, jobject, jlong id, jlong type, jint mips, jint usage, jlong) {
    const auto c = context_of(id);
    return c ? give(new_allocation(env, *c, type, mips, usage)) : 0;
}
jlong allocation_from_bitmap(JNIEnv* env, jobject, jlong id, jlong type, jint mips, jobject bitmap, jint usage) {
    const auto c = context_of(id);
    Pixels p;
    if (!c || !pixels_of(env, bitmap, p)) return 0;
    const auto a = new_allocation(env, *c, type, mips, usage);
    if (!a) return 0;
    from_pixels(*c, *a.get(), p, 0, 0, 0, 0);
    if (mips == 1) make_mips(*a.get());  // MIPMAP_FULL
    return give(a);
}
// USAGE_SHARED: the bitmap's own pixels where a device's rows would lie the same way, a copy otherwise.
jlong allocation_backed(JNIEnv* env, jobject self, jlong id, jlong type, jint mips, jobject bitmap, jint usage) {
    const auto c = context_of(id);
    Pixels p;
    if (!c || !pixels_of(env, bitmap, p)) return 0;
    const auto t = find<Type>(*c, type);
    const size_t row = t ? t->x * t->element->size : 0;
    if (!t || (usage & kUsageIo) || t->mips || t->faces || t->z || t->yuv || row % 16 || p.stride < row || p.cell != t->element->size || static_cast<uint32_t>(p.width) != t->x || static_cast<uint32_t>(p.height) != t->y)
        return allocation_from_bitmap(env, self, id, type, mips, bitmap, usage);
    auto a = make<Allocation>(*c);
    a->type = t; a->usage = usage; a->mip_control = mips;
    a->level[0] = {p.data, p.stride, t->x, t->y, 0};
    a->face = p.stride * t->y;
    a->end = p.data + a->face;
#if defined(ANDRODOS_JAVA_CANVAS)
    a->bitmap = p.bitmap;
#endif
    return give(a);
}
// The six faces lie side by side in the bitmap.
jlong allocation_cube(JNIEnv* env, jobject, jlong id, jlong type, jint mips, jobject bitmap, jint usage) {
    const auto c = context_of(id);
    Pixels p;
    if (!c || !pixels_of(env, bitmap, p)) return 0;
    const auto a = new_allocation(env, *c, type, mips, usage);
    if (!a) return 0;
    const uint32_t side = a->type->x;
    if (!a->type->faces || a->type->y != side || p.cell != a->cell() || static_cast<uint32_t>(p.width) != side * 6 || static_cast<uint32_t>(p.height) != side) return fail(env, "Allocation creation failed: the bitmap is no cube map");
    for (int f = 0; f < 6; ++f) copy_rows(a->at(0, 0, 0, 0, f), a->level[0].stride, p.data + static_cast<size_t>(f) * side * p.cell, p.stride, side * p.cell, side);
    if (mips == 1) make_mips(*a.get());
    return give(a);
}
void copy_from_bitmap(JNIEnv* env, jobject, jlong id, jlong allocation, jobject bitmap) {
    const auto c = context_of(id);
    const auto a = c ? find<Allocation>(*c, allocation) : Ref<Allocation>();
    Pixels p;
    if (a && pixels_of(env, bitmap, p)) from_pixels(*c, *a.get(), p, 0, 0, 0, 0);
}
void copy_range_from_bitmap(JNIEnv* env, jobject, jlong id, jlong allocation, jint x, jint y, jint l, jint f, jobject bitmap) {
    const auto c = context_of(id);
    const auto a = c ? find<Allocation>(*c, allocation) : Ref<Allocation>();
    Pixels p;
    if (a && pixels_of(env, bitmap, p)) from_pixels(*c, *a.get(), p, x, y, l, f);
}
void copy_to_bitmap(JNIEnv* env, jobject, jlong id, jlong allocation, jobject bitmap) {
    const auto c = context_of(id);
    const auto a = c ? find<Allocation>(*c, allocation) : Ref<Allocation>();
    Pixels p;
    if (!a || !pixels_of(env, bitmap, p)) return;
    if (p.cell != a->cell() || !a->holds(0, 0, 0, 0, 0, p.width, p.height, 1)) { c->error(kErrorBadValue, "Bitmap does not have the size of the Allocation"); return; }
    copy_rows(p.data, p.stride, a->at(0, 0, 0, 0, 0), a->level[0].stride, p.cell * static_cast<size_t>(p.width), static_cast<size_t>(p.height));
    pixels_changed(p);
}

// A Java array of numbers, held without a copy while this lives. No JNI call meanwhile.
class Held {
public:
    Held(JNIEnv* env, jobject array, int data_type, bool written) : env_(env), array_(static_cast<jarray>(array)), written_(written) {
        const size_t each = element_size(data_type, 1);
        if (!array_ || data_type <= 0 || data_type > 12 || !each) return;
        bytes = static_cast<size_t>(env->GetArrayLength(array_)) * each;
        if (bytes) data = static_cast<uint8_t*>(env->GetPrimitiveArrayCritical(array_, nullptr));
    }
    ~Held() { if (data) env_->ReleasePrimitiveArrayCritical(array_, data, written_ ? 0 : JNI_ABORT); }
    Held(const Held&) = delete;
    uint8_t* data = nullptr;
    size_t bytes = 0;
private:
    JNIEnv* env_; jarray array_; bool written_;
};
// One row of cells between an array and an allocation. `packed`: the array has
// vectors of three as three numbers of `part` bytes, the allocation as four.
template <bool kIn> void copy_cells(uint8_t* cells, uint8_t* array, size_t count, size_t cell, size_t part, bool packed) {
    const auto copy = [](uint8_t* c, uint8_t* a, size_t n) { kIn ? std::memcpy(c, a, n) : std::memcpy(a, c, n); };
    if (!packed) { copy(cells, array, count * cell); return; }
    for (size_t i = 0; i < count; ++i) copy(cells + i * cell, array + i * part * 3, part * 3);
}
struct Packing { bool packed; size_t part, cell; bool okay; };
Packing packing(const Allocation& a, jboolean padding, jint part) {
    const size_t cell = a.cell();
    if (!padding) return {false, 0, cell, true};
    return {true, static_cast<size_t>(std::max(part, 0)), part > 0 ? static_cast<size_t>(part) * 3 : 0, part > 0 && static_cast<size_t>(part) * 4 == cell};
}
// Cells one after the other in memory, whatever the rows are.
template <bool kIn> void array_1d(JNIEnv* env, jlong id, jlong allocation, jint offset, jint l, jint count, jobject array, jint data_type, jint part, jboolean padding) {
    const auto c = context_of(id);
    const auto a = c ? find<Allocation>(*c, allocation) : Ref<Allocation>();
    if (!a) return;
    const Packing p = packing(*a.get(), padding, part);
    const Held held(env, array, data_type, !kIn);
    const bool inside = offset >= 0 && count >= 0 && l >= 0 && l < a->levels && a->level[l].data &&
        (static_cast<uint64_t>(offset) + static_cast<uint64_t>(count)) * a->cell() <= static_cast<uint64_t>(a->end - a->level[l].data);
    if (!p.okay || !inside || held.bytes < static_cast<uint64_t>(count) * p.cell) { c->error(kErrorBadValue, "Allocation 1D range is out of its bounds"); return; }
    if (held.data) copy_cells<kIn>(a->level[l].data + static_cast<size_t>(offset) * a->cell(), held.data, static_cast<size_t>(count), a->cell(), p.part, p.packed);
}
// The chroma planes after the rows of a whole picture in an array.
template <bool kIn> void array_chroma(Allocation& a, uint8_t* from, size_t left, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    const bool planes = a.type->yuv == kYuvYv12;
    const size_t bytes = planes ? w / 2 : w;
    for (int l = planes || a.type->yuv == kYuv420 ? 1 : 2; l < (a.type->yuv == kYuv420 ? 2 : 3); ++l)
        for (uint32_t row = y / 2; row < (y + h) / 2; ++row, from += bytes, left -= bytes) {
            if (left < bytes) return;
            copy_cells<kIn>(a.level[l].data + a.level[l].stride * row + (planes ? x / 2 : x), from, bytes, 1, 0, false);
        }
}
template <bool kIn> void array_box(JNIEnv* env, jlong id, jlong allocation, jint x, jint y, jint z, jint l, jint f, jint w, jint h, jint d, jobject array, jint data_type, jint part, jboolean padding) {
    const auto c = context_of(id);
    const auto a = c ? find<Allocation>(*c, allocation) : Ref<Allocation>();
    if (!a) return;
    const Packing p = packing(*a.get(), padding, part);
    const Held held(env, array, data_type, !kIn);
    if (!p.okay || !a->holds(x, y, z, l, f, w, h, d) || held.bytes < static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * static_cast<uint64_t>(d) * p.cell) { c->error(kErrorBadValue, "Allocation range is out of its bounds"); return; }
    if (!held.data) return;
    uint8_t* at = held.data;
    for (jint k = 0; k < d; ++k)
        for (jint j = 0; j < h; ++j, at += static_cast<size_t>(w) * p.cell)
            copy_cells<kIn>(a->at(static_cast<uint32_t>(x), static_cast<uint32_t>(y + j), static_cast<uint32_t>(z + k), l, f), at, static_cast<size_t>(w), a->cell(), p.part, p.packed);
    if (kIn && a->type->yuv) array_chroma<kIn>(*a.get(), at, held.bytes - static_cast<size_t>(at - held.data), static_cast<uint32_t>(x), static_cast<uint32_t>(y), static_cast<uint32_t>(w), static_cast<uint32_t>(h));
}
void data_1d(JNIEnv* env, jobject, jlong c, jlong a, jint offset, jint l, jint count, jobject array, jint, jint type, jint part, jboolean padding) { array_1d<true>(env, c, a, offset, l, count, array, type, part, padding); }
void read_1d(JNIEnv* env, jobject, jlong c, jlong a, jint offset, jint l, jint count, jobject array, jint, jint type, jint part, jboolean padding) { array_1d<false>(env, c, a, offset, l, count, array, type, part, padding); }
void data_2d(JNIEnv* env, jobject, jlong c, jlong a, jint x, jint y, jint l, jint f, jint w, jint h, jobject array, jint, jint type, jint part, jboolean padding) { array_box<true>(env, c, a, x, y, 0, l, f, w, h, 1, array, type, part, padding); }
void read_2d(JNIEnv* env, jobject, jlong c, jlong a, jint x, jint y, jint l, jint f, jint w, jint h, jobject array, jint, jint type, jint part, jboolean padding) { array_box<false>(env, c, a, x, y, 0, l, f, w, h, 1, array, type, part, padding); }
void data_3d(JNIEnv* env, jobject, jlong c, jlong a, jint x, jint y, jint z, jint l, jint w, jint h, jint d, jobject array, jint, jint type, jint part, jboolean padding) { array_box<true>(env, c, a, x, y, z, l, 0, w, h, d, array, type, part, padding); }
void read_3d(JNIEnv* env, jobject, jlong c, jlong a, jint x, jint y, jint z, jint l, jint w, jint h, jint d, jobject array, jint, jint type, jint part, jboolean padding) { array_box<false>(env, c, a, x, y, z, l, 0, w, h, d, array, type, part, padding); }
void read_all(JNIEnv* env, jobject, jlong id, jlong allocation, jobject array, jint type, jint part, jboolean padding) {
    const auto c = context_of(id);
    const auto a = c ? find<Allocation>(*c, allocation) : Ref<Allocation>();
    if (!a) return;
    const auto size = [](uint32_t v) { return static_cast<jint>(std::max(v, 1u)); };
    array_box<false>(env, id, allocation, 0, 0, 0, 0, 0, static_cast<jint>(a->type->x), size(a->type->y), size(a->type->z), array, type, part, padding);
}
void between(jlong id, jlong to, jint x, jint y, jint z, jint l, jint f, jint w, jint h, jint d, jlong from, jint from_x, jint from_y, jint from_z, jint from_l, jint from_f) {
    const auto c = context_of(id);
    if (!c) return;
    const auto a = find<Allocation>(*c, to), b = find<Allocation>(*c, from);
    if (!a || !b) return;
    if (!h && !a->type->y) h = 1;  // Allocation.copyFrom(Allocation) in one dimension
    if (a->cell() != b->cell() || !a->holds(x, y, z, l, f, w, h, d) || !b->holds(from_x, from_y, from_z, from_l, from_f, w, h, d)) { c->error(kErrorBadValue, "Allocation copy is out of its bounds"); return; }
    for (jint k = 0; k < d; ++k)
        copy_rows(a->at(static_cast<uint32_t>(x), static_cast<uint32_t>(y), static_cast<uint32_t>(z + k), l, f), a->level[l].stride,
                  b->at(static_cast<uint32_t>(from_x), static_cast<uint32_t>(from_y), static_cast<uint32_t>(from_z + k), from_l, from_f), b->level[from_l].stride, static_cast<size_t>(w) * a->cell(), static_cast<size_t>(h));
}
void copy_2d(JNIEnv*, jobject, jlong c, jlong to, jint x, jint y, jint l, jint f, jint w, jint h, jlong from, jint from_x, jint from_y, jint from_l, jint from_f) { between(c, to, x, y, 0, l, f, w, h, 1, from, from_x, from_y, 0, from_l, from_f); }
void copy_3d(JNIEnv*, jobject, jlong c, jlong to, jint x, jint y, jint z, jint l, jint w, jint h, jint d, jlong from, jint from_x, jint from_y, jint from_z, jint from_l) { between(c, to, x, y, z, l, 0, w, h, d, from, from_x, from_y, from_z, from_l, 0); }
// One field of one cell of structures.
template <bool kIn> void field_data(JNIEnv* env, jlong id, jlong allocation, jint x, jint y, jint z, jint l, jint field, jbyteArray array, jint bytes) {
    const auto c = context_of(id);
    const auto a = c ? find<Allocation>(*c, allocation) : Ref<Allocation>();
    if (!a || !array) return;
    const auto& fields = a->type->element->fields;
    if (!a->holds(x, y, z, l, 0, 1, 1, 1)) { c->error(kErrorBadValue, "subElementData offset out of range."); return; }
    if (field < 0 || static_cast<size_t>(field) >= fields.size()) { c->error(kErrorBadValue, "subElementData component out of range."); return; }
    const auto& it = fields[static_cast<size_t>(field)];
    if (bytes < 0 || static_cast<size_t>(bytes) != it.element->size * it.count || env->GetArrayLength(array) < bytes) { c->error(kErrorBadValue, "subElementData bad size."); return; }
    auto* cell = reinterpret_cast<jbyte*>(a->at(static_cast<uint32_t>(x), static_cast<uint32_t>(y), static_cast<uint32_t>(z), l, 0) + it.offset);
    if (kIn) env->GetByteArrayRegion(array, 0, bytes, cell);
    else env->SetByteArrayRegion(array, 0, bytes, cell);
}
void field_write(JNIEnv* env, jobject, jlong c, jlong a, jint x, jint y, jint z, jint l, jint field, jbyteArray array, jint bytes) { field_data<true>(env, c, a, x, y, z, l, field, array, bytes); }
void field_read(JNIEnv* env, jobject, jlong c, jlong a, jint x, jint y, jint z, jint l, jint field, jbyteArray array, jint bytes) { field_data<false>(env, c, a, x, y, z, l, field, array, bytes); }

jlong allocation_type(JNIEnv*, jobject, jlong id, jlong allocation) {
    const auto c = context_of(id);
    const auto a = c ? find<Allocation>(*c, allocation) : Ref<Allocation>();
    return a ? give(a->type) : 0;
}
void allocation_sync(JNIEnv*, jobject, jlong id, jlong allocation, jint) {
    const auto c = context_of(id);
    const auto a = c ? find<Allocation>(*c, allocation) : Ref<Allocation>();
    if (a && a->mip_control == 2) make_mips(*a.get());  // MIPMAP_ON_SYNC_TO_TEXTURE
}
void allocation_mips(JNIEnv*, jobject, jlong id, jlong allocation) {
    const auto c = context_of(id);
    if (const auto a = c ? find<Allocation>(*c, allocation) : Ref<Allocation>()) make_mips(*a.get());
}
void allocation_resize(JNIEnv* env, jobject, jlong id, jlong allocation, jint x) {
    const auto c = context_of(id);
    const auto a = c ? find<Allocation>(*c, allocation) : Ref<Allocation>();
    if (!a) return;
    const auto old = a->type;
    if (x < 1 || !a->memory || a->base || old->y || old->z || old->mips || old->faces || old->yuv || (a->usage & kUsageShared)) { c->error(kErrorBadValue, "Allocation cannot be resized"); return; }
    const auto larger = allocate(*c, type_of(*c, old->element, static_cast<uint32_t>(x), 0, 0, false, false, 0), a->mip_control, a->usage);
    if (!larger) { fail(env, "Allocation cannot be resized"); return; }
    std::memcpy(larger->memory.get(), a->memory.get(), std::min<size_t>(old->x, static_cast<size_t>(x)) * a->cell());
    a->type = larger->type; a->level[0] = larger->level[0]; a->face = larger->face; a->end = larger->end;
    a->memory = std::move(larger->memory);
}
jobject allocation_buffer(JNIEnv* env, jobject, jlong id, jlong allocation, jlongArray stride, jint, jint, jint) {
    const auto c = context_of(id);
    const auto a = c ? find<Allocation>(*c, allocation) : Ref<Allocation>();
    if (!a || !a->level[0].data) return nullptr;
    const Level& v = a->level[0];
    const jlong row = static_cast<jlong>(v.stride);
    if (stride && env->GetArrayLength(stride) > 0) env->SetLongArrayRegion(stride, 0, 1, &row);
    return env->NewDirectByteBuffer(v.data, row * std::max(v.y, 1u) * std::max(v.z, 1u));
}
// AllocationAdapter: a window on another allocation's memory.
void place_adapter(Allocation& a, int64_t x, int64_t y, int64_t z, int l, int f) {
    const Allocation& b = *a.base.get();
    if (!b.holds(x, y, z, l, f, 0, 0, 0)) { a.context.error(kErrorBadValue, "AllocationAdapter offset is out of its bounds"); return; }
    a.levels = 1; a.face = b.face; a.end = b.end; a.chroma_step = b.chroma_step;
    const Level& v = b.level[l];
    a.level[0] = {b.at(static_cast<uint32_t>(x), static_cast<uint32_t>(y), static_cast<uint32_t>(z), l, f), v.stride, v.x - static_cast<uint32_t>(x), v.y ? v.y - static_cast<uint32_t>(y) : 0, v.z ? v.z - static_cast<uint32_t>(z) : 0};
}
jlong adapter_create(JNIEnv* env, jobject, jlong id, jlong allocation, jlong type) {
    const auto c = context_of(id);
    if (!c) return 0;
    const auto b = find<Allocation>(*c, allocation);
    const auto t = find<Type>(*c, type);
    if (!b || b->base || !t || t->element->size != b->cell() || t->mips || t->faces) return fail(env, "AllocationAdapter creation failed.");
    auto a = make<Allocation>(*c);
    a->type = t; a->base = b; a->usage = b->usage;
    place_adapter(*a.get(), 0, 0, 0, 0, 0);
    return give(a);
}
void adapter_offset(JNIEnv*, jobject, jlong id, jlong allocation, jint x, jint y, jint z, jint l, jint f, jint, jint, jint, jint) {
    const auto c = context_of(id);
    if (const auto a = c ? find<Allocation>(*c, allocation) : Ref<Allocation>(); a && a->base) place_adapter(*a.get(), x, y, z, l, f);
}

jlong sampler_create(JNIEnv*, jobject, jlong id, jint magnify, jint minify, jint s, jint t, jint r, jfloat anisotropy) {
    const auto c = context_of(id);
    if (!c) return 0;
    const auto sampler = make<Sampler>(*c);
    const int values[5] = {magnify, minify, s, t, r};
    std::copy(values, values + 5, sampler->values);
    sampler->anisotropy = anisotropy;
    return give(sampler);
}

// ---- Intrinsics.
jlong intrinsic_create(JNIEnv* env, jobject, jlong id, jint intrinsic, jlong element) {
    const auto c = context_of(id);
    if (!c) return 0;
    if (intrinsic < kConvolve3 || (intrinsic > kHistogram && intrinsic != kResize)) return fail(env, "This script intrinsic (BLAS) is not available on this device");
    const auto s = make<Script>(*c);
    s->intrinsic = intrinsic;
    s->element = find<Element>(*c, element);
    std::fill(s->coefficients, s->coefficients + 25, intrinsic == kConvolve3 ? 1.f / 9.f : 1.f / 25.f);
    return give(s);
}
// Plane z of an allocation as numbers the arithmetic knows: U8 or F32.
bool image_of(const Allocation& a, uint32_t z, adr_rs::Image& image) {
    const Element& e = *a.type->element.get();
    const Level& v = a.level[0];
    if (!v.data || !e.fields.empty() || (e.type != kUnsigned8 && e.type != kFloat32)) return false;
    image = {a.at(0, 0, z, 0, 0), v.stride, static_cast<int>(v.x), static_cast<int>(std::max(v.y, 1u)), e.vec, e.type == kFloat32};
    return true;
}
// The kernel reads cells around the one it writes: from a copy when the app uses one memory for both.
adr_rs::Image apart(const adr_rs::Image& in, const adr_rs::Image& out, std::vector<uint8_t>& store) {
    const size_t bytes = in.stride * static_cast<size_t>(in.height);
    if (in.data >= out.data + out.stride * static_cast<size_t>(out.height) || out.data >= in.data + bytes) return in;
    const size_t row = in.cell() * static_cast<size_t>(in.width);
    adr_rs::Image copy = in;
    copy.stride = round16(row);
    store.resize(copy.stride * static_cast<size_t>(in.height));
    copy.data = store.data();
    copy_rows(copy.data, copy.stride, in.data, in.stride, row, static_cast<size_t>(in.height));
    return copy;
}
bool yuv_of(const Allocation& a, const adr_rs::Image& out, adr_rs::Yuv& yuv, std::vector<uint8_t>& store) {
    const Level& v = a.level[0];
    if (!v.data || a.cell() != 1 || (v.y && out.width > static_cast<int>(v.x))) return false;
    if (a.type->yuv) {
        if (out.height > static_cast<int>(v.y)) return false;
        yuv = {v.data, a.level[1].data, a.level[2].data, v.stride, a.level[1].stride, a.chroma_step};
        return true;
    }
    // A plain array of bytes: the rows of Y, then those of V and U by turns (NV21).
    const size_t stride = v.y ? v.stride : static_cast<size_t>(out.width), luma = stride * static_cast<size_t>(out.height);
    const size_t have = v.y ? v.stride * v.y : v.x, rows = static_cast<size_t>(out.height + 1) / 2, row = static_cast<size_t>(out.width + 1) / 2 * 2;
    if (stride < static_cast<size_t>(out.width) || have < luma) return false;
    const uint8_t* chroma = v.data + luma;
    if (have < luma + stride * (rows - 1) + row) {  // an odd size leaves the last ones out: grey there
        const size_t kept = std::max(stride, row);
        store.assign(kept * rows + 1, 128);
        for (size_t y = 0; y < rows && luma + y * stride < have; ++y) std::memcpy(&store[y * kept], chroma + y * stride, std::min(row, have - luma - y * stride));
        yuv = {v.data, store.data() + 1, store.data(), stride, kept, 2};
    } else {
        yuv = {v.data, chroma + 1, chroma, stride, stride, 2};
    }
    return true;
}
constexpr char kNoInput[] = "Script intrinsic has no input Allocation", kNoOutput[] = "Script intrinsic has no output Allocation";
constexpr char kElement[] = "Script intrinsic does not take Allocations of these Elements";
// One plane of a launch. null when all is well, otherwise what is wrong.
const char* run_plane(Script& s, int slot, const adr_rs::Image* in, const adr_rs::Image* out, adr_rs::Area area) {
    using namespace adr_rs;
    std::vector<uint8_t> store;
    Image fixed;  // the allocation set as a field
    if (s.intrinsic == kHistogram) {
        if (!in) return kNoInput;
        if (!s.allocation) return kNoOutput;
        const Allocation& to = *s.allocation.get();
        const Element& e = *to.type->element.get();
        const int channels = e.vec, wide = channels == 3 ? 4 : channels;
        if (slot > 1 || e.size != static_cast<size_t>(wide) * 4 || !e.fields.empty() || to.level[0].x < 256) return kElement;
        std::vector<uint32_t> counts(static_cast<size_t>(256 * wide));
        if (!histogram(*in, channels, slot ? s.dot : nullptr, counts.data(), area)) return kElement;
        // The counts of the planes of a 3D input come together: the caller cleared them.
        auto* total = reinterpret_cast<uint32_t*>(to.level[0].data);
        for (size_t i = 0; i < counts.size(); ++i) total[i] += counts[i];
        return nullptr;
    }
    if (!out) return kNoOutput;
    switch (s.intrinsic) {
        case kColorMatrix: return !in ? kNoInput : color_matrix(s.matrix, *in, *out, area) ? nullptr : kElement;
        case kBlend: if (in) blend(slot, *in, *out, area); return in ? nullptr : kNoInput;  // a number that is no blend changes nothing
        case kLut:
            if (!in || !s.allocation) return kNoInput;
            if (s.allocation->cell() * s.allocation->level[0].x < 1024) return kElement;
            return lut(s.allocation->level[0].data, *in, *out, area) ? nullptr : kElement;
        case k3dLut: {
            if (!in || !s.allocation) return kNoInput;
            const Level& v = s.allocation->level[0];
            if (s.allocation->cell() != 4 || !v.z) return kElement;
            return lut3d({v.data, v.stride, v.stride * v.y, static_cast<int>(v.x), static_cast<int>(v.y), static_cast<int>(v.z)}, *in, *out, area) ? nullptr : kElement;
        }
        case kYuvToRgb: {
            Yuv yuv;
            if (!s.allocation) return kNoInput;
            return yuv_of(*s.allocation.get(), *out, yuv, store) && yuv_to_rgb(yuv, *out, area) ? nullptr : "YuvToRGB input is smaller than its output";
        }
        default: break;
    }
    if (!s.allocation) return kNoInput;
    if (!image_of(*s.allocation.get(), 0, fixed)) return kElement;
    if (fixed.width < 1) return kNoInput;
    fixed = apart(fixed, *out, store);
    if (s.intrinsic == kResize) return resize(fixed, *out, area) ? nullptr : kElement;
    // The others read around the same place in the input: what it does not have is not written.
    area.x2 = std::min(area.x2, fixed.width);
    area.y2 = std::min(area.y2, fixed.height);
    const bool done = s.intrinsic == kBlur ? blur(s.radius, fixed, *out, area) : s.intrinsic == kConvolve3 ? convolve<3>(s.coefficients, fixed, *out, area) : convolve<5>(s.coefficients, fixed, *out, area);
    return done ? nullptr : kElement;
}
// Script.forEach. `limits`: Script.LaunchOptions as start and end of x, y, z, an end of 0 for all.
void launch_script(Context& c, Script& s, int slot, const std::vector<Ref<Allocation>>& ins, const Ref<Allocation>& out, const jint* limits) {
    const Ref<Allocation> first = ins.empty() ? out : ins[0];
    if (!first) { c.error(kErrorBadScript, "rsForEach called with null allocations"); return; }
    for (const auto& in : ins)
        if (!in || !in->type->same_size(*first->type.get())) { c.error(kErrorBadScript, "Failed to launch kernel; dimensions of input allocations do not match."); return; }
    if (out && !out->type->same_size(*first->type.get())) { c.error(kErrorBadScript, "Failed to launch kernel; dimensions of input and output allocations do not match."); return; }
    uint32_t start[3] = {}, end[3] = {first->type->x, first->type->y, first->type->z};
    static constexpr const char* kLimit[3] = {"Failed to launch kernel; Invalid xStart or xEnd.", "Failed to launch kernel; Invalid yStart or yEnd.", "Failed to launch kernel; Invalid zStart or zEnd."};
    for (int i = 0; limits && i < 3; ++i) {
        if (!limits[i * 2 + 1]) continue;
        start[i] = std::min(end[i], static_cast<uint32_t>(limits[i * 2]));
        end[i] = std::min(end[i], static_cast<uint32_t>(limits[i * 2 + 1]));
        if (start[i] >= end[i]) { c.error(kErrorBadScript, kLimit[i]); return; }
    }
    // The part of the memory that is there (an adapter's window may reach over its edge).
    for (const Allocation* a : {first.get(), out.get()}) if (a) { end[0] = std::min(end[0], a->level[0].x); end[1] = std::min(end[1], std::max(a->level[0].y, 1u)); end[2] = std::min(end[2], std::max(a->level[0].z, 1u)); }
    end[1] = std::max(end[1], 1u); end[2] = std::max(end[2], 1u);
    if (s.intrinsic == kHistogram && s.allocation && s.allocation->level[0].x >= 256) std::memset(s.allocation->level[0].data, 0, 256 * s.allocation->cell());
    const adr_rs::Area area{static_cast<int>(start[0]), static_cast<int>(end[0]), static_cast<int>(start[1]), static_cast<int>(end[1])};
    for (uint32_t z = start[2]; z < end[2]; ++z) {
        adr_rs::Image from, to;
        const char* wrong = kElement;
        if ((ins.empty() || image_of(*first.get(), z, from)) && (!out || image_of(*out.get(), z, to))) wrong = run_plane(s, slot, ins.empty() ? nullptr : &from, out ? &to : nullptr, area);
        if (wrong) { c.error(kErrorBadValue, wrong); return; }
    }
}
void for_each(JNIEnv* env, jobject, jlong id, jlong script, jint slot, jlongArray inputs, jlong output, jbyteArray, jintArray limits) {
    const auto c = context_of(id);
    const auto s = c ? find<Script>(*c, script) : Ref<Script>();
    if (!s) return;
    std::vector<Ref<Allocation>> ins;
    for (jlong in : longs(env, inputs)) ins.push_back(find<Allocation>(*c, in));
    const auto box = ints(env, limits);
    launch_script(*c, *s.get(), slot, ins, find<Allocation>(*c, output), box.size() >= 6 ? box.data() : nullptr);
}
void reduce(JNIEnv*, jobject, jlong id, jlong, jint, jlongArray, jlong, jintArray) { if (const auto c = context_of(id)) c->error(kErrorBadScript, "Script intrinsics have no reduction kernel"); }

// The fields of the intrinsics that are numbers. Others are ignored, as on a device.
void set_field(Script& s, int slot, const void* data, size_t size) {
    float* to = nullptr;
    size_t most = 0;
    switch (s.intrinsic) {
        case kBlur: if (slot == 0) { to = &s.radius; most = 4; } break;
        case kConvolve3: if (slot == 0) { to = s.coefficients; most = 36; } break;
        case kConvolve5: if (slot == 0) { to = s.coefficients; most = 100; } break;
        case kColorMatrix: if (slot == 0) { to = s.matrix.m; most = 64; } else if (slot == 1) { to = s.matrix.add; most = 16; } break;
        case kHistogram: if (slot == 0) { to = s.dot; most = 16; } break;
        default: break;
    }
    if (to) std::memcpy(to, data, std::min(size, most));
}
void set_object(Script& s, int slot, const Ref<Allocation>& value) {
    const bool second = s.intrinsic == kBlur || s.intrinsic == kConvolve3 || s.intrinsic == kConvolve5 || s.intrinsic == kHistogram;
    if (slot == (second ? 1 : 0) && s.intrinsic != kColorMatrix && s.intrinsic != kBlend) s.allocation = value;
}
template <class T> void set_value(jlong id, jlong script, jint slot, T value) {
    const auto c = context_of(id);
    if (const auto s = c ? find<Script>(*c, script) : Ref<Script>()) set_field(*s.get(), slot, &value, sizeof value);
}
void set_int(JNIEnv*, jobject, jlong c, jlong s, jint slot, jint value) { set_value(c, s, slot, value); }
void set_long(JNIEnv*, jobject, jlong c, jlong s, jint slot, jlong value) { set_value(c, s, slot, value); }
void set_float(JNIEnv*, jobject, jlong c, jlong s, jint slot, jfloat value) { set_value(c, s, slot, value); }
void set_double(JNIEnv*, jobject, jlong c, jlong s, jint slot, jdouble value) { set_value(c, s, slot, value); }
void set_bytes(JNIEnv* env, jobject, jlong id, jlong script, jint slot, jbyteArray value) {
    const auto c = context_of(id);
    const auto s = c ? find<Script>(*c, script) : Ref<Script>();
    if (!s || !value) return;
    std::vector<jbyte> bytes(static_cast<size_t>(env->GetArrayLength(value)));
    env->GetByteArrayRegion(value, 0, static_cast<jsize>(bytes.size()), bytes.data());
    set_field(*s.get(), slot, bytes.data(), bytes.size());
}
void set_cells(JNIEnv* env, jobject self, jlong c, jlong script, jint slot, jbyteArray value, jlong, jintArray) { set_bytes(env, self, c, script, slot, value); }
void set_variable_object(JNIEnv*, jobject, jlong id, jlong script, jint slot, jlong value) {
    const auto c = context_of(id);
    if (const auto s = c ? find<Script>(*c, script) : Ref<Script>()) set_object(*s.get(), slot, find<Allocation>(*c, value));
}

// ---- Script groups: the kernels one after the other.
template <class T> jlong part_create(JNIEnv* env, jlong id, jlong script, jint slot, jint signature) {
    const auto c = context_of(id);
    if (!c) return 0;
    auto s = find<Script>(*c, script);
    if (!s) return fail(env, "Failed to create KernelID");
    const auto part = make<T>(*c);
    part->script = std::move(s); part->slot = slot; part->signature = signature;
    return give(part);
}
jlong kernel_id(JNIEnv* env, jobject, jlong c, jlong script, jint slot, jint signature) { return part_create<KernelId>(env, c, script, slot, signature); }
jlong field_id(JNIEnv* env, jobject, jlong c, jlong script, jint slot) { return part_create<FieldId>(env, c, script, slot, 0); }
jlong invoke_id(JNIEnv* env, jobject, jlong c, jlong script, jint slot) { return part_create<InvokeId>(env, c, script, slot, 0); }
enum : int { kTakesInput = 1, kGivesOutput = 2 };  // Script.KernelID's signature

jlong group_create(JNIEnv* env, jobject, jlong id, jlongArray kernels, jlongArray from, jlongArray to_kernels, jlongArray to_fields, jlongArray types) {
    const auto c = context_of(id);
    if (!c) return 0;
    const auto k = longs(env, kernels), source = longs(env, from), to_kernel = longs(env, to_kernels), to_field = longs(env, to_fields), type = longs(env, types);
    if (k.empty() || source.size() != type.size() || to_kernel.size() != type.size() || to_field.size() != type.size()) return 0;
    const auto g = make<Group>(*c);
    std::vector<Ref<KernelId>> waiting;
    for (jlong it : k) { waiting.push_back(find<KernelId>(*c, it)); if (!waiting.back()) return 0; }
    for (size_t i = 0; i < type.size(); ++i) {
        Group::Link link{find<KernelId>(*c, source[i]), find<KernelId>(*c, to_kernel[i]), find<FieldId>(*c, to_field[i]), {}};
        const auto t = find<Type>(*c, type[i]);
        if (!link.from || !t || (!link.to_kernel && !link.to_field)) return 0;
        for (const auto& other : g->links) if (other.from.get() == link.from.get()) link.allocation = other.allocation;  // one result for all its readers
        if (!link.allocation) link.allocation = allocate(*c, t, 0, 1);
        if (!link.allocation) return 0;
        g->links.push_back(std::move(link));
    }
    // A script's kernels run once every script it reads from has run its own.
    while (!waiting.empty()) {
        size_t next = waiting.size();
        for (size_t i = 0; i < waiting.size() && next == waiting.size(); ++i) {
            const Script* script = waiting[i]->script.get();
            const bool ready = std::none_of(g->links.begin(), g->links.end(), [&](const auto& link) {
                return (link.to_kernel ? link.to_kernel->script : link.to_field->script).get() == script && link.from->script.get() != script &&
                    std::any_of(waiting.begin(), waiting.end(), [&](const auto& other) { return other->script.get() == link.from->script.get(); });
            });
            if (ready) next = i;
        }
        if (next == waiting.size()) return 0;  // a loop, which Java has refused already
        g->kernels.push_back(waiting[next]);
        waiting.erase(waiting.begin() + static_cast<ptrdiff_t>(next));
    }
    for (const auto& kernel : g->kernels) {
        const auto linked = [&](bool input) { return std::any_of(g->links.begin(), g->links.end(), [&](const auto& link) { return (input ? link.to_kernel : link.from).get() == kernel.get(); }); };
        if ((kernel->signature & kTakesInput) && !linked(true)) g->inputs.push_back({kernel, {}});
        if ((kernel->signature & kGivesOutput) && !linked(false)) g->outputs.push_back({kernel, {}});
    }
    return give(g);
}
void group_set(jlong id, jlong group, jlong kernel, jlong allocation, std::vector<Group::End> Group::*ends) {
    const auto c = context_of(id);
    const auto g = c ? find<Group>(*c, group) : Ref<Group>();
    if (!g) return;
    for (auto& end : g.get()->*ends) if (number(static_cast<Object*>(end.kernel.get())) == kernel) end.allocation = find<Allocation>(*c, allocation);
}
void group_input(JNIEnv*, jobject, jlong c, jlong group, jlong kernel, jlong allocation) { group_set(c, group, kernel, allocation, &Group::inputs); }
void group_output(JNIEnv*, jobject, jlong c, jlong group, jlong kernel, jlong allocation) { group_set(c, group, kernel, allocation, &Group::outputs); }
void group_execute(JNIEnv*, jobject, jlong id, jlong group) {
    const auto c = context_of(id);
    const auto g = c ? find<Group>(*c, group) : Ref<Group>();
    if (!g) return;
    for (const auto& end : g->inputs) if (!end.allocation) { c->error(kErrorBadValue, "ScriptGroup missing input."); return; }
    for (const auto& end : g->outputs) if (!end.allocation) { c->error(kErrorBadValue, "ScriptGroup missing output."); return; }
    for (const auto& kernel : g->kernels) {
        Script& s = *kernel->script.get();
        std::vector<Ref<Allocation>> in;
        Ref<Allocation> out;
        for (const auto& link : g->links) {
            if (link.to_field && link.to_field->script.get() == &s) set_object(s, link.to_field->slot, link.allocation);
            if (link.to_kernel.get() == kernel.get()) in = {link.allocation};
            if (link.from.get() == kernel.get()) out = link.allocation;
        }
        for (const auto& end : g->inputs) if (end.kernel.get() == kernel.get()) in = {end.allocation};
        for (const auto& end : g->outputs) if (end.kernel.get() == kernel.get()) out = end.allocation;
        launch_script(*c, s, kernel->slot, in, out, nullptr);
    }
}
void Closure::set(const Ref<FieldId>& field, jlong value, int size) {
    Global it{field, size < 0 ? find<Allocation>(context, value) : Ref<Allocation>(), value, size};
    for (auto& global : globals) if (global.field.get() == field.get()) { global = std::move(it); return; }
    globals.push_back(std::move(it));
}
jlong closure_create(JNIEnv* env, jobject, jlong id, jlong kernel, jlong result, jlongArray fields, jlongArray values, jintArray sizes, jlongArray, jlongArray) {
    const auto c = context_of(id);
    if (!c) return 0;
    const auto field = longs(env, fields), value = longs(env, values);
    const auto size = ints(env, sizes);
    const auto k = make<Closure>(*c);
    k->kernel = find<KernelId>(*c, kernel);
    k->result = find<Allocation>(*c, result);
    if (!k->kernel || field.size() != value.size() || size.size() != value.size()) return 0;
    for (size_t i = 0; i < value.size(); ++i) {
        if (!field[i]) k->arguments.push_back(size[i] < 0 ? find<Allocation>(*c, value[i]) : Ref<Allocation>());
        else if (const auto f = find<FieldId>(*c, field[i])) k->set(f, value[i], size[i]);
    }
    return give(k);
}
void closure_argument(JNIEnv*, jobject, jlong id, jlong closure, jint index, jlong value, jint size) {
    const auto c = context_of(id);
    const auto k = c ? find<Closure>(*c, closure) : Ref<Closure>();
    if (k && index >= 0 && static_cast<size_t>(index) < k->arguments.size()) k->arguments[static_cast<size_t>(index)] = size < 0 ? find<Allocation>(*c, value) : Ref<Allocation>();
}
void closure_global(JNIEnv*, jobject, jlong id, jlong closure, jlong field, jlong value, jint size) {
    const auto c = context_of(id);
    if (!c) return;
    const auto k = find<Closure>(*c, closure);
    const auto f = find<FieldId>(*c, field);
    if (k && f) k->set(f, value, size);
}
jlong group2_create(JNIEnv* env, jobject, jlong id, jstring, jstring, jlongArray closures) {
    const auto c = context_of(id);
    if (!c) return 0;
    const auto g = make<Group2>(*c);
    for (jlong it : longs(env, closures)) {
        g->closures.push_back(find<Closure>(*c, it));
        if (!g->closures.back()) return fail(env, "ScriptGroup creation failed");
    }
    return give(g);
}
void group2_execute(JNIEnv*, jobject, jlong id, jlong group) {
    const auto c = context_of(id);
    const auto g = c ? find<Group2>(*c, group) : Ref<Group2>();
    if (!g) return;
    for (const auto& k : g->closures) {
        Script& s = *k->kernel->script.get();
        for (const auto& it : k->globals) {
            if (it.size < 0) set_object(s, it.field->slot, it.allocation);
            else set_field(s, it.field->slot, &it.value, std::min<size_t>(static_cast<size_t>(it.size), sizeof it.value));
        }
        launch_script(*c, s, k->kernel->slot, k->arguments, k->result, nullptr);
    }
}

// ---- The table, in the order of RenderScript.java's natives by subject.
#define ADR_RS_GL(name, signature) ADR_THROW(name, signature, "android/renderscript/RSRuntimeException", "RenderScript graphics are not available on this device")
#define ADR_RS_BLAS(name, signature) ADR_THROW(name, signature, "android/renderscript/RSRuntimeException", "ScriptIntrinsicBLAS is not available on this device")
#define ADR_RS_SURFACE(name, signature) ADR_THROW(name, signature, "android/renderscript/RSRuntimeException", "Allocations with a Surface are not available on this device")
const JNINativeMethod methods[] = {
    ADR_ANSWER("_nInit", "()V", 0),
    ADR_ANSWER("rsnSystemGetPointerSize", "()I", 8),
    ADR_ANSWER("nDeviceCreate", "()J", 1),
    ADR_ANSWER("nDeviceDestroy", "(J)V", 0),
    ADR_ANSWER("nDeviceSetConfig", "(JII)V", 0),
    MAKE_JNI_NATIVE_METHOD("rsnContextCreate", "(JIII)J", context_create),
    ADR_ANSWER("rsnContextCreateGL", "(JIIIIIIIIIIIIFI)J", 0),  // RSDriverException, "Failed to create RS context."
    MAKE_JNI_NATIVE_METHOD("rsnContextDestroy", "(J)V", context_destroy),
    ADR_ANSWER("nContextInitToClient", "(J)V", 0),
    MAKE_JNI_NATIVE_METHOD("nContextDeinitToClient", "(J)V", context_close),
    MAKE_JNI_NATIVE_METHOD("nContextPeekMessage", "(J[I)I", peek_message),
    MAKE_JNI_NATIVE_METHOD("nContextGetUserMessage", "(J[I)I", user_message),
    MAKE_JNI_NATIVE_METHOD("nContextGetErrorMessage", "(J)Ljava/lang/String;", error_message),
    MAKE_JNI_NATIVE_METHOD("rsnContextSendMessage", "(JI[I)V", send_message),
    ADR_ANSWER("rsnContextFinish", "(J)V", 0),
    ADR_ANSWER("rsnContextSetPriority", "(JI)V", 0),
    ADR_ANSWER("rsnContextSetCacheDir", "(JLjava/lang/String;)V", 0),
    ADR_ANSWER("rsnContextDump", "(JI)V", 0),
    ADR_ANSWER("rsnContextPause", "(J)V", 0),
    ADR_ANSWER("rsnContextResume", "(J)V", 0),
    MAKE_JNI_NATIVE_METHOD("rsnObjDestroy", "(JJ)V", object_destroy),
    MAKE_JNI_NATIVE_METHOD("rsnAssignName", "(JJ[B)V", assign_name),
    MAKE_JNI_NATIVE_METHOD("rsnGetName", "(JJ)Ljava/lang/String;", get_name),

    MAKE_JNI_NATIVE_METHOD("rsnElementCreate", "(JJIZI)J", element_create),
    MAKE_JNI_NATIVE_METHOD("rsnElementCreate2", "(J[J[Ljava/lang/String;[I)J", element_create_struct),
    MAKE_JNI_NATIVE_METHOD("rsnElementGetNativeData", "(JJ[I)V", element_data),
    MAKE_JNI_NATIVE_METHOD("rsnElementGetSubElements", "(JJ[J[Ljava/lang/String;[I)V", element_fields),
    MAKE_JNI_NATIVE_METHOD("rsnTypeCreate", "(JJIIIZZI)J", type_create),
    MAKE_JNI_NATIVE_METHOD("rsnTypeGetNativeData", "(JJ[J)V", type_data),
    MAKE_JNI_NATIVE_METHOD("rsnSamplerCreate", "(JIIIIIF)J", sampler_create),

    MAKE_JNI_NATIVE_METHOD("rsnAllocationCreateTyped", "(JJIIJ)J", allocation_create),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationCreateFromBitmap", "(JJILandroid/graphics/Bitmap;I)J", allocation_from_bitmap),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationCreateBitmapBackedAllocation", "(JJILandroid/graphics/Bitmap;I)J", allocation_backed),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationCubeCreateFromBitmap", "(JJILandroid/graphics/Bitmap;I)J", allocation_cube),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationCopyFromBitmap", "(JJLandroid/graphics/Bitmap;)V", copy_from_bitmap),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationCopyToBitmap", "(JJLandroid/graphics/Bitmap;)V", copy_to_bitmap),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationData1D", "(JJIIILjava/lang/Object;IIIZ)V", data_1d),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationData2D", "(JJIIIIIILjava/lang/Object;IIIZ)V", data_2d),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationData2D", "(JJIIIIIIJIIII)V", copy_2d),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationData2D", "(JJIIIILandroid/graphics/Bitmap;)V", copy_range_from_bitmap),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationData3D", "(JJIIIIIIILjava/lang/Object;IIIZ)V", data_3d),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationData3D", "(JJIIIIIIIJIIII)V", copy_3d),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationElementData", "(JJIIIII[BI)V", field_write),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationRead", "(JJLjava/lang/Object;IIZ)V", read_all),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationRead1D", "(JJIIILjava/lang/Object;IIIZ)V", read_1d),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationRead2D", "(JJIIIIIILjava/lang/Object;IIIZ)V", read_2d),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationRead3D", "(JJIIIIIIILjava/lang/Object;IIIZ)V", read_3d),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationElementRead", "(JJIIIII[BI)V", field_read),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationGetType", "(JJ)J", allocation_type),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationSyncAll", "(JJI)V", allocation_sync),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationGenerateMipmaps", "(JJ)V", allocation_mips),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationResize1D", "(JJI)V", allocation_resize),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationGetByteBuffer", "(JJ[JIII)Ljava/nio/ByteBuffer;", allocation_buffer),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationAdapterCreate", "(JJJ)J", adapter_create),
    MAKE_JNI_NATIVE_METHOD("rsnAllocationAdapterOffset", "(JJIIIIIIIII)V", adapter_offset),
    ADR_RS_SURFACE("rsnAllocationSetupBufferQueue", "(JJI)V"),
    ADR_RS_SURFACE("rsnAllocationShareBufferQueue", "(JJJ)V"),
    ADR_RS_SURFACE("rsnAllocationGetSurface", "(JJ)Landroid/view/Surface;"),
    ADR_RS_SURFACE("rsnAllocationSetSurface", "(JJLandroid/view/Surface;)V"),
    ADR_RS_SURFACE("rsnAllocationIoSend", "(JJ)V"),
    ADR_RS_SURFACE("rsnAllocationIoReceive", "(JJ)J"),

    // ScriptC: 0 is "Loading of ScriptC script failed.", an RSRuntimeException. There is no compiler of scripts.
    ADR_ANSWER("rsnScriptCCreate", "(JLjava/lang/String;Ljava/lang/String;[BI)J", 0),
    MAKE_JNI_NATIVE_METHOD("rsnScriptIntrinsicCreate", "(JIJ)J", intrinsic_create),
    MAKE_JNI_NATIVE_METHOD("rsnScriptForEach", "(JJI[JJ[B[I)V", for_each),
    MAKE_JNI_NATIVE_METHOD("rsnScriptReduce", "(JJI[JJ[I)V", reduce),
    MAKE_JNI_NATIVE_METHOD("rsnScriptSetVarI", "(JJII)V", set_int),
    MAKE_JNI_NATIVE_METHOD("rsnScriptSetVarJ", "(JJIJ)V", set_long),
    MAKE_JNI_NATIVE_METHOD("rsnScriptSetVarF", "(JJIF)V", set_float),
    MAKE_JNI_NATIVE_METHOD("rsnScriptSetVarD", "(JJID)V", set_double),
    MAKE_JNI_NATIVE_METHOD("rsnScriptSetVarV", "(JJI[B)V", set_bytes),
    MAKE_JNI_NATIVE_METHOD("rsnScriptSetVarVE", "(JJI[BJ[I)V", set_cells),
    MAKE_JNI_NATIVE_METHOD("rsnScriptSetVarObj", "(JJIJ)V", set_variable_object),
    // An intrinsic has no function to invoke, no variable to read and no pointer to bind.
    ADR_ANSWER("rsnScriptGetVarI", "(JJI)I", 0),
    ADR_ANSWER("rsnScriptGetVarJ", "(JJI)J", 0),
    ADR_ANSWER("rsnScriptGetVarF", "(JJI)F", 0),
    ADR_ANSWER("rsnScriptGetVarD", "(JJI)D", 0),
    ADR_ANSWER("rsnScriptGetVarV", "(JJI[B)V", 0),
    ADR_ANSWER("rsnScriptInvoke", "(JJI)V", 0),
    ADR_ANSWER("rsnScriptInvokeV", "(JJI[B)V", 0),
    ADR_ANSWER("rsnScriptBindAllocation", "(JJJI)V", 0),
    ADR_ANSWER("rsnScriptSetTimeZone", "(JJ[B)V", 0),
    MAKE_JNI_NATIVE_METHOD("rsnScriptKernelIDCreate", "(JJII)J", kernel_id),
    MAKE_JNI_NATIVE_METHOD("rsnScriptInvokeIDCreate", "(JJI)J", invoke_id),
    MAKE_JNI_NATIVE_METHOD("rsnScriptFieldIDCreate", "(JJI)J", field_id),
    MAKE_JNI_NATIVE_METHOD("rsnScriptGroupCreate", "(J[J[J[J[J[J)J", group_create),
    MAKE_JNI_NATIVE_METHOD("rsnScriptGroupSetInput", "(JJJJ)V", group_input),
    MAKE_JNI_NATIVE_METHOD("rsnScriptGroupSetOutput", "(JJJJ)V", group_output),
    MAKE_JNI_NATIVE_METHOD("rsnScriptGroupExecute", "(JJ)V", group_execute),
    MAKE_JNI_NATIVE_METHOD("rsnClosureCreate", "(JJJ[J[J[I[J[J)J", closure_create),
    ADR_ANSWER("rsnInvokeClosureCreate", "(JJ[B[J[J[I)J", 0),  // RSRuntimeException, "Failed creating closure."
    MAKE_JNI_NATIVE_METHOD("rsnClosureSetArg", "(JJIJI)V", closure_argument),
    MAKE_JNI_NATIVE_METHOD("rsnClosureSetGlobal", "(JJJJI)V", closure_global),
    MAKE_JNI_NATIVE_METHOD("rsnScriptGroup2Create", "(JLjava/lang/String;Ljava/lang/String;[J)J", group2_create),
    MAKE_JNI_NATIVE_METHOD("rsnScriptGroup2Execute", "(JJ)V", group2_execute),
    ADR_RS_BLAS("rsnScriptIntrinsicBLAS_Single", "(JJIIIIIIIIIFJJFJIIII)V"),
    ADR_RS_BLAS("rsnScriptIntrinsicBLAS_Double", "(JJIIIIIIIIIDJJDJIIII)V"),
    ADR_RS_BLAS("rsnScriptIntrinsicBLAS_Complex", "(JJIIIIIIIIIFFJJFFJIIII)V"),
    ADR_RS_BLAS("rsnScriptIntrinsicBLAS_Z", "(JJIIIIIIIIIDDJJDDJIIII)V"),
    ADR_RS_BLAS("rsnScriptIntrinsicBLAS_BNNM", "(JJIIIJIJIJII)V"),

    ADR_RS_GL("rsnContextSetSurface", "(JIILandroid/view/Surface;)V"),
    ADR_RS_GL("rsnContextSetSurfaceTexture", "(JIILandroid/graphics/SurfaceTexture;)V"),
    ADR_RS_GL("rsnContextBindRootScript", "(JJ)V"),
    ADR_RS_GL("rsnContextBindSampler", "(JII)V"),
    ADR_RS_GL("rsnContextBindProgramStore", "(JJ)V"),
    ADR_RS_GL("rsnContextBindProgramFragment", "(JJ)V"),
    ADR_RS_GL("rsnContextBindProgramVertex", "(JJ)V"),
    ADR_RS_GL("rsnContextBindProgramRaster", "(JJ)V"),
    ADR_RS_GL("rsnFileA3DCreateFromFile", "(JLjava/lang/String;)J"),
    ADR_RS_GL("rsnFileA3DCreateFromAssetStream", "(JJ)J"),
    ADR_RS_GL("rsnFileA3DCreateFromAsset", "(JLandroid/content/res/AssetManager;Ljava/lang/String;)J"),
    ADR_RS_GL("rsnFileA3DGetNumIndexEntries", "(JJ)I"),
    ADR_RS_GL("rsnFileA3DGetIndexEntries", "(JJI[I[Ljava/lang/String;)V"),
    ADR_RS_GL("rsnFileA3DGetEntryByIndex", "(JJI)J"),
    ADR_RS_GL("rsnFontCreateFromFile", "(JLjava/lang/String;FI)J"),
    ADR_RS_GL("rsnFontCreateFromAssetStream", "(JLjava/lang/String;FIJ)J"),
    ADR_RS_GL("rsnFontCreateFromAsset", "(JLandroid/content/res/AssetManager;Ljava/lang/String;FI)J"),
    ADR_RS_GL("rsnProgramStoreCreate", "(JZZZZZZIII)J"),
    ADR_RS_GL("rsnProgramRasterCreate", "(JZI)J"),
    ADR_RS_GL("rsnProgramFragmentCreate", "(JLjava/lang/String;[Ljava/lang/String;[J)J"),
    ADR_RS_GL("rsnProgramVertexCreate", "(JLjava/lang/String;[Ljava/lang/String;[J)J"),
    ADR_RS_GL("rsnProgramBindConstants", "(JJIJ)V"),
    ADR_RS_GL("rsnProgramBindTexture", "(JJIJ)V"),
    ADR_RS_GL("rsnProgramBindSampler", "(JJIJ)V"),
    ADR_RS_GL("rsnMeshCreate", "(J[J[J[I)J"),
    ADR_RS_GL("rsnMeshGetVertexBufferCount", "(JJ)I"),
    ADR_RS_GL("rsnMeshGetIndexCount", "(JJ)I"),
    ADR_RS_GL("rsnMeshGetVertices", "(JJ[JI)V"),
    ADR_RS_GL("rsnMeshGetIndices", "(JJ[J[II)V"),
};
}  // namespace

bool AndroDosRegisterRenderScript(JNIEnv* env) {
    ScopedLocalRef<jclass> type(env, env->FindClass("android/renderscript/RenderScript"));
    const bool bound = type.get() && env->RegisterNatives(type.get(), methods, static_cast<jint>(std::size(methods))) == JNI_OK && !env->ExceptionCheck();
    if (!bound) std::fputs("ANDRODOS_RENDERSCRIPT_UNBOUND\n", stderr);
    return bound;
}
