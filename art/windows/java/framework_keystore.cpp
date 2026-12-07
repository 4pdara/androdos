// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// com.androdos.host.HostKeystoreVault natives: Windows DPAPI for the host
// keystore's per-app master key (art/framework/KEYSTORE-HOST.md). The key is
// protected for the current Windows user (CryptProtectData, no UI, the app's
// entropy) and unprotected the same way. crypt32.dll is loaded from System32
// on first use, so the engine imports nothing new. Every failure is thrown as
// an IOException with the Windows error code; nothing falls back to storing
// the key unprotected. Plaintext copies made here are wiped before release.
#include <windows.h>
#include <dpapi.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <cstdio>
#include <vector>

namespace {
using ProtectData=BOOL(WINAPI*)(DATA_BLOB*,LPCWSTR,DATA_BLOB*,PVOID,CRYPTPROTECT_PROMPTSTRUCT*,DWORD,DATA_BLOB*);
using UnprotectData=BOOL(WINAPI*)(DATA_BLOB*,LPWSTR*,DATA_BLOB*,PVOID,CRYPTPROTECT_PROMPTSTRUCT*,DWORD,DATA_BLOB*);
struct Dpapi{ProtectData protect;UnprotectData unprotect;DWORD error;};

const Dpapi& dpapi() {
    static const Dpapi api=[]{
        Dpapi d{nullptr,nullptr,0};
        HMODULE module=LoadLibraryExW(L"crypt32.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!module){d.error=GetLastError();return d;}
        d.protect=reinterpret_cast<ProtectData>(reinterpret_cast<void*>(GetProcAddress(module,"CryptProtectData")));
        d.unprotect=reinterpret_cast<UnprotectData>(reinterpret_cast<void*>(GetProcAddress(module,"CryptUnprotectData")));
        if(!d.protect || !d.unprotect)d.error=GetLastError();
        return d;
    }();
    return api;
}

void throw_io(JNIEnv* env,const char* what,DWORD error) {
    char message[160];
    std::snprintf(message,sizeof(message),"%s failed (Windows error %lu)",what,static_cast<unsigned long>(error));
    jclass type=env->FindClass("java/io/IOException");
    if(type){env->ThrowNew(type,message);env->DeleteLocalRef(type);}
}

bool copy_in(JNIEnv* env,jbyteArray array,std::vector<BYTE>& out) {
    if(!array){
        jclass type=env->FindClass("java/lang/NullPointerException");
        if(type){env->ThrowNew(type,"DPAPI input");env->DeleteLocalRef(type);}
        return false;
    }
    const jsize length=env->GetArrayLength(array);
    out.resize(static_cast<size_t>(length)+1);  // Never empty: DATA_BLOB needs a buffer.
    if(length>0)env->GetByteArrayRegion(array,0,length,reinterpret_cast<jbyte*>(out.data()));
    out.resize(static_cast<size_t>(length));
    return !env->ExceptionCheck();
}

jbyteArray copy_out(JNIEnv* env,const BYTE* data,DWORD length) {
    jbyteArray result=env->NewByteArray(static_cast<jsize>(length));
    if(result && length>0)env->SetByteArrayRegion(result,0,static_cast<jsize>(length),reinterpret_cast<const jbyte*>(data));
    return result;
}

DATA_BLOB blob(std::vector<BYTE>& bytes) {
    DATA_BLOB b{};
    b.cbData=static_cast<DWORD>(bytes.size());
    b.pbData=bytes.empty()?nullptr:bytes.data();
    return b;
}

// static byte[] protect(byte[] data, byte[] entropy)
jbyteArray vault_protect(JNIEnv* env,jclass,jbyteArray data,jbyteArray entropy) {
    std::vector<BYTE> plain,extra;
    if(!copy_in(env,data,plain) || !copy_in(env,entropy,extra))return nullptr;
    const Dpapi& api=dpapi();
    if(!api.protect){throw_io(env,"Loading crypt32.dll",api.error);return nullptr;}
    DATA_BLOB in=blob(plain),salt=blob(extra),out{};
    const BOOL ok=api.protect(&in,L"AndroDos keystore",&salt,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out);
    const DWORD error=ok?0:GetLastError();
    SecureZeroMemory(plain.data(),plain.size());
    if(!ok){throw_io(env,"CryptProtectData",error);return nullptr;}
    jbyteArray result=copy_out(env,out.pbData,out.cbData);
    LocalFree(out.pbData);
    return result;
}

// static byte[] unprotect(byte[] blob, byte[] entropy)
jbyteArray vault_unprotect(JNIEnv* env,jclass,jbyteArray sealed,jbyteArray entropy) {
    std::vector<BYTE> data,extra;
    if(!copy_in(env,sealed,data) || !copy_in(env,entropy,extra))return nullptr;
    const Dpapi& api=dpapi();
    if(!api.unprotect){throw_io(env,"Loading crypt32.dll",api.error);return nullptr;}
    DATA_BLOB in=blob(data),salt=blob(extra),out{};
    if(!api.unprotect(&in,nullptr,&salt,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out)){
        throw_io(env,"CryptUnprotectData",GetLastError());return nullptr;
    }
    jbyteArray result=copy_out(env,out.pbData,out.cbData);
    SecureZeroMemory(out.pbData,out.cbData);
    LocalFree(out.pbData);
    return result;
}

JNINativeMethod vault_methods[]={
    MAKE_JNI_NATIVE_METHOD("protect","([B[B)[B",vault_protect),
    MAKE_JNI_NATIVE_METHOD("unprotect","([B[B)[B",vault_unprotect),
};
}

// Registered by the activity host (framework_activity.cpp) with the host jar's other natives.
bool AndroDosRegisterHostKeystore(JNIEnv* env) {
    auto type=env->FindClass("com/androdos/host/HostKeystoreVault");if(!type)return false;
    const bool okay=env->RegisterNatives(type,vault_methods,sizeof(vault_methods)/sizeof(vault_methods[0]))==JNI_OK;
    env->DeleteLocalRef(type);return okay && !env->ExceptionCheck();
}
