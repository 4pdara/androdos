// SPDX-License-Identifier: Apache-2.0
// The app's environment (guest_environment.hpp): one table for Java and native
// code, kept apart from the Windows process environment, which holds the
// engine's host values.
#include "guest_environment.hpp"
#include <atomic>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {
// The boot jars this engine runs (boot/*.jar in the runtime), named where an
// Android 16 device has them, in derive_classpath's order (ART module,
// platform, i18n module, Conscrypt module).
constexpr const char* kBootClassPath=
    "/apex/com.android.art/javalib/core-oj.jar:/apex/com.android.art/javalib/core-libart.jar:"
    "/apex/com.android.art/javalib/okhttp.jar:/apex/com.android.art/javalib/bouncycastle.jar:"
    "/apex/com.android.art/javalib/apache-xml.jar:/system/framework/framework.jar:"
    "/apex/com.android.i18n/javalib/core-icu4j.jar:/apex/com.android.conscrypt/javalib/conscrypt.jar";
struct State {
    std::mutex lock;
    std::vector<std::string> entries;
    char** current=nullptr;
    // A new array of copies. Arrays are never freed: a caller (the original
    // libc.so's environ, ProcessEnvironment's loop) may still read an older
    // one, as with a C library's environ after setenv.
    void publish() {
        auto** array=new char*[entries.size()+1];
        for(size_t i=0;i<entries.size();++i) {
            array[i]=new char[entries[i].size()+1];
            std::memcpy(array[i],entries[i].c_str(),entries[i].size()+1);
        }
        array[entries.size()]=nullptr;
        current=array;
    }
};
State& state() {
    // Never destroyed: threads may read the environment while the process ends.
    static State* value=[] {
        auto* s=new State;
        s->entries={
            // init's PATH (bionic libc/include/paths.h, _PATH_DEFPATH).
            "PATH=/product/bin:/apex/com.android.runtime/bin:/apex/com.android.art/bin:/apex/com.android.virt/bin:"
            "/system_ext/bin:/system/bin:/system/xbin:/odm/bin:/vendor/bin:/vendor/xbin",
            // system/core rootdir/init.environ.rc.in.
            "ANDROID_BOOTLOGO=1","ANDROID_ROOT=/system","ANDROID_ASSETS=/system/app","ANDROID_DATA=/data",
            "ANDROID_STORAGE=/storage","ANDROID_ART_ROOT=/apex/com.android.art","ANDROID_I18N_ROOT=/apex/com.android.i18n",
            "ANDROID_TZDATA_ROOT=/apex/com.android.tzdata","EXTERNAL_STORAGE=/sdcard","ASEC_MOUNTPOINT=/mnt/asec",
            // system/core rootdir/init.rc.
            "DOWNLOAD_CACHE=/data/cache",
            // derive_classpath (loaded by init.rc's load_exports).
            std::string("BOOTCLASSPATH=")+kBootClassPath,std::string("DEX2OATBOOTCLASSPATH=")+kBootClassPath};
        s->publish();
        return s;
    }();
    return *value;
}
}

extern "C" char** AndroDosArtVmGuestEnviron() {
    auto& s=state();std::lock_guard<std::mutex> guard(s.lock);
    return s.current;
}

namespace {
std::atomic<const adr_guest_environment::Library*> app_library{nullptr};
int set_in_table(const char* name,const char* value,int overwrite) {
    auto& s=state();std::lock_guard<std::mutex> guard(s.lock);
    const std::string prefix=std::string(name)+"=";
    size_t found=s.entries.size();
    for(size_t i=0;i<s.entries.size();++i)if(s.entries[i].compare(0,prefix.size(),prefix)==0){found=i;break;}
    if(!value) {
        if(found==s.entries.size())return 0;
        s.entries.erase(s.entries.begin()+static_cast<std::ptrdiff_t>(found));
    } else {
        if(found!=s.entries.size() && !overwrite)return 0;
        if(found==s.entries.size())s.entries.push_back(prefix+value);
        else s.entries[found]=prefix+value;
    }
    s.publish();
    return 0;
}
}
void adr_guest_environment::use_library(const Library* library){app_library.store(library,std::memory_order_release);}
extern "C" int AndroDosArtVmGuestSetenv(const char* name,const char* value,int overwrite) {
    if(!name || !*name || std::strchr(name,'='))return EINVAL;
    // The table first: a C library that starts now copies it. One that runs already has its own
    // copy, and is told as well (outside the table's lock: it runs the app's code).
    const int error=set_in_table(name,value,overwrite);
    if(!error)if(const auto* library=app_library.load(std::memory_order_acquire))library->set(name,value,overwrite);
    return error;
}
extern "C" const char* AndroDosArtVmGuestGetenv(const char* name) {
    if(!name || !*name || std::strchr(name,'='))return nullptr;
    const char* value=nullptr;
    if(const auto* library=app_library.load(std::memory_order_acquire))if(library->get(name,&value))return value;
    return adr_guest_environment::find(AndroDosArtVmGuestEnviron(),name);
}
