// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Windows' proxy settings as text, without Windows (tests/proxy_tests.cpp):
// which proxies a web address goes through (art/framework/FILTERED-NETWORK.md).
#pragma once
#include <string>
#include <vector>

namespace androdos {

constexpr size_t kLongestProxyRequest = 4096;

struct WebAddress {
    std::string scheme;  // http or https
    std::string host;    // lower case; an IPv6 address without its brackets
    unsigned port = 0;
};
// "http://…" or "https://…", printable ASCII, without a user's name in it.
bool web_address(const std::string& url, WebAddress& address);

// "host:port", as "[::1]:8080" for an IPv6 address; empty when it is none.
std::string proxy_place(const std::string& text, unsigned default_port, std::string& host, unsigned& port);

// Whether Windows' list of exceptions ("*.example.com;192.168.*;<local>") names the address. This PC itself always is one.
bool proxy_bypassed(const std::string& bypass, const WebAddress& address);

// The proxies of Windows' setting ("host:port", "http=a:1;https=b:2", and what WinHTTP answers: "a:1;b:2") for the address, in
// order; none: directly. A SOCKS proxy is not one that apps are given.
std::vector<std::string> proxies_for(const std::string& proxy, const std::string& bypass, const WebAddress& address);

}  // namespace androdos
