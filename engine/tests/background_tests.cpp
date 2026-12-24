// SPDX-License-Identifier: Apache-2.0
// Background work without Windows (engine/src/background_text.cpp).
#include "../src/background_text.h"
#include <algorithm>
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

    for (const char* link : {"com.example.app:/oauth2redirect?code=4%2F0A&state=x", "msauth://com.example/2pmj9i4rSx0yEb%2FviWBYkE%2FZQrk%3D", "fb123456://authorize#token=a", "MyApp://x"})
        expect(app_link(link), link);
    for (const char* link : {"", ":", "a:x", "https://example.com/", "HTTP://example.com", "file:///C:/x", "javascript:alert(1)", "intent://x#Intent;end", "content://x/1",
             "1app://x", "my app://x", "my_app://x", "myapp://a b", "myapp://\xD7\x90", "myapp://a\n", "myapp"})
        expect(!app_link(link), link);
    expect(!app_link("myapp://" + std::string(8000, 'a')) && !app_link(std::string(201, 'a') + ":x"), "a link that is too long");

    const auto pixel = [](const std::string& picture, int size, int x, int y) { return picture.substr(static_cast<size_t>(y * size + x) * 4, 4); };
    const std::string red("\xD9\x30\x25\xFF", 4), nothing(4, '\0');
    for (const int size : {16, 20, 24, 32, 64}) {
        const std::string green("\x00\x80\x00\xFF", 4);
        std::string icon, empty(static_cast<size_t>(size) * static_cast<size_t>(size) * 4, '\0');
        for (int i = 0; i < size * size; ++i) icon += green;
        const std::string before = icon;
        draw_notice_dot(icon, size, false);
        const int radius = std::max(8, size * 9 / 16) / 2;
        expect(pixel(icon, size, size - 1 - radius, radius) == red, "the dot is in the upper right corner");
        expect(pixel(icon, size, 0, 0) == green && pixel(icon, size, 0, size - 1) == green && pixel(icon, size, size - 1, size - 1) == green, "the icon stays");
        expect(pixel(icon, size, size - 1 - radius, 0)[1] != '\x80' && pixel(icon, size, size - 1 - radius, 0) != red, "a ring around it");
        draw_notice_dot(empty, size, true);
        expect(pixel(empty, size, size / 2, size / 2) == red && pixel(empty, size, 0, 0) == nothing && pixel(empty, size, size - 1, size - 1) == nothing, "the dot alone");
        icon = before;
        draw_notice_dot(icon, size + 1, false);
        expect(icon == before, "a picture of another size is left alone");
    }
    std::printf("background: %d failures\n", failures);
    return failures ? 1 : 0;
}
