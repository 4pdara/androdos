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
    require(to_guest(std::wstring(root)+L"\\fonts\\שלום.ttf",root)==L"/system/fonts/שלום.ttf");
    require(to_guest(root,root)==L"/system");
    require(!to_guest(std::wstring(root)+L"atic\\private-canary",root));
    bool rejected=false;try{adr_system_path::checked_root(L"relative/system");}catch(const std::invalid_argument&){rejected=true;}require(rejected);
    std::cout<<"Guest system lexical controls="<<checks<<"; Windows/ACL execution not asserted\n";
}
