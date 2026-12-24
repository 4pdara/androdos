// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The matcher of blocked sites, on a file made here; and, given the real file, that it is whole and in order.
#include "../../art/windows/sites/safe_search.hpp"
#include "../../art/windows/sites/site_lists.hpp"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>

using namespace adr_sites;
static int wrong = 0;
static void need(bool ok, const char* what) { if (!ok) { std::printf("wrong: %s\n", what); ++wrong; } }

static std::vector<unsigned char> file(const std::vector<std::vector<std::string>>& kinds) {
    std::vector<unsigned char> out{'A', 'D', 'S', 'I', 'T', 'E', 'S', '1'};
    const auto put = [&](auto value) { const auto* p = reinterpret_cast<const unsigned char*>(&value); out.insert(out.end(), p, p + sizeof value); };
    put(static_cast<uint32_t>(kinds.size()));
    for (const auto& names : kinds) put(static_cast<uint32_t>(names.size()));
    for (const auto& names : kinds) {
        std::vector<uint64_t> numbers;
        for (const auto& name : names) numbers.push_back(number(name));
        std::sort(numbers.begin(), numbers.end());
        for (const auto n : numbers) put(n);
    }
    return out;
}

int main(int argc, char** argv) {
    // The generator makes the same numbers (its own check has these two).
    need(number("") == 0xecba3df2c3383c52ull && number("example.com") == 0x19159747150b2f68ull, "the numbers of the names");
    const auto made = file({{"a.example", "adults.example"}, {"bet.example", "co.bet"}, {}, {}, {}, {}, {}, {"coin.example"}, {"vpn.example", "a.example"}});
    const Lists lists(made.data(), made.size());
    need(lists.good() && lists.count(kGambling) == 2 && lists.count(kDating) == 0, "the file is read");
    const uint32_t all = (1u << kKinds) - 1;
    need(lists.find("adults.example", all) == kAdults && lists.find("www.x.adults.example", all) == kAdults, "a name and what is in it");
    need(lists.find("notadults.example", all) == -1 && lists.find("example", all) == -1 && lists.find("adults.example.com", all) == -1, "names beside it");
    need(lists.find("bet.example", 1u << kAdults) == -1 && lists.find("bet.example", 0) == -1, "a kind that is not blocked");
    need(lists.find("a.example", 1u << kAround) == kAround && lists.find("a.example", all) == kAdults, "a name of two kinds");
    for (size_t cut = 0; cut < made.size(); ++cut) need(!Lists(made.data(), cut).good(), "a cut file");
    auto more = made;
    more.push_back(0);
    need(!Lists(more.data(), more.size()).good(), "a file with more in it");
    more = made;
    more[12] = 0xff; more[13] = 0xff; more[14] = 0xff; more[15] = 0xff;
    need(!Lists(more.data(), more.size()).good() && Lists(more.data(), more.size()).find("adults.example", all) == -1, "a count that is too large");
    need(!Lists().good() && Lists().find("adults.example", all) == -1, "no file");
    bool valid = false;
    need(kinds_of("adults,crypto", &valid) == ((1u << kAdults) | (1u << kCrypto)) && valid, "words of kinds");
    need(kinds_of("adults,other", &valid) == 1u << kAdults && !valid, "a word that is no kind");
    need(kinds_of("", &valid) == 0 && !valid, "no word");
    need(among("a.b.com", "x.org,b.com") && among("b.com", "b.com") && !among("ab.com", "b.com") && !among("b.com", "") && !among("b.com", ",,"), "the user's own lists");
    for (const char* name : {"localhost", "nas", "printer.local", "router.lan", "192.168.1.1", "x.corp"}) need(own_network(name), name);
    for (const char* name : {"example.com", "local.example.com", "1.example.com", "mylocal.net"}) need(!own_network(name), name);
    for (const char* name : {"google.com", "www.google.com", "www.google.co.il", "www.google.com.br", "www.google.fr"}) need(google_search(name), name);
    for (const char* name : {"mail.google.com", "accounts.google.com", "google.example.com", "www.google.cloud", "notgoogle.com", "google", "www.google.co.il.evil.com", "google.com.example.org"}) need(!google_search(name), name);
    need(safe_name("www.bing.com", true, false) && safe_name("duckduckgo.com", true, false) && !safe_name("www.bing.com", false, true) && !safe_name("www.youtube.com", true, false) &&
         safe_name("m.youtube.com", false, true) && !safe_name("music.youtube.com", true, true) && !safe_name("example.com", true, true), "safe search by name");
    if (argc > 1) {
        std::ifstream in(argv[1], std::ios::binary);
        const std::vector<char> data((std::istreambuf_iterator<char>(in)), {});
        const Lists real(data.data(), data.size());
        need(real.good(), "the real file");
        for (uint32_t kind = 0; kind < kKinds; ++kind) std::printf("%s %u\n", kKindNames[kind], real.count(kind));
        for (const char* name : {"google.com", "wikipedia.org", "github.com", "gov.il", "co.il", "com", "microsoft.com", "whatsapp.net", "cloudflare.com"}) need(real.find(name, all) == -1, name);
    }
    if (!wrong) std::printf("ok\n");
    return wrong != 0;
}
