// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The question to a service that knows sites by kind, and its answers. With arguments: `ask NAME` writes the question to
// standard output, `read` says what an answer on standard input means (for a person who tries the real service).
#include <algorithm>
#include <cstdio>
#include "../../art/windows/sites/site_dns.hpp"

using namespace adr_sites;
static int wrong = 0;
static void need(bool ok, const char* what) { if (!ok) { std::printf("wrong: %s\n", what); ++wrong; } }
using Bytes = std::vector<uint8_t>;

static Bytes reply(int code, const Bytes& address, const Bytes& options) {
    Bytes out = question("a.example");
    out[2] = 0x81; out[3] = static_cast<uint8_t>(0x80 | code);
    out.resize(out.size() - 11);  // without the question's own option record
    out[7] = address.empty() ? 0 : 1;
    if (!address.empty()) {
        for (const int b : {0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, static_cast<int>(address.size())}) out.push_back(static_cast<uint8_t>(b));
        out.insert(out.end(), address.begin(), address.end());
    }
    for (const int b : {0, 0, 41, 4, 208, 0, 0, 0, 0, 0, static_cast<int>(options.size())}) out.push_back(static_cast<uint8_t>(b));
    out.insert(out.end(), options.begin(), options.end());
    return out;
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "ask") {
        const auto q = question(argv[2]);
        return std::fwrite(q.data(), 1, q.size(), stdout) == q.size() && !q.empty() ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "read") {
        Bytes data;
        for (int c; (c = std::getchar()) != EOF;) data.push_back(static_cast<uint8_t>(c));
        const auto v = answer(data.data(), data.size());
        std::printf("%s\n", v == Verdict::Open ? "open" : v == Verdict::Refused ? "refused" : "unknown");
        return 0;
    }
    const auto q = question("a.example");
    need(q.size() == 12 + 11 + 4 + 11 && q[12] == 1 && q[13] == 'a' && q[14] == 7 && q.back() == 0, "the question");
    need(question("").empty() && question("a..b").empty() && question(".a").empty() && question(std::string(64, 'a') + ".b").empty(), "names that are none");
    const auto is = [](const Bytes& b, Verdict v, const char* what) { need(answer(b.data(), b.size()) == v, what); };
    is(reply(0, {93, 184, 216, 34}, {}), Verdict::Open, "an address");
    is(reply(0, {}, {}), Verdict::Open, "a name without an address of this kind");
    is(reply(3, {}, {}), Verdict::Open, "no such name");
    is(reply(2, {}, {}), Verdict::Unknown, "the server failed");
    is(reply(5, {}, {}), Verdict::Unknown, "the server will not answer");
    is(reply(0, {0, 0, 0, 0}, {}), Verdict::Refused, "the address nowhere");
    is(reply(0, {93, 184, 216, 34}, {0, 15, 0, 2, 0, 17}), Verdict::Refused, "17, Filtered");
    is(reply(0, {}, {0, 15, 0, 5, 0, 16, 'x', 'y', 'z'}), Verdict::Refused, "16, Censored, with a text");
    is(reply(0, {93, 184, 216, 34}, {0, 15, 0, 2, 0, 3}), Verdict::Open, "3, an old answer, is no refusal");
    is(reply(0, {93, 184, 216, 34}, {0, 12, 0, 3, 0, 0, 0, 0, 15, 0, 2, 0, 16}), Verdict::Refused, "a second option");
    is(reply(0, {93, 184, 216, 34}, {0, 15, 0, 9, 0, 17}), Verdict::Unknown, "an option longer than its record");
    is(q, Verdict::Unknown, "a question is no answer");
    for (const auto& whole : {reply(0, {0, 0, 0, 0}, {0, 15, 0, 2, 0, 17}), reply(0, {1, 2, 3, 4}, {})})
        for (size_t cut = 0; cut < whole.size(); ++cut) need(answer(Bytes(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(cut)).data(), cut) == Verdict::Unknown, "a cut answer");
    Bytes loop = reply(0, {1, 2, 3, 4}, {});
    loop[12] = 0xff;
    for (size_t i = 12; i < loop.size(); ++i) { auto b = loop; b[i] ^= 0x55; (void)answer(b.data(), b.size()); }  // the sanitizer watches
    if (!wrong) std::printf("ok\n");
    return wrong != 0;
}
