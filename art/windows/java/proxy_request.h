// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What the app's own proxy (framework_proxy.cpp) reads and sends on, without
// Windows (engine/tests/proxy_tests.cpp): one request's first lines, as an app
// writes them to a proxy.
#pragma once
#include <string>

namespace adr_proxy {

constexpr size_t kLongestHead = 256 * 1024, kLongestAddress = 4000;

struct Request {
    bool tunnel = false;        // CONNECT: bytes both ways, once connected
    std::string url;            // for the question which proxy
    std::string host, port;     // where to connect without one
    std::string direct, proxy;  // the first lines for the server itself, and for a proxy
};

inline bool same_letters(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const char x = a[i] >= 'A' && a[i] <= 'Z' ? static_cast<char>(a[i] + 32) : a[i];
        if (x != b[i]) return false;
    }
    return true;
}

// "host:port", "[address]:port"; the port may be missing where there is a default.
inline bool place(const std::string& text, const std::string& default_port, std::string& host, std::string& port) {
    size_t colon = text.rfind(':');
    const size_t bracket = text.rfind(']');
    if (colon != std::string::npos && bracket != std::string::npos && colon < bracket) colon = std::string::npos;
    host = text.substr(0, colon);
    port = colon == std::string::npos ? default_port : text.substr(colon + 1);
    if (port.empty()) port = default_port;
    if (host.size() > 1 && host.front() == '[' && host.back() == ']') host = host.substr(1, host.size() - 2);
    if (host.empty() || host.size() > 255 || port.empty() || port.size() > 5) return false;
    for (const char c : host) if (c <= ' ' || c == '@' || c == '/' || c == '[' || c == ']' || c >= 127) return false;
    for (const char c : port) if (c < '0' || c > '9') return false;
    return true;
}

// head: up to and with the empty line. One request goes over one connection (Connection: close), as in Android's own proxy
// for scripts, so that the next request of the app is asked about anew; not where the app asks for another protocol (Upgrade).
inline bool parse(const std::string& head, Request& request) {
    request = {};
    const size_t line_end = head.find("\r\n");
    if (line_end == std::string::npos || head.size() < 4 || head.compare(head.size() - 4, 4, "\r\n\r\n") != 0) return false;
    const std::string line = head.substr(0, line_end);
    const size_t first = line.find(' '), last = line.rfind(' ');
    if (first == std::string::npos || first == 0 || last <= first + 1 || line.compare(last + 1, 7, "HTTP/1.") != 0) return false;
    const std::string method = line.substr(0, first), version = line.substr(last + 1);
    std::string target = line.substr(first + 1, last - first - 1);
    for (const char c : target) if (c <= ' ' || c >= 127) return false;
    if (method == "CONNECT") {
        if (!place(target, "", request.host, request.port)) return false;
        request.tunnel = true;
        request.url = "https://" + (request.host.find(':') == std::string::npos ? request.host : "[" + request.host + "]") + ":" + request.port + "/";
        request.proxy = head;
        return true;
    }
    if (target.size() < 8 || !same_letters(target.substr(0, 7), "http://")) return false;
    const size_t path = target.find_first_of("/?#", 7);
    const std::string where = target.substr(7, path == std::string::npos ? std::string::npos : path - 7);
    if (!place(where, "80", request.host, request.port)) return false;
    std::string rest = path == std::string::npos ? "/" : target.substr(path);
    if (rest[0] != '/') rest = "/" + rest;
    request.url = target.size() <= kLongestAddress ? target : "http://" + where + "/";
    std::string fields;
    bool upgrade = false;
    for (size_t at = line_end + 2; at < head.size() - 2;) {
        const size_t end = head.find("\r\n", at);
        const std::string field = head.substr(at, end - at), name = field.substr(0, field.find(':'));
        at = end + 2;
        if (same_letters(name, "upgrade")) upgrade = true;
        if (same_letters(name, "proxy-connection") || same_letters(name, "keep-alive")) continue;
        fields += field + "\r\n";
    }
    if (!upgrade) {
        std::string kept;
        for (size_t at = 0; at < fields.size();) {
            const size_t end = fields.find("\r\n", at);
            const std::string field = fields.substr(at, end - at);
            at = end + 2;
            if (!same_letters(field.substr(0, field.find(':')), "connection")) kept += field + "\r\n";
        }
        fields = kept + "Connection: close\r\n";
    }
    request.proxy = method + " " + target + " " + version + "\r\n" + fields + "\r\n";
    // What is for a proxy is not for the server.
    std::string own;
    for (size_t at = 0; at < fields.size();) {
        const size_t end = fields.find("\r\n", at);
        const std::string field = fields.substr(at, end - at);
        at = end + 2;
        if (!same_letters(field.substr(0, field.find(':')), "proxy-authorization")) own += field + "\r\n";
    }
    request.direct = method + " " + rest + " " + version + "\r\n" + own + "\r\n";
    return true;
}

}  // namespace adr_proxy
