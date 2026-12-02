#include "compat/dlfcn.h"
#include <windows.h>
#include <pthread.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {
unsigned checks=0;
std::atomic<unsigned> errors{0};
void check(bool value,const char* what) {
    ++checks;if(!value){const char* error=dlerror();std::fprintf(stderr,"FAIL %s: %s\n",what,error ? error : "no loader diagnostic");std::exit(1);}
}
using Answer=int(*)(int);
void* worker(void*) {
    for(unsigned i=0;i<128;++i) {
        if(dlerror()!=nullptr)errors.fetch_add(1);
        auto* handle=dlopen("loader-fixture.dll",RTLD_NOW|RTLD_LOCAL);
        if(!handle){errors.fetch_add(1);continue;}
        auto answer=reinterpret_cast<Answer>(dlsym(handle,"androdos_vm_loader_answer"));
        if(!answer || answer(static_cast<int>(i))!=static_cast<int>(i)+42)errors.fetch_add(1);
        if(dlsym(handle,"not_an_export")!=nullptr)errors.fetch_add(1);
        if(dlerror()==nullptr || dlerror()!=nullptr)errors.fetch_add(1);
        if(dlclose(handle)!=0)errors.fetch_add(1);
    }
    return nullptr;
}
}
int main() {
    check(dlerror()==nullptr,"initial error state");
    check(dlopen("loader-fixture.dll",RTLD_LAZY|RTLD_NOW)==nullptr && dlerror()!=nullptr,"reject conflicting binding flags");
    check(dlopen(".\\loader-fixture.dll",RTLD_NOW)==nullptr && dlerror()!=nullptr,"reject relative paths");
    check(dlopen("\xff",RTLD_NOW)==nullptr && dlerror()!=nullptr,"reject malformed UTF-8");
    auto* local=dlopen("loader-fixture.dll",RTLD_NOW|RTLD_LOCAL);
    check(local!=nullptr,"load local PE");
    auto answer=reinterpret_cast<Answer>(dlsym(local,"androdos_vm_loader_answer"));
    check(answer && answer(1)==43,"call actual PE export");
    Dl_info info{};
    check(dladdr(reinterpret_cast<void*>(answer),&info)==1 && info.dli_fbase && info.dli_fname &&
          std::strstr(info.dli_fname,"loader-fixture.dll") && !info.dli_sname && !info.dli_saddr,"actual PE address and path");
    check(dlsym(RTLD_DEFAULT,"androdos_vm_loader_answer")==nullptr && dlerror()!=nullptr,"local image outside default scope");
    auto* global=dlopen("loader-fixture.dll",RTLD_NOW|RTLD_GLOBAL);
    check(global && dlsym(RTLD_DEFAULT,"androdos_vm_loader_answer")==reinterpret_cast<void*>(answer),"promote global scope");
    auto* scope=dlopen(nullptr,RTLD_NOW);
    check(scope && dlsym(scope,"androdos_vm_loader_answer")==reinterpret_cast<void*>(answer),"null-path default scope");
    check(dlclose(global)==0 && dlsym(RTLD_DEFAULT,"androdos_vm_loader_answer")==reinterpret_cast<void*>(answer),
          "global visibility retained with local reference");
    check(dlclose(local)==0 && dlclose(scope)==0,"close ordinary references");
    check(GetModuleHandleW(L"loader-fixture.dll")==nullptr,"ordinary image actually unloaded");
    check(dlsym(RTLD_DEFAULT,"androdos_vm_loader_answer")==nullptr && dlerror()!=nullptr,"unloaded image removed from scope");
    check(dlclose(reinterpret_cast<void*>(1))==-1 && dlerror()!=nullptr,"reject foreign handle");
    // A library present only in CWD must not enter the host VM loader's scope.
    wchar_t old[32768]{},temp[32768]{},directory[32768]{};
    check(GetCurrentDirectoryW(32768,old)!=0 && GetTempPathW(32768,temp)!=0 &&
          GetTempFileNameW(temp,L"adv",0,directory)!=0 && DeleteFileW(directory) &&
          CreateDirectoryW(directory,nullptr),"create private CWD fixture");
    // Executable fixtures live beside this probe, not necessarily its invocation directory.
    wchar_t executable[32768]{};
    check(GetModuleFileNameW(nullptr,executable,32768)!=0,"probe path");
    std::wstring fixture=executable;fixture.resize(fixture.find_last_of(L"\\/")+1);fixture+=L"loader-fixture.dll";
    const std::wstring placed=std::wstring(directory)+L"\\cwd-only.dll";
    check(CopyFileW(fixture.c_str(),placed.c_str(),TRUE) && SetCurrentDirectoryW(directory),"place CWD-only module");
    check(dlopen("cwd-only.dll",RTLD_NOW)==nullptr && dlerror()!=nullptr,"exclude current directory from module search");
    check(SetCurrentDirectoryW(old) && DeleteFileW(placed.c_str()) && RemoveDirectoryW(directory),"restore CWD and remove fixture");
    pthread_t workers[8];
    for(auto& thread:workers)check(pthread_create(&thread,nullptr,worker,nullptr)==0,"start loader worker");
    for(auto thread:workers)check(pthread_join(thread,nullptr)==0,"join loader worker");
    check(errors.load()==0 && dlerror()==nullptr,"concurrent loads and per-thread diagnostics");
    check(GetModuleHandleW(L"loader-fixture.dll")==nullptr,"concurrent references all unloaded");
    std::vector<void*> handles;
    for(unsigned i=0;i<512;++i){auto* handle=dlopen("loader-fixture.dll",RTLD_NOW);check(handle!=nullptr,"bounded handle admission");handles.push_back(handle);}
    check(dlopen("loader-fixture.dll",RTLD_NOW)==nullptr && dlerror()!=nullptr,"enforce handle limit");
    for(auto* handle:handles)check(dlclose(handle)==0,"release bounded handles");
    auto* retained=dlopen("loader-fixture.dll",RTLD_NOW|RTLD_GLOBAL|RTLD_NODELETE);
    check(retained && dlclose(retained)==0,"nodelete close");
    auto retained_answer=reinterpret_cast<Answer>(dlsym(RTLD_DEFAULT,"androdos_vm_loader_answer"));
    check(retained_answer && retained_answer(0)==42 && GetModuleHandleW(L"loader-fixture.dll")!=nullptr,"nodelete retains real image and scope");
    std::printf("{\"passed\":true,\"checks\":%u,\"concurrent_loads\":1024,\"pe_modules_only\":true,"
                "\"art_vm_created\":false,\"java_executed\":false}\n",checks);
}
