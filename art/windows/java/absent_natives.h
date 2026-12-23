// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Natives of a device feature that this machine does not have. The answer is
// the one a device without the feature gives, never a crash:
//   ADR_ANSWER("isUltrasoundSupported","()Z",JNI_FALSE)   a constant, null (0) or nothing
//   ADR_THROW("nativeInit","(I)J","java/io/IOException","text")
// The C++ function is made from the descriptor, so it is always the right type;
// the registration macros still check it.
#pragma once
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace adr_absent {
template <size_t N> struct Text {
    char value[N]{};
    consteval Text(const char (&text)[N]) { for (size_t i = 0; i < N; ++i) value[i] = text[i]; }
    // Where parameter `index` starts; the return type is the one after the last parameter.
    consteval size_t at(size_t index) const {
        size_t i = 1;
        for (; index; --index) i = next(i);
        return value[i] == ')' ? i + 1 : i;
    }
    consteval size_t count() const {
        size_t n = 0;
        for (size_t i = 1; value[i] != ')'; i = next(i)) ++n;
        return n;
    }
    consteval char kind(size_t i) const {
        if (value[i] == '[') return value[i + 1] == 'L' || value[i + 1] == '[' ? 'O' : static_cast<char>(value[i + 1] + 32);  // [I is i
        return value[i] == 'L' && is(i, "Ljava/lang/String;") ? 'T' : value[i] == 'L' && is(i, "Ljava/lang/Class;") ? 'K' : value[i];
    }
private:
    consteval bool is(size_t i, const char* name) const {
        for (; *name; ++name, ++i) if (value[i] != *name) return false;
        return true;
    }
    consteval size_t next(size_t i) const {
        while (value[i] == '[') ++i;
        if (value[i] == 'L') while (value[i] != ';') ++i;
        return i + 1;
    }
};
template <char> struct Kind;
template <> struct Kind<'V'> { using type = void; };
template <> struct Kind<'Z'> { using type = jboolean; };
template <> struct Kind<'B'> { using type = jbyte; };
template <> struct Kind<'C'> { using type = jchar; };
template <> struct Kind<'S'> { using type = jshort; };
template <> struct Kind<'I'> { using type = jint; };
template <> struct Kind<'J'> { using type = jlong; };
template <> struct Kind<'F'> { using type = jfloat; };
template <> struct Kind<'D'> { using type = jdouble; };
template <> struct Kind<'L'> { using type = jobject; };
template <> struct Kind<'T'> { using type = jstring; };
template <> struct Kind<'K'> { using type = jclass; };
template <> struct Kind<'O'> { using type = jobjectArray; };
template <> struct Kind<'z'> { using type = jbooleanArray; };
template <> struct Kind<'b'> { using type = jbyteArray; };
template <> struct Kind<'c'> { using type = jcharArray; };
template <> struct Kind<'s'> { using type = jshortArray; };
template <> struct Kind<'i'> { using type = jintArray; };
template <> struct Kind<'j'> { using type = jlongArray; };
template <> struct Kind<'f'> { using type = jfloatArray; };
template <> struct Kind<'d'> { using type = jdoubleArray; };
template <Text S, size_t I> using At = typename Kind<S.kind(S.at(I))>::type;

// Written without a comma outside a string: the registration macros take each as one argument.
template <Text S, class = std::make_index_sequence<S.count()>> struct Answer;
template <Text S, size_t... I> struct Answer<S, std::index_sequence<I...>> {
    using Result = At<S, S.count()>;
    template <auto V> struct With {
        static Result call(JNIEnv*, jobject, At<S, I>...) {
            if constexpr (std::is_pointer_v<Result>) { static_assert(V == 0); return nullptr; }
            else if constexpr (!std::is_void_v<Result>) return static_cast<Result>(V);
        }
    };
    template <Text Type> struct Throw {
        template <Text Message> struct With {
            static Result call(JNIEnv* env, jobject, At<S, I>...) {
                if (jclass type = env->FindClass(Type.value)) env->ThrowNew(type, Message.value);
                if constexpr (!std::is_void_v<Result>) return Result{};
            }
        };
    };
};
}  // namespace adr_absent
#define ADR_ANSWER(name, signature, answer) MAKE_JNI_NATIVE_METHOD(name, signature, adr_absent::Answer<signature>::With<answer>::call)
#define ADR_THROW(name, signature, type, message) MAKE_JNI_NATIVE_METHOD(name, signature, adr_absent::Answer<signature>::Throw<type>::With<message>::call)
