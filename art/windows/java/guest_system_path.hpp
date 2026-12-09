// SPDX-License-Identifier: Apache-2.0
// Lexical model for the guest mounts (read-only /system, the app's /data). Windows ACLs and admitted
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
// Win32 trims trailing dots/spaces from components and compares names without
// case, so "/System", "/system./x" or "/system/.. " could otherwise name the
// mount (or its parent) differently from this lexical model.
inline bool ascii_iequal(std::wstring_view a,std::wstring_view b) {
    if(a.size()!=b.size())return false;
    for(size_t i=0;i<a.size();++i){auto x=a[i],y=b[i];if(x>=L'A' && x<=L'Z')x+=32;if(y>=L'A' && y<=L'Z')y+=32;if(x!=y)return false;}
    return true;
}
inline std::wstring_view win32_trimmed(std::wstring_view part) {
    while(!part.empty() && (part.back()==L'.' || part.back()==L' '))part.remove_suffix(1);
    return part;
}
inline bool ambiguous_component(std::wstring_view part) {
    if(part==L"." || part==L"..")return false;
    for(auto c:part)if(c<0x20)return true;
    return part.back()==L'.' || part.back()==L' ' || part.find_first_of(L"*?\"<>|")!=part.npos;
}
enum class Mapping {unmapped,mapped,rejected};
struct Translation {Mapping kind=Mapping::unmapped;std::wstring path;};
// A path under the mount named `name` ("/<name>/..."), lexically resolved,
// mapped below `directory`. The same rules hold for every mount: only the
// exact spelling of the name maps, Windows aliases and ambiguous components
// are refused, and ".." never leaves the mount.
inline Translation translate_named(std::wstring_view path,std::wstring_view name,std::wstring_view directory) {
    if(path.empty() || !separator(path.front()) || (path.size()>1 && separator(path[1])))return {};
    if(path.find(L'\0')!=path.npos || path.find(L':')!=path.npos)return {};
    std::vector<std::wstring_view> pieces;bool ambiguous=false;
    for(size_t start=1;start<path.size();) {
        size_t end=start;while(end<path.size() && !separator(path[end]))++end;
        const auto part=path.substr(start,end-start);
        if(!part.empty() && ambiguous_component(part))ambiguous=true;
        if(part==L"..") {if(!pieces.empty())pieces.pop_back();}
        else if(!part.empty() && part!=L".")pieces.push_back(part);
        start=end+1;
    }
    // The mount name may have several components ("storage/emulated/0").
    std::vector<std::wstring_view> names;
    for(size_t start=0;start<=name.size();) {
        size_t end=name.find(L'/',start);if(end==name.npos)end=name.size();
        names.push_back(name.substr(start,end-start));start=end+1;
    }
    if(pieces.size()<names.size())return {};
    for(size_t i=0;i<names.size();++i)if(!ascii_iequal(win32_trimmed(pieces[i]),names[i]))return {};
    // Only the exact spelling names the mount; Windows aliases of it and
    // ambiguous components anywhere in a mount path are refused.
    for(size_t i=0;i<names.size();++i)if(pieces[i]!=names[i])return {Mapping::rejected,{}};
    if(ambiguous)return {Mapping::rejected,{}};
    auto result=checked_root(directory);
    for(size_t i=names.size();i<pieces.size();++i){if(result.back()!=L'\\')result+=L'\\';result+=pieces[i];}
    return {Mapping::mapped,std::move(result)};
}
inline Translation translate(std::wstring_view path,std::wstring_view system_directory) {
    return translate_named(path,L"system",system_directory);
}
inline std::optional<std::wstring> to_host(std::wstring_view path,std::wstring_view system_directory) {
    auto value=translate(path,system_directory);
    if(value.kind!=Mapping::mapped)return {};
    return std::move(value.path);
}
// A host path at or below `canonical_directory`, named below the guest
// mount `guest` ("/system", "/data", "/storage/emulated/0").
inline std::optional<std::wstring> to_guest_named(std::wstring_view canonical_host,std::wstring_view canonical_directory,std::wstring_view guest) {
    // Callers supply paths in the same canonical Windows handle namespace.
    // No case folding, drive aliases or string-prefix identity is invented.
    auto root=checked_root(canonical_directory);
    if(canonical_host.size()<root.size() || canonical_host.substr(0,root.size())!=root ||
       (canonical_host.size()>root.size() && !separator(canonical_host[root.size()])))return {};
    std::wstring result(guest);result+=canonical_host.substr(root.size());
    for(auto& c:result)if(c==L'\\')c=L'/';
    return result;
}
inline std::optional<std::wstring> to_guest(std::wstring_view canonical_host,std::wstring_view canonical_system_directory) {
    return to_guest_named(canonical_host,canonical_system_directory,L"/system");
}
}
