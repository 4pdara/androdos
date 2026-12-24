// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "../src/proxy_text.h"
#include "../../art/windows/java/proxy_request.h"
#include <cstdlib>
#include <iostream>

namespace {
void check(bool good, const char* what, int line) {
    if (good) return;
    std::cerr << "proxy: line " << line << ": " << what << "\n";
    std::exit(1);
}
#define CHECK(x) check((x), #x, __LINE__)

std::string via(const std::string& proxy, const std::string& bypass, const std::string& url) {
    androdos::WebAddress address;
    if (!androdos::web_address(url, address)) return "bad";
    std::string out;
    for (const auto& one : androdos::proxies_for(proxy, bypass, address)) out += (out.empty() ? "" : " ") + one;
    return out;
}
}  // namespace

int main() {
    using androdos::WebAddress;
    WebAddress a;
    CHECK(androdos::web_address("https://Example.COM/a?b", a) && a.scheme == "https" && a.host == "example.com" && a.port == 443);
    CHECK(androdos::web_address("HTTP://x.y:8080", a) && a.scheme == "http" && a.port == 8080);
    CHECK(androdos::web_address("http://[2001:db8::1]:81/", a) && a.host == "2001:db8::1" && a.port == 81);
    for (const char* bad : {"", "ftp://a/", "http://", "http:///", "http://a b/", "http://user@host/", "http://a:0/", "http://a:70000/", "http://a:/", "http://[a]/", "http://[::1/", "http://\x80/"})
        CHECK(!androdos::web_address(bad, a));
    CHECK(!androdos::web_address("http://a/" + std::string(5000, 'x'), a));

    CHECK(via("proxy:3128", "", "https://a.b/") == "proxy:3128");
    CHECK(via("127.0.0.1:8080", "", "http://a.b/") == "127.0.0.1:8080");
    CHECK(via("http://proxy:3128/", "", "http://a.b/") == "proxy:3128");
    CHECK(via("proxy", "", "http://a.b/") == "proxy:80");
    CHECK(via("http=one:1;https=two:2", "", "http://a.b/") == "one:1");
    CHECK(via("http=one:1;https=two:2", "", "https://a.b/") == "two:2");
    CHECK(via("http=one:1", "", "https://a.b/").empty());
    CHECK(via("one:1;two:2 one:1", "", "https://a.b/") == "one:1 two:2");
    CHECK(via("[::1]:8080", "", "https://a.b/") == "[::1]:8080");
    CHECK(via("socks=s:1080", "", "https://a.b/").empty() && via("socks://s:1080", "", "https://a.b/").empty());
    CHECK(via("a:99999;b:x;c:1", "", "https://a.b/") == "c:1");
    CHECK(via("p:1", "", "http://localhost:5/").empty() && via("p:1", "", "http://127.8.0.1/").empty() && via("p:1", "", "http://[::1]/").empty());
    CHECK(via("p:1", "", "http://127.example.com/") == "p:1");

    CHECK(via("p:1", "*.example.com;192.168.*", "https://www.example.com/").empty());
    CHECK(via("p:1", "*.example.com;192.168.*", "https://example.com/") == "p:1");
    CHECK(via("p:1", "*.example.com;192.168.*", "http://192.168.1.4/").empty());
    CHECK(via("p:1", "<local>", "http://printer/").empty() && via("p:1", "<local>", "http://printer.home/") == "p:1");
    CHECK(via("p:1", "https://a.b", "http://a.b/") == "p:1" && via("p:1", "https://a.b", "https://a.b/").empty());
    CHECK(via("p:1", "a.b:8443", "https://a.b/") == "p:1" && via("p:1", "a.b:8443", "https://a.b:8443/").empty());
    CHECK(via("p:1", "[2001:db8::1]", "https://[2001:db8::1]/").empty());
    CHECK(via("p:1", "*a*b*c*", "https://xxaxxbxxcxx/").empty() && via("p:1", "*a*b*c", "https://xxaxxbxxcxx/") == "p:1");

    adr_proxy::Request r;
    CHECK(adr_proxy::parse("CONNECT a.b:443 HTTP/1.1\r\nHost: a.b\r\n\r\n", r) && r.tunnel && r.url == "https://a.b:443/" && r.host == "a.b" && r.port == "443");
    CHECK(adr_proxy::parse("CONNECT [2001:db8::1]:443 HTTP/1.1\r\n\r\n", r) && r.host == "2001:db8::1" && r.url == "https://[2001:db8::1]:443/");
    CHECK(adr_proxy::parse("GET http://a.b/c?d HTTP/1.1\r\nHost: a.b\r\nProxy-Connection: Keep-Alive\r\nconnection: keep-alive\r\nProxy-Authorization: x\r\nA: b\r\n\r\n", r));
    CHECK(!r.tunnel && r.url == "http://a.b/c?d" && r.host == "a.b" && r.port == "80");
    CHECK(r.direct == "GET /c?d HTTP/1.1\r\nHost: a.b\r\nA: b\r\nConnection: close\r\n\r\n");
    CHECK(r.proxy == "GET http://a.b/c?d HTTP/1.1\r\nHost: a.b\r\nProxy-Authorization: x\r\nA: b\r\nConnection: close\r\n\r\n");
    CHECK(adr_proxy::parse("GET http://a.b:81?q HTTP/1.0\r\n\r\n", r) && r.port == "81" && r.direct == "GET /?q HTTP/1.0\r\nConnection: close\r\n\r\n");
    CHECK(adr_proxy::parse("GET http://a.b/ HTTP/1.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n\r\n", r) && r.direct == "GET / HTTP/1.1\r\nConnection: Upgrade\r\nUpgrade: websocket\r\n\r\n");
    CHECK(adr_proxy::parse("GET http://a.b/" + std::string(9000, 'x') + " HTTP/1.1\r\n\r\n", r) && r.url == "http://a.b/");
    for (const char* bad : {"", "\r\n\r\n", "GET / HTTP/1.1\r\n\r\n", "GET http://a.b/ HTTP/1.1\r\n", "CONNECT a.b HTTP/1.1\r\n\r\n", "CONNECT a.b:x HTTP/1.1\r\n\r\n", "GET http:// HTTP/1.1\r\n\r\n",
                            "GET http://u@a.b/ HTTP/1.1\r\n\r\n", "GET ftp://a.b/ HTTP/1.1\r\n\r\n", " HTTP/1.1\r\n\r\n", "GET  HTTP/1.1\r\n\r\n", "GET http://a.b/\x01 HTTP/1.1\r\n\r\n"})
        CHECK(!adr_proxy::parse(bad, r));
    std::cout << "proxy: ok\n";
}
