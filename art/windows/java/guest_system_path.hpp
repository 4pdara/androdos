// SPDX-License-Identifier: Apache-2.0
// Lexical model of the guest file system: the mounts (read-only /system, the app's /data and
// shared storage, the i18n and tzdata modules) over the guest root, the engine's runtime directory.
// Windows ACLs and admitted handles remain the security boundary; this model keeps every guest
// name inside the guest file system, so no name an app gives reaches another host directory.
#pragma once
#include <algorithm>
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
// Win32 opens a DOS device for these names in any directory, with or without
// an extension ("NUL", "con.txt", "COM1", "LPT¹"): never a file of the guest.
inline bool device_component(std::wstring_view part) {
    // The stem ends at the first '.' or ':' ("NUL.txt", "COM1:" and "nul:x" are all refused).
    auto stem=part.substr(0,std::min(part.find_first_of(L".:"),part.size()));
    while(!stem.empty() && stem.back()==L' ')stem.remove_suffix(1);
    for(auto name:{L"CON",L"PRN",L"AUX",L"NUL",L"CONIN$",L"CONOUT$"})if(ascii_iequal(stem,name))return true;
    if(stem.size()==4 && (ascii_iequal(stem.substr(0,3),L"COM") || ascii_iequal(stem.substr(0,3),L"LPT"))) {
        const auto digit=stem[3];
        return (digit>=L'0' && digit<=L'9') || digit==L'¹' || digit==L'²' || digit==L'³';
    }
    return false;
}
// No name of a file of the read-only /system: control characters and DOS devices.
inline bool refused_component(std::wstring_view part) {
    for(auto c:part)if(c<0x20)return true;
    return device_component(part);
}
inline bool ambiguous_component(std::wstring_view part) {
    if(part==L"." || part==L"..")return false;
    if(refused_component(part))return true;
    return part.back()==L'.' || part.back()==L' ' || part.find_first_of(L"*?\"<>|")!=part.npos;
}
// Characters Linux allows in a file name and Windows does not. ':' names a drive or an alternate
// data stream there, '*', '?', '"', '<' and '>' are wildcards, '|' is refused, and a '.' or ' ' at the
// end is dropped (YouTube names a database "<account>||.entitystore"); control characters it refuses
// (Chromium names a folder by the bytes of its profile's key). Each is stored as its
// private-use stand-in, U+F000 plus the character, as WSL and Cygwin store it, so none
// of them ever reaches a Windows path: the name stays one regular
// file of the guest directory (never a stream, a drive, a device, a pattern or another name). The
// mapping is one-to-one: a guest name that contains a stand-in itself is
// refused, and names read back from the host (listings, canonical paths)
// show the characters again. A component that starts like a drive ("C:", "c:x"), a
// device name, also one followed by ':' or '.', and NUL are refused, as before.
constexpr std::wstring_view kStoredElsewhere=L":*?\"<>|. ";
constexpr wchar_t kStandIns=0xF000;
inline bool stand_in(wchar_t c) {return c>kStandIns && (c<kStandIns+0x20 || (c<=kStandIns+0x7F && kStoredElsewhere.find(static_cast<wchar_t>(c-kStandIns))!=kStoredElsewhere.npos));}
inline bool drive_like_component(std::wstring_view part) {
    return part.size()>=2 && part[1]==L':' && ((part[0]>=L'A' && part[0]<=L'Z') || (part[0]>=L'a' && part[0]<=L'z'));
}
inline std::wstring host_component(std::wstring_view part) {
    std::wstring result(part);
    // Only the last '.' or ' ' of a name is dropped by Windows; every other one stays as it is.
    for(size_t i=0;i<result.size();++i)
        if(result[i]<0x20 || (kStoredElsewhere.find(result[i])!=kStoredElsewhere.npos && ((result[i]!=L'.' && result[i]!=L' ') || i+1==result.size())))
            result[i]=static_cast<wchar_t>(kStandIns+result[i]);
    return result;
}
inline void guest_characters(std::wstring& name) {for(auto& c:name)if(stand_in(c))c=static_cast<wchar_t>(c-kStandIns);}
inline void guest_characters_in(wchar_t* name) {for(;*name;++name)if(stand_in(*name))*name=static_cast<wchar_t>(*name-kStandIns);}
enum class Mapping {unmapped,mapped,rejected};
// mounted: the path is inside a mount, not only below the guest root.
struct Translation {Mapping kind=Mapping::unmapped;std::wstring path;bool mounted=false;};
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
    return {Mapping::mapped,std::move(result),true};
}
inline Translation translate(std::wstring_view path,std::wstring_view system_directory) {
    return translate_named(path,L"system",system_directory);
}
// A guest mount: its guest name ("system", "storage/emulated/0") and the
// trusted disk directory behind it.
struct Mount {std::wstring name;std::wstring directory;};
// The folders of "FOLDER|USER/PACKAGE;USER/PACKAGE" (sandbox.cpp, kModules): each package's unpacked modules, at the name
// a phone has them. An entry that is not two plain names is left out.
inline std::vector<Mount> system_modules(std::wstring_view value) {
    std::vector<Mount> result;
    const auto bar=value.find(L'|');
    if(bar==value.npos || !bar)return result;
    const std::wstring folder(value.substr(0,bar));
    const auto plain=[](std::wstring_view name) {
        return !name.empty() && name.front()!=L'.' && name.back()!=L'.' && name.find(L"..")==name.npos && std::all_of(name.begin(),name.end(),[](wchar_t c) {
            return (c>=L'a' && c<=L'z') || (c>=L'A' && c<=L'Z') || (c>=L'0' && c<=L'9') || c==L'.' || c==L'_';});
    };
    for(size_t start=bar+1;start<=value.size();) {
        size_t end=value.find(L';',start);if(end==value.npos)end=value.size();
        const auto entry=value.substr(start,end-start);const auto slash=entry.find(L'/');
        if(slash!=entry.npos && plain(entry.substr(0,slash)) && plain(entry.substr(slash+1))) {
            const std::wstring user(entry.substr(0,slash)),package(entry.substr(slash+1));
            result.push_back({L"data/user/0/"+package+L"/app_chimera",folder+L"\\"+user+L"\\first\\user\\0\\"+package+L"\\app_chimera"});
        }
        start=end+1;
    }
    return result;
}
// The guest file system as an app names it: a path absolute, or relative to
// the app's working directory "/", lexically resolved, so ".." never leaves
// "/". The mount with the longest matching name maps it; every other name
// maps below `root`, the directory that is the guest's "/". No guest name
// reaches the host's drive, a device, a stream or another volume: the characters
// Windows has another use for or refuses are stored as their stand-ins (kStoredElsewhere above),
// drive-like components, UNC and device prefixes, aliases of a mount's name
// (case variants, trailing dots or spaces) and DOS device names are
// refused. An 8.3 short name is only ever looked up
// inside a mount or inside `root`, so it cannot name a host directory either.
inline Translation translate_guest(std::wstring_view path,const std::vector<Mount>& mounts,std::wstring_view root) {
    if(path.empty())return {};
    if(path.find(L'\0')!=path.npos || std::any_of(path.begin(),path.end(),stand_in))return {Mapping::rejected,{}};
    if(path.size()>1 && separator(path[0]) && separator(path[1]))return {Mapping::rejected,{}};
    std::vector<std::wstring_view> pieces;bool ambiguous=false;
    for(size_t start=0;start<path.size();) {
        size_t end=start;while(end<path.size() && !separator(path[end]))++end;
        const auto part=path.substr(start,end-start);
        if(!part.empty() && (device_component(part) || drive_like_component(part)))ambiguous=true;
        if(part==L"..") {if(!pieces.empty())pieces.pop_back();}
        else if(!part.empty() && part!=L".")pieces.push_back(part);
        start=end+1;
    }
    const Mount* best=nullptr;size_t best_size=0;
    for(const auto& mount:mounts) {
        std::vector<std::wstring_view> names;
        for(size_t start=0;start<=mount.name.size();) {
            size_t end=mount.name.find(L'/',start);if(end==mount.name.npos)end=mount.name.size();
            names.push_back(std::wstring_view(mount.name).substr(start,end-start));start=end+1;
        }
        if(pieces.size()<names.size() || names.size()<=best_size)continue;
        bool matches=true;
        for(size_t i=0;i<names.size() && matches;++i)matches=ascii_iequal(win32_trimmed(pieces[i]),names[i]);
        if(!matches)continue;
        // Only the exact spelling names the mount.
        for(size_t i=0;i<names.size();++i)if(pieces[i]!=names[i])return {Mapping::rejected,{}};
        best=&mount;best_size=names.size();
    }
    if(ambiguous)return {Mapping::rejected,{}};
    auto result=checked_root(best?std::wstring_view(best->directory):root);
    for(size_t i=best_size;i<pieces.size();++i){if(result.back()!=L'\\')result+=L'\\';result+=host_component(pieces[i]);}
    return {Mapping::mapped,std::move(result),best!=nullptr};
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
    guest_characters(result);
    return result;
}
inline std::optional<std::wstring> to_guest(std::wstring_view canonical_host,std::wstring_view canonical_system_directory) {
    return to_guest_named(canonical_host,canonical_system_directory,L"/system");
}
}
