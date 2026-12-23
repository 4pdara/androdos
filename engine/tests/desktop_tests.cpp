// SPDX-License-Identifier: Apache-2.0
// The checks of what an app sends to the desktop (engine/src/desktop_text.cpp)
// and of the file of the user's decisions (engine/src/device_decisions.cpp).
#include "../src/desktop_text.h"
#include "../src/device_decisions.h"
#include "../src/ui_language.h"
#include <cstdio>

int main() {
    using androdos::suggested_name;
    using androdos::web_link;
    int failures = 0;
    const auto expect = [&](bool ok, const char* what) {
        if (!ok) { std::printf("FAILED %s\n", what); ++failures; }
    };
    for (const char* good : {"https://organicmaps.app/", "HTTP://example.com", "http://127.0.0.1:8080/a?b=c&d=%D7%90#e", "https://a.b/x@y",
                             "https://example.com?q=1"})
        expect(web_link(good), good);
    for (const char* bad : {"", "https://", "https:///x", "http://:80/", "ftp://a/", "file:///C:/Windows/notepad.exe", "javascript:alert(1)",
                            "https://a b/", "https://a/\"&calc", "https://bank.example@evil.example/", "https://a/\\\\x", "https://a/\n", "https://\xd7\x90/",
                            "ms-settings:x", " https://a/", "calc.exe", "https\x1a//a"})
        expect(!web_link(bad), bad);
    expect(web_link("https://a/" + std::string(2038, 'x')) && !web_link("https://a/" + std::string(2039, 'x')), "length");
    const struct { const wchar_t* given; const wchar_t* expected; const char* what; } names[] = {
        {L"\u05E1\u05E4\u05E8.pdf", L"\u05E1\u05E4\u05E8.pdf", "hebrew"},
        {L"..\\..\\Startup\\run.bat", L"run.bat", "backslashes"}, {L"/etc/a.txt", L"a.txt", "slashes"},
        {L"a:b*?.txt", L"a_b__.txt", "characters"}, {L"photo\u202Egpj.exe", L"photogpj.exe", "turned text"},
        {L"con.txt", L"_con.txt", "device"}, {L"COM1", L"_COM1", "port"}, {L"name. . ", L"name", "end"}, {L"", L"document", "empty"},
        {L"a\\", L"document", "folder"}, {L"line\r\nbreak.txt", L"linebreak.txt", "line"}};
    for (const auto& n : names) expect(suggested_name(n.given) == n.expected, n.what);
    const std::wstring longest = suggested_name(std::wstring(300, L'a') + L".json");
    expect(longest.size() == 120 && longest.substr(115) == L".json", "long name");
    expect(androdos::shown_name(L"My\r\nApp \u202Eppa\u2028") == L"MyApp ppa" && androdos::shown_name(std::wstring(90, L'x')).size() == 81, "shown name");
    for (const wchar_t* good : {L"\u05E1\u05E4\u05E8.pdf", L"a.apk", L"a.exe.txt", L"photo.JPG", L"name", L"items-ms.txt"})
        expect(androdos::quiet_name(good), "saved without a question");
    for (const wchar_t* bad : {L"a.EXE", L"a.pdf.lnk", L"Desktop.ini", L"x.library-ms", L"x.searchConnector-ms", L"a.url", L"a.scf", L"b.Js"})
        expect(!androdos::quiet_name(bad), "asked about");
    using androdos::DeviceDecision;
    androdos::DeviceDecisions decisions{};
    expect(androdos::parse_decisions("", decisions) && decisions == androdos::DeviceDecisions{}, "nobody was asked");
    expect(androdos::parse_decisions("camera=denied\nmicrophone=allowed\n", decisions) && decisions[0] == DeviceDecision::Allowed &&
               decisions[1] == DeviceDecision::Unasked && decisions[2] == DeviceDecision::Denied && decisions[3] == DeviceDecision::Unasked, "decisions");
    expect(androdos::format_decisions(decisions) == "microphone=allowed\ncamera=denied\n", "written");
    expect(androdos::parse_decisions("bluetooth=allowed\nlocation=denied\n", decisions) && decisions[3] == DeviceDecision::Allowed &&
               androdos::format_decisions(decisions) == "location=denied\nbluetooth=allowed\n", "Bluetooth too");
    for (const char* bad : {"microphone=allowed", "microphone=allowed\r\n", "microphone=yes\n", "Microphone=allowed\n", "=allowed\n", "microphone\n", "\n",
                            "microphone=allowed\nmicrophone=denied\n", "microphone=allowed\nfiles=allowed\n", "microphone=allowed\n=", "location= allowed\n"}) {
        decisions.fill(DeviceDecision::Allowed);
        expect(!androdos::parse_decisions(bad, decisions) && decisions == androdos::DeviceDecisions{}, bad);
    }
    expect(!androdos::parse_decisions(std::string(300, '\n'), decisions), "long file");
    androdos::Device device{};
    expect(androdos::device_from_name("camera", device) && device == androdos::Device::Camera && !androdos::device_from_name("cam", device) &&
               !androdos::device_from_name("", device), "device names");
    using androdos::UiLanguage;
    using androdos::ui_language_of;
    expect(ui_language_of(L"he", 0x09) == UiLanguage::Hebrew && ui_language_of(L"en", 0x0d) == UiLanguage::English && ui_language_of(L"fr", 0x0d) == UiLanguage::French,
           "the manager's language");
    expect(ui_language_of(L"", 0x0d) == UiLanguage::Hebrew && ui_language_of(L"", 0x0c) == UiLanguage::French && ui_language_of(L"", 0x07) == UiLanguage::English &&
               ui_language_of(L"xx", 0x0d) == UiLanguage::Hebrew, "Windows' language without one");
    std::printf("%s\n", failures ? "desktop text: FAILED" : "desktop text: ok");
    return failures ? 1 : 0;
}
