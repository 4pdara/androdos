// Portable lexical controls only; opening/ACL/canonical-handle behavior needs Windows.
#include "../art/windows/java/guest_system_path.hpp"
#include <iostream>
#include <stdexcept>
int main() {
    int checks=0;
    auto require=[&](bool okay){++checks;if(!okay)throw std::runtime_error("Guest system path control failed");};
    constexpr auto root=L"C:\\AndroDos שלום\\runtime\\system";
    using adr_system_path::to_host;using adr_system_path::to_guest;
    require(to_host(L"/system",root)==root);
    require(to_host(L"/system/fonts/font.ttf",root)==std::wstring(root)+L"\\fonts\\font.ttf");
    require(to_host(L"/system/fonts/../etc/./fonts.xml",root)==std::wstring(root)+L"\\etc\\fonts.xml");
    require(to_host(L"/system//fonts/שלום.ttf",root)==std::wstring(root)+L"\\fonts\\שלום.ttf");
    require(!to_host(L"/systematic/fonts/font.ttf",root));
    require(!to_host(L"system/fonts/font.ttf",root));
    require(!to_host(L"/system/../private-canary",root));
    require(to_host(L"/system/../../system/fonts/font.ttf",root)==std::wstring(root)+L"\\fonts\\font.ttf");
    require(!to_host(L"//server/system/font.ttf",root));
    require(!to_host(L"/system/C:/font.ttf",root));
    require(!to_host(std::wstring(L"/system/\0font",13),root));
    using adr_system_path::translate;using adr_system_path::Mapping;
    for(auto alias:{L"/System/fonts/font.ttf",L"/SYSTEM",L"/system./fonts",L"/system /fonts",L"/system../fonts",
            L"/system/.. ",L"/system/...",L"/system/fonts/..\t",L"/system/fonts/font.ttf.",L"/system/fonts/font.ttf ",
            L"/system/fonts/*.ttf",L"/system/fonts/a?.ttf",L"/x/../System/fonts",L"\\System\\fonts"})
        require(translate(alias,root).kind==Mapping::rejected);
    require(translate(L"/system/fonts/..\\etc",root).kind==Mapping::mapped);
    require(translate(L"/systematic/a.",root).kind==Mapping::unmapped);
    require(translate(L"/system/../private.",root).kind==Mapping::unmapped);
    require(translate(L"/data/app.",root).kind==Mapping::unmapped);
    constexpr auto data=L"C:\\AndroDos שלום\\app\\first";
    using adr_system_path::translate_named;
    require(translate_named(L"/data",L"data",data).path==data);
    require(translate_named(L"/data/media/0/שלום.md",L"data",data).path==std::wstring(data)+L"\\media\\0\\שלום.md");
    require(translate_named(L"/data/../system/x",L"data",data).kind==Mapping::unmapped);
    require(translate_named(L"/data/app/../../private",L"data",data).kind==Mapping::unmapped);
    require(translate_named(L"/Data/app",L"data",data).kind==Mapping::rejected);
    require(translate_named(L"/data./app",L"data",data).kind==Mapping::rejected);
    require(translate_named(L"/database/x",L"data",data).kind==Mapping::unmapped);
    require(translate_named(L"/system/fonts",L"data",data).kind==Mapping::unmapped);
    constexpr auto media=L"C:\\AndroDos שלום\\app\\first\\media\\0";
    require(translate_named(L"/storage/emulated/0",L"storage/emulated/0",media).path==media);
    require(translate_named(L"/storage/emulated/0/Documents/markor/שלום.md",L"storage/emulated/0",media).path==std::wstring(media)+L"\\Documents\\markor\\שלום.md");
    require(translate_named(L"/storage/emulated",L"storage/emulated/0",media).kind==Mapping::unmapped);
    require(translate_named(L"/storage/emulated/1/x",L"storage/emulated/0",media).kind==Mapping::unmapped);
    require(translate_named(L"/storage/Emulated/0/x",L"storage/emulated/0",media).kind==Mapping::rejected);
    require(translate_named(L"/storage/emulated/0/../../../data/x",L"storage/emulated/0",media).kind==Mapping::unmapped);
    require(translate_named(L"/storage/emulated/0/a/../b",L"storage/emulated/0",media).path==std::wstring(media)+L"\\b");
    require(to_guest(std::wstring(root)+L"\\fonts\\שלום.ttf",root)==L"/system/fonts/שלום.ttf");
    require(to_guest(root,root)==L"/system");
    require(!to_guest(std::wstring(root)+L"atic\\private-canary",root));
    bool rejected=false;try{adr_system_path::checked_root(L"relative/system");}catch(const std::invalid_argument&){rejected=true;}require(rejected);
    std::cout<<"Guest system lexical controls="<<checks<<"; Windows/ACL execution not asserted\n";
}
