// Portable lexical controls only; opening/ACL/canonical-handle behavior needs Windows.
#include "../art/windows/java/guest_system_path.hpp"
#include <iostream>
#include <stdexcept>
#include <vector>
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
    // The guest file system: the mounts over the guest root (the runtime
    // directory). Every name, absolute or relative to "/", stays inside it:
    // 8.3 short names of host directories, the host's own directories and
    // parents of "/" resolve below the root, never on the drive.
    constexpr auto guest_root=L"C:\\AndroDos שלום\\app\\runtime";
    const std::vector<adr_system_path::Mount> mounts={{L"system",root},{L"data",data},{L"storage/emulated/0",media},
        {L"apex/com.android.i18n",std::wstring(guest_root)+L"\\i18n"},{L"apex/com.android.tzdata",std::wstring(guest_root)+L"\\tzdata"}};
    using adr_system_path::translate_guest;
    // /system/lib is a folder of its own inside /system, and only that name is.
    const std::vector<adr_system_path::Mount> libraries={{L"system",root},{L"system/lib",std::wstring(root)+L"\\lib64\\arm"}};
    require(translate_guest(L"/system/lib/libm.so",libraries,guest_root).path==std::wstring(root)+L"\\lib64\\arm\\libm.so");
    require(translate_guest(L"/system/lib",libraries,guest_root).path==std::wstring(root)+L"\\lib64\\arm");
    require(translate_guest(L"/system/lib64/libm.so",libraries,guest_root).path==std::wstring(root)+L"\\lib64\\libm.so");
    require(translate_guest(L"/system/lib/../fonts/a.ttf",libraries,guest_root).path==std::wstring(root)+L"\\fonts\\a.ttf");
    auto guest=[&](const wchar_t* path){return translate_guest(path,mounts,guest_root);};
    auto at=[&](const wchar_t* path,const std::wstring& expected,bool mounted) {
        const auto value=guest(path);return value.kind==Mapping::mapped && value.path==expected && value.mounted==mounted;
    };
    const std::wstring top(guest_root);
    for(auto name:{L"/",L".",L"..",L"../../..",L"/data/..",L"/data/../..",L"/system/../..",L"./"})require(at(name,top,false));
    require(at(L"/PROGRA~1",top+L"\\PROGRA~1",false));
    require(at(L"PROGRA~1",top+L"\\PROGRA~1",false));
    require(at(L"../../../../PROGRA~1",top+L"\\PROGRA~1",false));
    require(at(L"/data/../../PROGRA~1",top+L"\\PROGRA~1",false));
    require(at(L"/Users/Public",top+L"\\Users\\Public",false));
    require(at(L"../../../../Windows/System32",top+L"\\Windows\\System32",false));
    require(at(L"app.apk",top+L"\\app.apk",false));
    require(at(L"boot/framework.jar",top+L"\\boot\\framework.jar",false));
    require(at(L"/systematic/x",top+L"\\systematic\\x",false));
    require(at(L"/system/etc/fonts.xml",std::wstring(root)+L"\\etc\\fonts.xml",true));
    require(at(L"/data/user/0/COMAND~1.RES",std::wstring(data)+L"\\user\\0\\COMAND~1.RES",true));
    require(at(L"/data",data,true));
    require(at(L"../data/files",std::wstring(data)+L"\\files",true));
    require(at(L"/storage/emulated/0/Download",std::wstring(media)+L"\\Download",true));
    require(at(L"/storage/emulated",top+L"\\storage\\emulated",false));
    require(at(L"/apex/com.android.i18n/etc/icu/icudt76l.dat",top+L"\\i18n\\etc\\icu\\icudt76l.dat",true));
    require(at(L"/apex/com.android.tzdata/etc/tz/tzdata",top+L"\\tzdata\\etc\\tz\\tzdata",true));
    require(at(L"/apex/com.android.art/bin",top+L"\\apex\\com.android.art\\bin",false));
    for(auto name:{L"C:/Windows",L"C:\\Users",L"/C:/x",L"//server/share",L"\\\\?\\C:\\Windows",L"\\\\.\\PhysicalDrive0",L"c:x",L"/data/d:/x",L"/data/nul:x",L"/data/COM1:",L"/data/x\uF03Astream",L"/data/x:stream",
            L"/System/etc",L"/Data/user",L"/storage/Emulated/0",L"/NUL",L"/data/con.txt",L"COM1",L"/x/LPT9.log",L"/AUX",L"/prn ",
            L"CONIN$",L"/conout$",L"/LPT\u00b9",L"/data/x\uF07Cy",L"/data/x\uF02E",L"/data/x\uF00A",
            L"/system./fonts",L"/data /user",L"/data/nul.",L"/data/nul ",L"/data/con .txt",L"/data/aux:x",L"/data/com1.|"})
        require(guest(name).kind==Mapping::rejected);
    require(guest(L"").kind==Mapping::unmapped);
    // ':' inside a component is a regular name of the same directory, stored as U+F03A: never
    // a stream, a drive or a device, and the name reads back with ':'.
    require(at(L"/data/file:stream",std::wstring(data)+L"\\file\uF03Astream",true));
    require(at(L"/data/user/0/app/shared_prefs/ab:b:c.xml",std::wstring(data)+L"\\user\\0\\app\\shared_prefs\\ab\uF03Ab\uF03Ac.xml",true));
    require(at(L"xy::z",top+L"\\xy\uF03A\uF03Az",false));
    for(auto name:{L"/data/file:stream",L"/data/ab:b:c.xml",L"xy::z",L"/storage/emulated/0/:x"}) {
        const auto value=guest(name);require(value.kind==Mapping::mapped && value.path.find(L':',2)==std::wstring::npos);
    }
    require(adr_system_path::to_guest_named(std::wstring(data)+L"\\files\\ab\uF03Ab",data,L"/data")==L"/data/files/ab:b");
    // The others Windows has a use for: regular names too, each stored as its stand-in, and read back.
    const std::vector<std::pair<const wchar_t*,const wchar_t*>> stored={{L"me@x||.entitystore",L"me@x\uF07C\uF07C.entitystore"},{L"a*",L"a\uF02A"},{L"a?b",L"a\uF03Fb"},
        {L"\"<q>\"",L"\uF022\uF03Cq\uF03E\uF022"},{L"end.",L"end\uF02E"},{L"end..",L"end.\uF02E"},{L"end ",L"end\uF020"},{L"...",L"..\uF02E"},{L".. ",L"..\uF020"},{L"a. b.c",L"a. b.c"},{L"nul|",L"nul\uF07C"},
        {L"\n\x07" L"Default\x10\x01\x1F",L"\uF00A\uF007Default\uF010\uF001\uF01F"}};
    for(const auto& [name,host]:stored) {
        require(at((std::wstring(L"/data/d/")+name).c_str(),std::wstring(data)+L"\\d\\"+host,true));
        require(at((std::wstring(L"/data/")+name+L"/f").c_str(),std::wstring(data)+L"\\"+host+L"\\f",true));
        require(adr_system_path::to_guest_named(std::wstring(data)+L"\\d\\"+host,data,L"/data")==std::wstring(L"/data/d/")+name);
        const auto path=guest((std::wstring(L"/storage/emulated/0/")+name).c_str()).path;
        require(path.find_first_of(L":*?\"<>|",2)==path.npos && path.back()!=L'.' && path.back()!=L' ' && path.rfind(media,0)==0);
    }
    // The modules a system package unpacked for every app: that folder of its data, and nothing beside it.
    {
        const auto modules=adr_system_path::system_modules(L"C:\\d a\\.system|com.google.uid.shared/com.google.android.gms;u.v/p.q;../x;a.b/..;a.b/c\\d;/p;a.b/;a.b/c d");
        require(modules.size()==2 && modules[0].name==L"data/user/0/com.google.android.gms/app_chimera" && modules[1].name==L"data/user/0/p.q/app_chimera");
        require(modules[0].directory==L"C:\\d a\\.system\\com.google.uid.shared\\first\\user\\0\\com.google.android.gms\\app_chimera");
        std::vector<adr_system_path::Mount> with={{L"data",data}};with.insert(with.end(),modules.begin(),modules.end());
        const auto in=[&](const wchar_t* path){return adr_system_path::translate_guest(path,with,top).path;};
        require(in(L"/data/user/0/com.google.android.gms/app_chimera/m/00000001/x.apk")==modules[0].directory+L"\\m\\00000001\\x.apk");
        require(in(L"/data/user/0/com.google.android.gms/app_chimera/../files/x")==std::wstring(data)+L"\\user\\0\\com.google.android.gms\\files\\x");
        require(in(L"/data/user/0/com.google.android.gms/app_chimeras")==std::wstring(data)+L"\\user\\0\\com.google.android.gms\\app_chimeras");
        for(auto nothing:{L"",L"|a.b/c.d",L"C:\\d",L"C:\\d|"})require(adr_system_path::system_modules(nothing).empty());
    }
    require(!adr_system_path::device_component(L"console") && !adr_system_path::device_component(L"COM10") && !adr_system_path::device_component(L"nul1"));
    require(adr_system_path::to_guest_named(top+L"\\PROGRA~1",top,L"")==L"/PROGRA~1");
    std::cout<<"Guest system lexical controls="<<checks<<"; Windows/ACL execution not asserted\n";
}
