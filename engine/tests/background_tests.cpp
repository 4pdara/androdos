// SPDX-License-Identifier: Apache-2.0
// Background work without Windows (engine/src/background_text.cpp).
#include "../src/background_text.h"
#include <cstdio>

int main() {
    using namespace androdos;
    int failures = 0;
    const auto expect = [&](bool okay, const char* what) {
        if (okay) return;
        std::printf("FAILED: %s\n", what);
        ++failures;
    };
    expect(keeps_running("close=background\n"), "the user's yes");
    for (const char* other : {"", "close=background", "close=background\r\n", "close=close\n", "close=background\nx", "CLOSE=BACKGROUND\n"})
        expect(!keeps_running(other), "anything else is no");

    expect(icon_text("\u05E9\u05DC\u05D5\u05DD\n", "own", "id") == "\u05E9\u05DC\u05D5\u05DD \u2013 AndroDos", "the manager's name");
    expect(icon_text("", "Win\u200Bdows\u202E", "id") == "Windows \u2013 AndroDos", "the app's own hides nothing");
    expect(icon_text("\n", "\x01", "id") == "id \u2013 AndroDos", "no name");
    expect(icon_text(std::string(500, 'a'), "", "id").size() < 100, "a long name");

    // The same in tests/AndroDos.Tests (AppBackground.EventName).
    const std::u16string folder = u"C:\\Users\\\u05D3\u05E0\u05D4\\AppData\\Local\\AndroDos\\data\\0123456789abcdef0123456789abcdef";
    const std::u16string name = background_event(folder, u"open");
    expect(name == u"Local\\AndroDos.App.5412870079557929667.open", "the events' name");
    expect(background_event(u"c:\\USERS\\\u05D3\u05E0\u05D4\\appdata\\local\\androdos\\DATA\\0123456789ABCDEF0123456789abcdef", u"open") == name, "letters of any size");
    expect(background_event(folder + u"0", u"open") != name && background_event(folder, u"close") != name, "another app, another event");
    expect(icon_number(folder) != 0 && icon_number(folder) == icon_number(folder) && icon_number(folder) != icon_number(folder + u"0"), "the icon's number");
    std::printf("background: %d failures\n", failures);
    return failures ? 1 : 0;
}
