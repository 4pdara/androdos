// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "proxy_text.h"
#include <algorithm>

namespace androdos {
namespace {

std::string lower(std::string text) {
    for (char& c : text)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return text;
}

std::vector<std::string> pieces(const std::string& text) {
    std::vector<std::string> out;
    std::string one;
    for (const char c : text + ";") {
        if (c != ';' && c != ' ' && c != '\t' && c != '\r' && c != '\n') one += c;
        else if (!one.empty()) {
            out.push_back(one);
            one.clear();
        }
    }
    return out;
}

bool number(const std::string& text, unsigned& value) {
    if (text.empty() || text.size() > 5) return false;
    value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        value = value * 10 + static_cast<unsigned>(c - '0');
    }
    return value > 0 && value <= 65535;
}

bool host_text(const std::string& host) {
    return !host.empty() && host.size() <= 255 && std::all_of(host.begin(), host.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' || c == ':'; });
}

// "host", "host:port", "[address]:port".
bool split(const std::string& text, unsigned default_port, std::string& host, unsigned& port) {
    std::string rest;
    if (!text.empty() && text[0] == '[') {
        const size_t end = text.find(']');
        if (end == std::string::npos) return false;
        host = lower(text.substr(1, end - 1));
        if (host.find(':') == std::string::npos) return false;
        rest = text.substr(end + 1);
    } else {
        const size_t colon = text.find(':');
        host = lower(text.substr(0, colon));
        rest = colon == std::string::npos ? "" : text.substr(colon);
    }
    port = default_port;
    return host_text(host) && (rest.empty() || (rest[0] == ':' && number(rest.substr(1), port)));
}

// '*' stands for any characters.
bool matches(const std::string& pattern, const std::string& text) {
    size_t p = 0, t = 0, star = std::string::npos, from = 0;
    while (t < text.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            from = t;
        } else if (p < pattern.size() && pattern[p] == text[t]) {
            ++p;
            ++t;
        } else if (star != std::string::npos) {
            p = star + 1;
            t = ++from;
        } else return false;
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

}  // namespace

bool web_address(const std::string& url, WebAddress& address) {
    if (url.size() > kLongestProxyRequest || !std::all_of(url.begin(), url.end(), [](char c) { return c > ' ' && c < 127; })) return false;
    const size_t colon = url.find("://");
    if (colon == std::string::npos) return false;
    address.scheme = lower(url.substr(0, colon));
    if (address.scheme != "http" && address.scheme != "https") return false;
    const size_t start = colon + 3, end = std::min(url.find_first_of("/?#", start), url.size());
    return split(url.substr(start, end - start), address.scheme == "https" ? 443 : 80, address.host, address.port);
}

std::string proxy_place(const std::string& text, unsigned default_port, std::string& host, unsigned& port) {
    const size_t scheme = text.find("://");
    std::string place = scheme == std::string::npos ? text : text.substr(scheme + 3);
    if (!place.empty() && place.back() == '/') place.pop_back();
    if (!split(place, default_port, host, port)) return "";
    return (host.find(':') == std::string::npos ? host : "[" + host + "]") + ":" + std::to_string(port);
}

bool proxy_bypassed(const std::string& bypass, const WebAddress& address) {
    const std::string& host = address.host;
    if (host == "localhost" || host == "::1" || matches("127.*.*.*", host)) return true;
    const bool ipv6 = host.find(':') != std::string::npos;
    for (std::string one : pieces(lower(bypass))) {
        if (one == "<local>") {
            if (!ipv6 && host.find('.') == std::string::npos) return true;
            continue;
        }
        if (const size_t scheme = one.find("://"); scheme != std::string::npos) {
            if (one.substr(0, scheme) != address.scheme) continue;
            one = one.substr(scheme + 3);
        }
        std::string place = one;
        unsigned port = 0;
        if (one[0] == '[') {
            const size_t end = one.find(']');
            if (end == std::string::npos) continue;
            place = one.substr(1, end - 1);
            if (end + 1 < one.size() && (one[end + 1] != ':' || !number(one.substr(end + 2), port))) continue;
        } else if (const size_t colon = one.rfind(':'); colon != std::string::npos && one.find(':') == colon) {
            place = one.substr(0, colon);
            if (one.substr(colon + 1) != "*" && !number(one.substr(colon + 1), port)) continue;
        }
        if ((port == 0 || port == address.port) && matches(place, host)) return true;
    }
    return false;
}

std::vector<std::string> proxies_for(const std::string& proxy, const std::string& bypass, const WebAddress& address) {
    std::vector<std::string> own, any;
    if (proxy_bypassed(bypass, address)) return own;
    for (const std::string& one : pieces(proxy)) {
        const size_t equal = one.find('=');
        const std::string kind = equal == std::string::npos ? "" : lower(one.substr(0, equal));
        std::string text = equal == std::string::npos ? one : one.substr(equal + 1);
        if (lower(text.substr(0, 5)) == "socks") continue;
        std::string host;
        unsigned port = 0;
        const std::string place = proxy_place(text, 80, host, port);
        if (place.empty() || (!kind.empty() && kind != address.scheme)) continue;
        auto& list = kind.empty() ? any : own;
        if (list.size() < 8 && std::find(list.begin(), list.end(), place) == list.end()) list.push_back(place);
    }
    return own.empty() ? any : own;
}

}  // namespace androdos
