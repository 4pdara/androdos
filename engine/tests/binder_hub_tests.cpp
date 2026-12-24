// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The hub between the processes of apps and system apps (engine/src/binder_hub.cpp):
// who may call what, whose identity a call carries, and what ends with a process.
#include "../src/binder_hub.h"
#include <cstdio>
#include <string>
#include <vector>

namespace {
using androdos::BinderHub;
using Outs = BinderHub::Outs;
using Kind = BinderHub::Out::Kind;
int failures = 0;
void expect(bool ok, const char* what) {
    if (!ok) { std::printf("FAILED %s\n", what); ++failures; }
}
struct Bytes {
    std::string s;
    Bytes& u(uint32_t v) { for (int i = 0; i < 4; ++i) s.push_back(static_cast<char>((v >> (8 * i)) & 0xff)); return *this; }
    Bytes& l(uint64_t v) { return u(static_cast<uint32_t>(v & 0xffffffffu)).u(static_cast<uint32_t>(v >> 32)); }
    Bytes& t(const std::string& v) { s += v; return *this; }
};
uint32_t at(const std::string& s, size_t field) {
    uint32_t v = 0;
    for (size_t i = 0; i < 4 && field * 4 + i < s.size(); ++i) v |= static_cast<uint32_t>(static_cast<unsigned char>(s[field * 4 + i])) << (8 * i);
    return v;
}
struct R { uint32_t offset, owner; uint64_t object; };
std::string call(uint32_t id, uint32_t owner, uint64_t object, const std::vector<R>& refs = {}, uint32_t handling = 0, uint32_t options = 0, size_t data = 0) {
    Bytes b;
    b.u(BinderHub::kCall).u(id).u(owner).l(object).u(7).u(id ? 0 : 1).u(options).u(handling).u(static_cast<uint32_t>(refs.size()));
    for (const auto& r : refs) b.u(r.offset).u(r.owner).l(r.object);
    return b.t(std::string(data ? data : refs.size() * 24 + 8, 'd')).s;
}
std::string reply(uint32_t id, uint32_t status = 0, const std::vector<R>& refs = {}) {
    Bytes b;
    b.u(BinderHub::kReply).u(id).u(status).u(static_cast<uint32_t>(refs.size()));
    for (const auto& r : refs) b.u(r.offset).u(r.owner).l(r.object);
    return b.t(std::string(refs.size() * 24, 'r')).s;
}
std::string release(uint32_t owner, uint64_t object, uint32_t times) { return Bytes().u(BinderHub::kRelease).u(owner).l(object).u(times).s; }
// The first message of a kind for a process, or "".
std::string message(const Outs& outs, uint32_t process, uint32_t kind) {
    for (const auto& o : outs) if (o.kind == Kind::message && o.process == process && at(o.bytes, 0) == kind) return o.bytes;
    return {};
}
size_t count(const Outs& outs, Kind kind) { size_t n = 0; for (const auto& o : outs) n += o.kind == kind ? 1u : 0u; return n; }
// The status a call got at once, or 99.
uint32_t refused(const Outs& outs, uint32_t process) { const auto a = message(outs, process, BinderHub::kAnswer); return a.empty() ? 99 : at(a, 2); }

// Fields of kIncoming: 1 call, 2 source, 3 uid, 4 pid, 5-6 object, 7 code, 8 flags, 9 waiting, 10 refs.
struct Device {
    BinderHub hub;
    uint32_t a = 0, b = 0, system = 0;
    explicit Device(BinderHub::Limits limits = {}) : hub({{"com.system.one", 10500}, {"com.system.two", 10501}}, limits) {
        hub.package(10600, "org.app.a", "org.app.a-1");
        hub.app(10600, "org.app.a", a); hub.pid(a, 111);
        hub.app(10601, "org.app.b", b); hub.pid(b, 222);
    }
    void up() {
        for (const auto& o : hub.start(1, 0)) if (o.kind == Kind::start) system = o.process;
        hub.connected(system); hub.pid(system, 333);
    }
};

void starts_on_the_first_call() {
    Device d;
    const auto first = d.hub.receive(d.a, call(1, 1, 1), 0);
    uint32_t process = 0;
    for (const auto& o : first) if (o.kind == Kind::start) { process = o.process; expect(o.user == 1, "starts the user that was called"); }
    expect(count(first, Kind::start) == 1 && message(first, process, BinderHub::kIncoming).empty(), "the call waits for the process");
    expect(count(d.hub.receive(d.b, call(1, 1, 1), 0), Kind::start) == 0, "one process for all apps");
    const auto up = d.hub.connected(process);
    const auto got = message(up, process, BinderHub::kIncoming);
    expect(!got.empty() && at(got, 2) == d.a && at(got, 3) == 10600 && at(got, 4) == 111, "the caller is the hub's own record");
    expect(!up.empty() && at(up[0].bytes, 0) == BinderHub::kWelcome && at(up[0].bytes, 1) == process, "welcome first");
    expect(!message(up, process, BinderHub::kPackage).empty() && !message(up, process, BinderHub::kPeer).empty(), "told what the device has");
    expect(d.hub.package(10600, "org.app.a", "org.app.a-1").empty(), "the same APKs are told once");
    expect(!message(d.hub.package(10600, "org.app.a", "org.app.a-2"), process, BinderHub::kPackage).empty(), "other APKs of an app are told");
    const auto answer = d.hub.receive(process, reply(at(got, 1)), 0);
    expect(refused(answer, d.a) == BinderHub::kOk, "the answer comes back");
    expect(d.hub.receive(process, reply(at(got, 1)), 0).empty(), "one answer for a call");
    expect(refused(d.hub.receive(d.a, call(2, 2, 1, {}, 0, BinderHub::kOnlyRunning), 0), d.a) == BinderHub::kDead, "not started when only running ones are asked");
}

void apps_reach_only_what_they_were_given() {
    Device d; d.up();
    expect(refused(d.hub.receive(d.a, call(1, d.b, 1), 0), d.a) == BinderHub::kFailed, "no entry to another app");
    expect(refused(d.hub.receive(d.a, call(1, d.system, 5), 0), d.a) == BinderHub::kFailed, "no guessed object");
    expect(refused(d.hub.receive(d.a, call(1, 1, 5), 0), d.a) == BinderHub::kFailed, "the entry object only by user");
    expect(refused(d.hub.receive(d.a, call(1, 9, 1), 0), d.a) == BinderHub::kFailed, "no such user");
    expect(refused(d.hub.receive(d.a, call(1, 0, 1), 0), d.a) == BinderHub::kFailed, "apps ask the engine nothing");
    expect(refused(d.hub.receive(d.a, call(1, 1, 1, {{0, d.system, 9}}), 0), d.a) == BinderHub::kFailed, "no forged reference passed on");
    expect(refused(d.hub.receive(d.a, call(1, 1, 1, {{0, d.b, 1}}), 0), d.a) == BinderHub::kFailed, "no forged entry passed on");
    expect(refused(d.hub.receive(d.a, call(1, 5000, 1), 0), d.a) == BinderHub::kDead, "a process that is not there");
    expect(count(d.hub.receive(d.system, call(1, 0, 1), 0), Kind::question) == 1, "a system app's process asks the engine");
    // The system app gives a one of its objects; b still may not use it.
    auto got = d.hub.receive(d.a, call(2, 1, 1), 0);
    auto answer = message(d.hub.receive(d.system, reply(at(message(got, d.system, BinderHub::kIncoming), 1), 0, {{0, d.system, 5}}), 0), d.a, BinderHub::kAnswer);
    expect(at(answer, 3) == 1 && at(answer, 5) == d.system && at(answer, 6) == 5, "a reference in the answer");
    expect(!message(d.hub.receive(d.a, call(3, d.system, 5), 0), d.system, BinderHub::kIncoming).empty(), "given, so allowed");
    expect(refused(d.hub.receive(d.b, call(3, d.system, 5), 0), d.b) == BinderHub::kFailed, "not given to the other app");
    // Released, it is gone, and the owner is told once.
    const auto released = message(d.hub.receive(d.a, release(d.system, 5, 1), 0), d.system, BinderHub::kReleased);
    expect(at(released, 1) == 5 && at(released, 3) == 1, "the owner may forget it");
    expect(refused(d.hub.receive(d.a, call(4, d.system, 5), 0), d.a) == BinderHub::kFailed, "released, so refused");
    // An app's process cannot answer a call that is not its own.
    got = d.hub.receive(d.a, call(5, 1, 1), 0);
    expect(d.hub.receive(d.b, reply(at(message(got, d.system, BinderHub::kIncoming), 1)), 0).empty(), "nobody else answers");
}

void a_call_back_runs_where_the_process_waits() {
    Device d; d.up();
    const auto in = message(d.hub.receive(d.a, call(41, 1, 1, {{0, d.a, 8}}), 0), d.system, BinderHub::kIncoming);
    expect(at(in, 10) == 1 && at(in, 12) == d.a && at(in, 13) == 8, "the app's object went with the call");
    const auto back = message(d.hub.receive(d.system, call(9, d.a, 8, {}, at(in, 1)), 0), d.a, BinderHub::kIncoming);
    expect(at(back, 3) == 10500 && at(back, 4) == 333 && at(back, 9) == 41, "on the thread of call 41");
    const auto other = message(d.hub.receive(d.system, call(10, d.a, 8), 0), d.a, BinderHub::kIncoming);
    expect(at(other, 9) == 0, "another thread's call is not nested");
    const auto wrong = message(d.hub.receive(d.system, call(11, d.a, 8, {}, 777), 0), d.a, BinderHub::kIncoming);
    expect(at(wrong, 9) == 0, "a call it does not handle");
    const auto way = message(d.hub.receive(d.system, call(0, d.a, 8, {}, at(in, 1)), 0), d.a, BinderHub::kIncoming);
    expect(!way.empty() && at(way, 1) == 0 && at(way, 9) == 0, "one way: no answer and no thread");
}

void a_process_ends() {
    Device d; d.up();
    const auto in = message(d.hub.receive(d.a, call(1, 1, 1, {{0, d.a, 8}}), 0), d.system, BinderHub::kIncoming);
    expect(!in.empty(), "a call that waits");
    auto end = d.hub.gone(d.system);
    expect(refused(end, d.a) == BinderHub::kDead, "who waits learns that it died");
    expect(at(message(end, d.a, BinderHub::kReleased), 1) == 8, "what it held is released");
    expect(at(message(end, d.b, BinderHub::kGone), 1) == d.system, "all are told");
    const auto again = d.hub.receive(d.a, call(2, 1, 1), 1);
    uint32_t next = 0;
    for (const auto& o : again) if (o.kind == Kind::start) next = o.process;
    expect(next && next != d.system, "started again, as another process");
    // Five starts in a minute; then none until it passed.
    for (int i = 0; i < 6; ++i) { d.hub.gone(next); next = 0; for (const auto& o : d.hub.start(1, 2)) if (o.kind == Kind::start) next = o.process; }
    expect(next == 0 && refused(d.hub.receive(d.a, call(3, 1, 1), 3), d.a) == BinderHub::kDead, "no endless restarts");
    expect(count(d.hub.start(1, 60002), Kind::start) == 1, "after a minute it may start");
    // An app that ends: its calls are nobody's, its objects dead.
    Device e; e.up();
    const auto call2 = message(e.hub.receive(e.a, call(1, 1, 1, {{0, e.a, 8}}), 0), e.system, BinderHub::kIncoming);
    end = e.hub.gone(e.a);
    expect(at(message(end, e.system, BinderHub::kGone), 1) == e.a && e.hub.apps() == 1, "the system app is told");
    expect(at(message(e.hub.receive(e.system, reply(at(call2, 1), 0, {{0, e.system, 6}}), 0), e.system, BinderHub::kReleased), 1) == 6, "an answer to nobody returns what it held");
    expect(refused(e.hub.receive(e.system, call(4, e.a, 8), 0), e.system) == BinderHub::kDead, "a dead object");
}

void nobody_is_flooded() {
    BinderHub::Limits limits;
    limits.message = 4000; limits.queued = 10000; limits.inbox = 9000; limits.calls = 3; limits.objects = 2;
    Device d(limits); d.up();
    expect(refused(d.hub.receive(d.a, call(1, 1, 1, {}, 0, 0, 5000), 0), d.a) == BinderHub::kFailed, "a message too large");
    for (uint32_t i = 0; i < 3; ++i) expect(!message(d.hub.receive(d.a, call(2 + i, 1, 1, {}, 0, 0, 3000), 0), d.system, BinderHub::kIncoming).empty(), "fits");
    expect(d.hub.receive(d.a, call(0, 1, 1, {}, 0, 0, 3000), 0).empty(), "its share of the queue is full");
    expect(!message(d.hub.receive(d.b, call(1, 1, 1, {}, 0, 0, 3000), 0), d.system, BinderHub::kIncoming).empty(), "the other app's is not");
    d.hub.sent(d.system, d.a, 100000);
    expect(refused(d.hub.receive(d.a, call(9, 1, 1), 0), d.a) == BinderHub::kFailed, "too many calls wait");
    expect(!message(d.hub.receive(d.a, call(0, 1, 1, {{0, d.a, 5}, {24, d.a, 6}}), 0), d.system, BinderHub::kIncoming).empty(), "two objects");
    expect(message(d.hub.receive(d.a, call(0, 1, 1, {{0, d.a, 7}}), 0), d.system, BinderHub::kIncoming).empty(), "not a third");
    // The app does not read: it ends, nobody else suffers.
    size_t dropped = 0;
    for (int i = 0; i < 6; ++i) dropped += count(d.hub.receive(d.system, call(0, d.b, 1, {}, 0, 0, 3000), 0), Kind::drop);
    expect(dropped == 1, "an app that does not read is ended once");
}

void descriptors_go_along() {
    Device d; d.up();
    using File = BinderHub::File;
    int closed = 0;
    const auto file = [&](int) { return File(new int(0), [&](void* p) { delete static_cast<int*>(p); ++closed; }); };
    // A file (one handle) and a socket (two) around a binder.
    const std::vector<R> refs = {{0, 0, 0x70}, {24, d.a, 8}, {48, 0, 0x2200000011ull}};
    const auto sent = call(1, 1, 1, refs);
    const auto handles = BinderHub::handles(sent);
    expect(handles.size() == 3 && handles[0] == 0x70 && handles[1] == 0x11 && handles[2] == 0x22, "the handles a message brings");
    expect(BinderHub::handles(reply(7, 0, {{0, 0, 0x33}})) == std::vector<uint32_t>{0x33}, "and an answer");
    expect(BinderHub::handles(call(1, 1, 1, {{4, 0, 0x33}}, 0, 0, 24)).empty() && BinderHub::handles(release(1, 1, 1)).empty() && BinderHub::handles("x").empty(), "none in what is malformed");
    uint32_t number = 0;
    {
        const auto outs = d.hub.receive(d.a, sent, 0, {file(1), file(2), file(3)});
        const auto in = message(outs, d.system, BinderHub::kIncoming);
        expect(!in.empty() && closed == 0, "passed on, and kept meanwhile");
        number = at(in, 1);
        for (const auto& o : outs) {
            if (o.kind != Kind::message || o.process != d.system) continue;
            // Field 11 is the first reference: offset, owner, u64.
            expect(o.files.size() == 3 && o.files[0].first == 13 * 4 && o.files[1].first == 21 * 4 && o.files[2].first == 22 * 4, "where the receiver's handles go");
            expect(o.cost() == o.bytes.size() + 3 * BinderHub::kFileCost, "what they cost");
        }
        expect(at(in, 12) == 0 && at(in, 13) == 0 && at(in, 14) == 0 && at(in, 21) == 0 && at(in, 22) == 0, "the sender's own numbers are not told");
        expect(at(in, 16) == d.a && at(in, 17) == 8, "the binder between them");
    }
    expect(closed == 3, "closed once the message is gone");
    d.hub.sent(d.system, d.a, 1u << 20);
    // Refused: nobody gets them, and they are closed.
    closed = 0;
    expect(refused(d.hub.receive(d.a, call(2, 1, 1, {{0, 0, 0x70}}), 0), d.a) == BinderHub::kFailed, "a handle that was not taken");
    expect(refused(d.hub.receive(d.a, call(2, 1, 1, {{0, 0, 0x70}}), 0, {File()}), d.a) == BinderHub::kFailed, "one that may not be passed on");
    expect(refused(d.hub.receive(d.a, call(2, 1, 1, {{0, 0, 0x70}}), 0, {file(1), file(2)}), d.a) == BinderHub::kFailed, "more than it names");
    expect(closed == 2, "a refused message closes them");
    expect(refused(d.hub.receive(d.a, call(2, d.b, 1, {{0, 0, 0x70}}), 0, {file(1)}), d.a) == BinderHub::kFailed, "to an app: refused as any call");
    expect(closed == 3, "and that one");
    expect(refused(d.hub.receive(d.system, reply(number, 0, {{0, 0, 0x70}}), 0, {File()}), d.a) == BinderHub::kFailed, "an answer without its file failed");
    std::vector<R> many; std::vector<File> all;
    for (uint32_t i = 0; i < 129; ++i) { many.push_back({i * 24, 0, 0x70}); all.push_back(file(1)); }
    expect(refused(d.hub.receive(d.a, call(3, 1, 1, many), 0, all), d.a) == BinderHub::kFailed, "too many in one message");
    all.clear();
    // For a process that starts they wait with the message; one that never comes closes them.
    closed = 0;
    d.hub.receive(d.a, call(0, 2, 1, {{0, 0, 0x70}}), 0, {file(1)});
    expect(closed == 0, "kept for a process that starts");
    const auto up = d.hub.connected(d.hub.running(2));
    size_t files = 0;
    for (const auto& o : up) files += o.files.size();
    expect(files == 1, "and given to it");
    d.hub.gone(d.hub.running(2));
    closed = 0;
    d.hub.receive(d.a, call(0, 2, 1, {{0, 0, 0x70}}), 1, {file(1)});
    d.hub.gone(d.hub.running(2));
    expect(closed == 1, "closed when it never comes");
}

void nonsense() {
    Device d; d.up();
    for (const auto& bad : {std::string(), std::string("abc"), Bytes().u(99).s, Bytes().u(1).u(1).s, call(1, 1, 1).substr(0, 38),
                            call(1, 1, 1, {{4, d.a, 5}}, 0, 0, 24), call(1, 1, 1, {{2, d.a, 5}}), call(1, 1, 1, {{0, d.a, 5}, {8, d.a, 6}}),
                            Bytes().u(1).u(1).u(1).l(1).u(0).u(0).u(0).u(0).u(0xffffffffu).t("x").s})
        expect(count(d.hub.receive(d.a, bad, 0), Kind::drop) == 1, "malformed: the process ends");
    expect(d.hub.receive(12345, call(1, 1, 1), 0).empty(), "from nobody");
    expect(d.hub.receive(d.a, release(d.system, 77, 0xffffffffu), 0).empty(), "releases what it never had");
}
}  // namespace

int main() {
    starts_on_the_first_call();
    apps_reach_only_what_they_were_given();
    a_call_back_runs_where_the_process_waits();
    a_process_ends();
    nobody_is_flooded();
    descriptors_go_along();
    nonsense();
    std::printf(failures ? "%d checks failed\n" : "binder hub: all checks passed\n", failures);
    return failures ? 1 : 0;
}
