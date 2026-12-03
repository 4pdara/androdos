#include "file_platform.h"
#include <windows.h>
#include <cerrno>
#include <new>
#include <vector>

namespace art::windows {
namespace {
struct OwnedHandle {
    HANDLE value;
    ~OwnedHandle(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
};
}
bool CanonicalPath(const std::string& path,std::string* result) {
    if(!result || path.empty() || path.find('\0')!=std::string::npos){errno=EINVAL;return false;}
    try {
        const int chars=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path.c_str(),-1,nullptr,0);
        if(chars<=0 || chars>32768){errno=EINVAL;return false;}
        std::vector<wchar_t> wide(static_cast<size_t>(chars));
        if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path.c_str(),-1,wide.data(),chars)){errno=EINVAL;return false;}
        OwnedHandle handle{CreateFileW(wide.data(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                                      nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr)};
        if(handle.value==INVALID_HANDLE_VALUE){errno=GetLastError()==ERROR_FILE_NOT_FOUND ? ENOENT : EACCES;return false;}
        std::vector<wchar_t> final_path(32768);
        const auto length=GetFinalPathNameByHandleW(handle.value,final_path.data(),static_cast<DWORD>(final_path.size()),
                                                  FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
        if(length==0 || length>=final_path.size()){errno=ENAMETOOLONG;return false;}
        const int bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,final_path.data(),length,nullptr,0,nullptr,nullptr);
        if(bytes<=0){errno=EINVAL;return false;}
        std::string encoded(static_cast<size_t>(bytes),'\0');
        if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,final_path.data(),length,encoded.data(),bytes,nullptr,nullptr)){
            errno=EINVAL;return false;
        }
        *result=std::move(encoded);return true;
    } catch(const std::bad_alloc&){errno=ENOMEM;return false;}
}
bool ReadProcessBytes(const void* address,void* output,size_t bytes) noexcept {
    if(bytes==0)return true;
    if(!address || !output){errno=EINVAL;return false;}
    SIZE_T copied=0;
    if(!ReadProcessMemory(GetCurrentProcess(),address,output,bytes,&copied) || copied!=bytes){errno=EFAULT;return false;}
    return true;
}
CodeRange NativeImageCodeRange(const void* address) noexcept {
    if(!address)return {};
    HMODULE module=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,reinterpret_cast<LPCWSTR>(address),&module))return {};
    MEMORY_BASIC_INFORMATION info{};
    const auto queried=VirtualQuery(address,&info,sizeof(info));
    const bool executable=info.Protect==PAGE_EXECUTE || info.Protect==PAGE_EXECUTE_READ;
    const bool valid=queried==sizeof(info) && info.AllocationBase==module && info.State==MEM_COMMIT &&
                     info.Type==MEM_IMAGE && executable;
    FreeLibrary(module);
    return valid ? CodeRange{static_cast<const uint8_t*>(info.BaseAddress),info.RegionSize} : CodeRange{};
}
}
