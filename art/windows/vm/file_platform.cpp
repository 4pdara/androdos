#include "file_platform.h"
#include <windows.h>
#include <cerrno>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>
#include "../java/guest_system_mount.hpp"

namespace art::windows {
namespace {
struct OwnedHandle {
    HANDLE value;
    ~OwnedHandle(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
};
// Whether this process is an app's (an AppContainer token).
bool app_container() {
    static const bool contained=[] {
        HANDLE token=nullptr;DWORD value=0,size=0;
        if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))return false;
        const bool ok=GetTokenInformation(token,TokenIsAppContainer,&value,sizeof(value),&size)!=FALSE;
        CloseHandle(token);return ok && value!=0;
    }();
    return contained;
}
}
bool CanonicalPath(const std::string& path,std::string* result) {
    if(!result || path.empty() || path.find('\0')!=std::string::npos){errno=EINVAL;return false;}
    try {
        const int chars=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path.c_str(),-1,nullptr,0);
        if(chars<=0 || chars>32768){errno=EINVAL;return false;}
        std::vector<wchar_t> wide(static_cast<size_t>(chars));
        if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path.c_str(),-1,wide.data(),chars)){errno=EINVAL;return false;}
        // Guest names resolve in the guest file system, as the Java file
        // natives resolve them (/system read-only, the app's /data and shared
        // storage, the rest below the runtime directory): a guest path never
        // names the drive root's own directories (8.3 short names included),
        // and a Windows alias of a mount name is refused.
        std::wstring name(wide.data());
        if(adr_system_mount::translate(name)!=ERROR_SUCCESS){errno=EINVAL;return false;}
        OwnedHandle handle{CreateFileW(name.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                                      nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr)};
        if(handle.value==INVALID_HANDLE_VALUE){errno=GetLastError()==ERROR_FILE_NOT_FOUND ? ENOENT : EACCES;return false;}
        // Inside the app's AppContainer the DOS drive name of a handle is refused
        // (VOLUME_NAME_DOS: access denied): the guest name comes from the NT and
        // volume-relative names on the runtime directory's volume.
        if(app_container()) {
            std::wstring guest;
            if(!adr_system_mount::restore_handle(handle.value,guest)){errno=ENOENT;return false;}
            const int size=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,guest.data(),static_cast<int>(guest.size()),nullptr,0,nullptr,nullptr);
            if(size<=0){errno=EINVAL;return false;}
            std::string text(static_cast<size_t>(size),'\0');
            WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,guest.data(),static_cast<int>(guest.size()),text.data(),size,nullptr,nullptr);
            *result=std::move(text);return true;
        }
        std::vector<wchar_t> final_path(32768);
        const auto length=GetFinalPathNameByHandleW(handle.value,final_path.data(),static_cast<DWORD>(final_path.size()),
                                                  FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
        if(length==0 || length>=final_path.size()){errno=ENAMETOOLONG;return false;}
        std::wstring resolved(final_path.data(),length);
        // A file inside the guest file system keeps its guest name (as
        // realpath does on a device), compared in the canonical handle
        // namespace: long names, so an 8.3 spelling of the runtime directory
        // cannot leak a host path. In the app's AppContainer process nothing
        // else is answered (ART's own relative names with ".." could
        // otherwise name the host); tools outside one (dex2oat) keep the
        // drive path.
        bool restored=false;
        if(resolved.rfind(L"\\\\?\\",0)==0 && resolved.size()>6 && resolved[5]==L':') {
            std::wstring drive_path=resolved.substr(4);
            if(adr_system_mount::restore(drive_path)){resolved=std::move(drive_path);restored=true;}
        }
        if(!restored && app_container()){errno=ENOENT;return false;}
        const int bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,resolved.data(),static_cast<int>(resolved.size()),nullptr,0,nullptr,nullptr);
        if(bytes<=0){errno=EINVAL;return false;}
        std::string encoded(static_cast<size_t>(bytes),'\0');
        if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,resolved.data(),static_cast<int>(resolved.size()),encoded.data(),bytes,nullptr,nullptr)){
            errno=EINVAL;return false;
        }
        *result=std::move(encoded);return true;
    } catch(const std::bad_alloc&){errno=ENOMEM;return false;}
    catch(const std::exception&){errno=EINVAL;return false;}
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
