// SPDX-License-Identifier: Apache-2.0
// What an app's notification becomes for Windows (engine/src/notification_text.cpp)
// and the clipboard's texts (engine/src/clipboard_text.h). With an argument,
// writes a picture there for a decoder to read.
#include "../src/clipboard_text.h"
#include "../src/notification_text.h"
#include <cstdio>
#include <fstream>

int main(int argc, char** argv) {
    using namespace androdos;
    int failures = 0;
    const auto expect = [&](bool okay, const char* what) {
        if (okay) return;
        std::printf("FAILED: %s\n", what);
        ++failures;
    };
    const auto name = [](const std::string& s) { return notification_text(s, 8, TextKind::Name); };
    expect(notification_text("  \u05E9\u05DC\u05D5\u05DD\n\tx  ", 100, TextKind::Line) == "\u05E9\u05DC\u05D5\u05DD x", "one line");
    expect(notification_text("\na\r\nb\n\n\n c\n", 100, TextKind::Lines) == "a\nb\nc", "lines");
    expect(notification_text("a\x01\x1f\x7f\xC2\x85" "b\xEF\xBF\xBF\xEF\xBB\xBF", 100, TextKind::Line) == "a b", "control characters");
    expect(notification_text("a\xC0\xAF\xED\xA0\x80\xF5\x80\xFF\xE2\x82", 100, TextKind::Line) == "a", "not UTF-8");
    expect(notification_text("\U0001F468\u200D\U0001F469 \u202Ex", 100, TextKind::Line) == "\U0001F468\u200D\U0001F469 x", "emoji, no override");
    expect(name("Win\u200Bdows\u202E") == "Windows", "a name hides nothing");
    expect(name("123456789") == "12345678\u2026" && name("12345678") == "12345678", "length in characters");
    expect(notification_text(std::string(1000, '\n'), 10, TextKind::Lines).empty(), "nothing but lines");

    const std::string toast = toast_xml(7, "<b>&\"'", "</text><image src=\"http://x\"/>", {});
    expect(toast == "<toast launch=\"n7\"><visual><binding template=\"ToastGeneric\"><text>&lt;b&gt;&amp;&quot;&apos;</text>"
                    "<text>&lt;/text&gt;&lt;image src=&quot;http://x&quot;/&gt;</text><text placement=\"attribution\">AndroDos</text></binding></visual>"
                    "<audio silent=\"true\"/></toast>", "the toast's XML");
    const std::string loud = toast_xml(1, "a", "", {.sound = true, .stay = ToastStay::Popup, .buttons = {}, .open = "Open"});
    expect(loud.find("audio") == std::string::npos && loud.find("<text></text>") == std::string::npos && loud.find("action") == std::string::npos &&
               loud.find("scenario") == std::string::npos, "a toast with sound");
    const std::string alarm = toast_xml(12, "a", "", {.sound = false, .stay = ToastStay::Alarm, .buttons = {"Snooze", "\"/><x a=\""}, .open = "Open"});
    expect(alarm.rfind("<toast launch=\"n12\" scenario=\"alarm\"><visual>", 0) == 0 &&
               alarm.find("<actions><action activationType=\"foreground\" content=\"Snooze\" arguments=\"b0\"/>"
                          "<action activationType=\"foreground\" content=\"&quot;/&gt;&lt;x a=&quot;\" arguments=\"b1\"/></actions>"
                          "<audio silent=\"true\"/></toast>") != std::string::npos, "an alarm's buttons");
    const std::string call = toast_xml(12, "a", "", {.sound = false, .stay = ToastStay::Reminder, .buttons = {}, .open = "Open"});
    expect(call.find(" scenario=\"reminder\">") != std::string::npos &&
               call.find("<actions><action activationType=\"foreground\" content=\"Open\" arguments=\"n12\"/></actions>") != std::string::npos,
           "one that stays has a button");
    expect(toast_button("b0") == 0 && toast_button("b2") == 2 && toast_button("n12") == -1 && toast_button("") == -1 && toast_button("b10") == -1 &&
               toast_button("bx") == -1, "which button");

    std::string pixels;
    for (int y = 0; y < 200; ++y)
        for (int x = 0; x < 200; ++x) for (const int v : {x, y, 128, 255 - x}) pixels += static_cast<char>(v);
    const std::string png = png_of(pixels, 200);
    expect(png.size() > pixels.size() && png_of(pixels, 100).empty() && png_of("", 0).empty(), "a picture");
    if (argc > 1) std::ofstream(argv[1], std::ios::binary) << png;

    NotificationLimit limit;
    int changes = 0, popups = 0;
    for (int i = 0; i < 100; ++i) { changes += limit.change(1000); popups += limit.popup(1000); }
    expect(changes == 20 && popups == 3, "a burst");
    for (uint64_t t = 1000; t <= 11000; t += 10) { changes += limit.change(t); popups += limit.popup(t); }
    expect(changes == 70 && popups == 5, "ten seconds more");
    changes = 0;
    for (int i = 0; i < 100; ++i) changes += limit.change(9000000);
    expect(changes == 20, "after a rest");

    expect(parse_notification_file(notification_file(NotificationDecision::Allowed)) == NotificationDecision::Allowed &&
               parse_notification_file(notification_file(NotificationDecision::Denied)) == NotificationDecision::Denied &&
               parse_notification_file("") == NotificationDecision::Denied && parse_notification_file("notifications=allowed") == NotificationDecision::Denied,
           "the decision's file");

    expect(to_windows_lines(L"a\nb\r\nc\rd\n") == L"a\r\nb\r\nc\rd\r\n" && to_windows_lines(std::wstring(L"a\0b", 3)) == L"a", "text for Windows");
    expect(from_windows_lines(L"a\r\nb\nc\rd\r\n") == L"a\nb\nc\rd\n", "text from Windows");
    std::printf("%s\n", failures ? "notifications: FAILED" : "notifications: ok");
    return failures ? 1 : 0;
}
