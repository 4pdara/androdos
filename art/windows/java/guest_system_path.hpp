// SPDX-License-Identifier: Apache-2.0
// Lexical model for one read-only /system mount. Windows ACLs and admitted
// handles remain the security boundary. This is not a general guest VFS.
#pragma once
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace adr_system_path {
inline bool separator(wchar_t value) {return value==L'/' || value==L'\\';}
inline std::wstring checked_root(std::wstring_view root) {
    if(root.size()<3 || !((root[0]>=L'A' && root[0]<=L'Z') || (root[0]>=L'a' && root[0]<=L'z')) ||
       root[1]!=L':' || !separator(root[2]) || root.find(L'\0')!=root.npos || root.find(L':',2)!=root.npos)
        throw std::invalid_argument("System mount requires a trusted absolute disk directory");
    std::wstring result(root);for(auto& c:result)if(separator(c))c=L'\\';
    while(result.size()>3 && result.back()==L'\\')result.pop_back();
    return result;
}
inline std::optional<std::wstring> to_host(std::wstring_view path,std::wstring_view system_directory) {
    if(path.empty() || !separator(path.front()) || (path.size()>1 && separator(path[1])))return {};
    if(path.find(L'\0')!=path.npos || path.find(L':')!=path.npos)return {};
    std::vector<std::wstring_view> pieces;
    for(size_t start=1;start<path.size();) {
        size_t end=start;while(end<path.size() && !separator(path[end]))++end;
        const auto part=path.substr(start,end-start);
        if(part==L"..") {if(!pieces.empty())pieces.pop_back();}
        else if(!part.empty() && part!=L".")pieces.push_back(part);
        start=end+1;
    }
    if(pieces.empty() || pieces.front()!=L"system")return {};
    auto result=checked_root(system_directory);
    for(size_t i=1;i<pieces.size();++i){if(result.back()!=L'\\')result+=L'\\';result+=pieces[i];}
    return result;
}
inline std::optional<std::wstring> to_guest(std::wstring_view canonical_host,std::wstring_view canonical_system_directory) {
    // Callers supply paths in the same canonical Windows handle namespace.
    // No case folding, drive aliases or string-prefix identity is invented.
    auto root=checked_root(canonical_system_directory);
    if(canonical_host.size()<root.size() || canonical_host.substr(0,root.size())!=root ||
       (canonical_host.size()>root.size() && !separator(canonical_host[root.size()])))return {};
    std::wstring result=L"/system";result+=canonical_host.substr(root.size());
    for(auto& c:result)if(c==L'\\')c=L'/';
    return result;
}
}
