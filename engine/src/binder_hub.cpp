// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "binder_hub.h"
#include <algorithm>

namespace androdos {
namespace {

struct Writer {
    std::string bytes;
    Writer& u32(uint32_t value) {
        for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<char>((value >> (8 * i)) & 0xff));
        return *this;
    }
    Writer& u64(uint64_t value) { return u32(static_cast<uint32_t>(value & 0xffffffffu)).u32(static_cast<uint32_t>(value >> 32)); }
    Writer& text(const std::string& value) { bytes += value; return *this; }
};

struct Reader {
    const std::string& bytes;
    size_t at = 0;
    bool ok = true;
    explicit Reader(const std::string& message) : bytes(message) {}
    uint32_t u32() {
        if (bytes.size() - at < 4) { ok = false; at = bytes.size(); return 0; }
        uint32_t value = 0;
        for (size_t i = 0; i < 4; ++i) value |= static_cast<uint32_t>(static_cast<unsigned char>(bytes[at + i])) << (8 * i);
        at += 4;
        return value;
    }
    uint64_t u64() { const uint64_t low = u32(); return low | static_cast<uint64_t>(u32()) << 32; }
};

constexpr uint32_t kDescriptor = 0;  // the owner of a file descriptor's reference
constexpr size_t kRefBytes = 16, kRecordBytes = 24;  // a reference here; flat_binder_object in the data

}  // namespace

BinderHub::BinderHub(std::vector<std::pair<std::string, uint32_t>> users, Limits limits) : limits_(limits) {
    for (auto& user : users) { User u; u.name = std::move(user.first); u.uid = user.second; users_.push_back(std::move(u)); }
}

std::string BinderHub::peer(uint32_t process) const {
    const Process& p = processes_.at(process);
    return Writer().u32(kPeer).u32(process).u32(p.user).u32(p.uid).text(p.name).bytes;
}

// To the queue of a process, or kept until it runs.
void BinderHub::put(uint32_t target, uint32_t source, std::string bytes, Outs& out, std::vector<std::pair<size_t, File>> files) {
    const auto to = processes_.find(target);
    if (to == processes_.end()) return;
    Out o; o.process = target; o.source = source; o.bytes = std::move(bytes); o.files = std::move(files);
    const size_t cost = o.cost();
    // Who fills a queue answers for it: the caller for a system app's, the app for its own.
    if (to->second.user) {
        const auto from = processes_.find(source);
        if (from != processes_.end()) from->second.queued += cost;
    } else {
        const bool full = to->second.inbox > limits_.inbox;
        to->second.inbox += cost;
        if (to->second.inbox > limits_.inbox) {
            if (!full) { Out end; end.kind = Out::Kind::drop; end.process = target; end.bytes = "does not read its messages"; out.push_back(std::move(end)); }
            return;
        }
    }
    if (to->second.up) out.push_back(std::move(o));
    else to->second.waiting.push_back(std::move(o));
}

void BinderHub::everyone(const std::string& bytes, uint32_t except, Outs& out) {
    for (const auto& p : processes_) if (p.first != except) put(p.first, 0, bytes, out);
}

BinderHub::Outs BinderHub::package(uint32_t uid, const std::string& app_id, const std::string& folder) {
    const std::lock_guard<std::mutex> hold(lock_);
    Outs out;
    const auto known = packages_.find(uid);
    if (known != packages_.end() && known->second.folder == folder) return out;
    packages_[uid] = {app_id, folder};
    const auto bytes = Writer().u32(kPackage).u32(uid).text(app_id + " " + folder).bytes;
    for (const auto& p : processes_) if (p.second.user && p.second.up) put(p.first, 0, bytes, out);
    return out;
}

BinderHub::Outs BinderHub::app(uint32_t uid, const std::string& app_id, uint32_t& process) {
    const std::lock_guard<std::mutex> hold(lock_);
    Outs out;
    process = next_process_++;
    Process p; p.uid = uid; p.name = app_id; p.up = true;
    processes_.emplace(process, std::move(p));
    put(process, 0, Writer().u32(kWelcome).u32(process).bytes, out);
    const auto self = peer(process);
    for (const auto& other : processes_) {
        if (!other.second.user) continue;  // apps are not told of one another
        put(process, 0, peer(other.first), out);
        if (other.second.up) put(other.first, 0, self, out);
    }
    return out;
}

void BinderHub::begin(uint32_t user, uint64_t now, Outs& out) {
    User& u = users_[user - 1];
    if (u.process) return;
    while (!u.starts.empty() && now - u.starts.front() >= limits_.start_window_ms) u.starts.pop_front();
    if (u.starts.size() >= limits_.starts) return;
    u.starts.push_back(now);
    u.process = next_process_++;
    Process p; p.user = user; p.uid = u.uid; p.name = u.name;
    processes_.emplace(u.process, std::move(p));
    everyone(peer(u.process), u.process, out);
    Out o; o.kind = Out::Kind::start; o.process = u.process; o.user = user;
    out.push_back(std::move(o));
}

BinderHub::Outs BinderHub::start(uint32_t user, uint64_t now) {
    const std::lock_guard<std::mutex> hold(lock_);
    Outs out;
    if (user >= 1 && user <= users_.size()) begin(user, now, out);
    return out;
}

BinderHub::Outs BinderHub::connected(uint32_t process) {
    const std::lock_guard<std::mutex> hold(lock_);
    Outs out;
    const auto found = processes_.find(process);
    if (found == processes_.end() || found->second.up) return out;
    auto waiting = std::move(found->second.waiting);
    found->second.waiting.clear();
    found->second.up = true;
    // What the device has comes before what anyone asks of it.
    put(process, 0, Writer().u32(kWelcome).u32(process).bytes, out);
    for (const auto& p : packages_) put(process, 0, Writer().u32(kPackage).u32(p.first).text(p.second.id + " " + p.second.folder).bytes, out);
    for (const auto& p : processes_) if (p.first != process) put(process, 0, peer(p.first), out);
    for (auto& o : waiting) out.push_back(std::move(o));
    return out;
}

void BinderHub::pid(uint32_t process, uint32_t value) {
    const std::lock_guard<std::mutex> hold(lock_);
    const auto found = processes_.find(process);
    if (found != processes_.end()) found->second.pid = value;
}

void BinderHub::sent(uint32_t process, uint32_t source, size_t bytes) {
    const std::lock_guard<std::mutex> hold(lock_);
    const auto to = processes_.find(process);
    const bool app = to != processes_.end() && !to->second.user;
    if (app) to->second.inbox -= std::min(to->second.inbox, bytes);
    const auto from = processes_.find(source);
    if (!app && from != processes_.end()) from->second.queued -= std::min(from->second.queued, bytes);
}

uint32_t BinderHub::running(uint32_t user) {
    const std::lock_guard<std::mutex> hold(lock_);
    return user >= 1 && user <= users_.size() ? users_[user - 1].process : 0;
}

size_t BinderHub::apps() {
    const std::lock_guard<std::mutex> hold(lock_);
    size_t count = 0;
    for (const auto& p : processes_) if (!p.second.user) ++count;
    return count;
}

bool BinderHub::holds(uint32_t process, uint32_t owner, uint64_t object) const {
    const auto found = objects_.find({owner, object});
    return found != objects_.end() && found->second.holders.count(process) != 0;
}

// Whether `from` may pass all these on; then `to` holds them.
bool BinderHub::give(uint32_t from, uint32_t to, const std::vector<Ref>& refs) {
    Process& sender = processes_.at(from);
    size_t created = 0;
    for (const auto& ref : refs) {
        if (ref.owner == kDescriptor) continue;
        if (ref.owner == from) {
            if (ref.object <= kEntry) return false;
            if (!objects_.count({from, ref.object})) ++created;
        } else if (!holds(from, ref.owner, ref.object)) return false;
    }
    if (sender.objects + created > limits_.objects) return false;
    for (const auto& ref : refs) {
        if (ref.owner == kDescriptor) continue;
        auto& object = objects_[{ref.owner, ref.object}];
        if (ref.owner == from) {
            if (object.seen == 0 && object.holders.empty()) ++sender.objects;
            ++object.seen;
        }
        if (ref.owner != to) ++object.holders[to];
    }
    return true;
}

// References that reached nobody: the owner may forget that it sent them.
void BinderHub::unused(uint32_t from, const std::vector<Ref>& refs, Outs& out) {
    for (const auto& ref : refs)
        if (ref.owner == from && ref.object > kEntry) put(from, 0, Writer().u32(kReleased).u64(ref.object).u32(1).bytes, out);
}

void BinderHub::forget(Key key, uint32_t holder, uint32_t times, Outs& out) {
    const auto found = objects_.find(key);
    if (found == objects_.end()) return;
    const auto held = found->second.holders.find(holder);
    if (held == found->second.holders.end()) return;
    held->second -= std::min(held->second, times);
    if (held->second) return;
    found->second.holders.erase(held);
    if (!found->second.holders.empty()) return;
    const auto seen = found->second.seen;
    objects_.erase(found);
    const auto owner = processes_.find(key.first);
    if (owner == processes_.end()) return;
    if (owner->second.objects) --owner->second.objects;
    put(key.first, 0, Writer().u32(kReleased).u64(key.second).u32(seen).bytes, out);
}

void BinderHub::answered(uint32_t process, uint32_t call, uint32_t status, Outs& out) {
    if (call) put(process, 0, Writer().u32(kAnswer).u32(call).u32(status).u32(0).bytes, out);
}

BinderHub::Outs BinderHub::receive(uint32_t process, const std::string& message, uint64_t now, const Files& files) {
    const std::lock_guard<std::mutex> hold(lock_);
    Outs out;
    const auto found = processes_.find(process);
    if (found == processes_.end() || !found->second.up) return out;
    Reader r(message);
    switch (r.u32()) {
        case kCall: call(process, message, now, files, out); break;
        case kReply: reply(process, message, files, out); break;
        case kRelease: release(process, message, out); break;
        default: { Out o; o.kind = Out::Kind::drop; o.process = process; o.bytes = "unknown message"; out.push_back(std::move(o)); }
    }
    return out;
}

template <typename Refs>
static bool read_refs(Reader& r, Refs& refs) {
    const uint32_t count = r.u32();
    if (!r.ok || count > (r.bytes.size() - r.at) / kRefBytes) return false;
    refs.resize(count);
    for (auto& ref : refs) { ref.offset = r.u32(); ref.owner = r.u32(); ref.object = r.u64(); }
    const size_t data = r.bytes.size() - r.at;
    // In order, each a whole record of the data.
    size_t end = 0;
    for (const auto& ref : refs) {
        if (ref.offset < end || ref.offset % 4 || ref.offset > data || data - ref.offset < kRecordBytes) return false;
        end = ref.offset + kRecordBytes;
    }
    return r.ok;
}

// The handles of the descriptors among `refs`, in order.
template <typename Refs>
static std::vector<uint32_t> handles_of(const Refs& refs) {
    std::vector<uint32_t> all;
    for (const auto& ref : refs) {
        if (ref.owner != kDescriptor) continue;
        all.push_back(static_cast<uint32_t>(ref.object & 0xffffffffu));
        if (ref.object >> 32) all.push_back(static_cast<uint32_t>(ref.object >> 32));
    }
    return all;
}

// Whether every descriptor among `refs` came with its handles.
template <typename Refs>
static bool complete(const Refs& refs, const std::vector<BinderHub::File>& files, size_t most) {
    if (files.size() > most || handles_of(refs).size() != files.size()) return false;
    return std::all_of(files.begin(), files.end(), [](const BinderHub::File& file) { return file != nullptr; });
}

// The references of a message the hub passes on; a descriptor's handles are the
// receiver's own, which the Windows side writes at these places.
template <typename Refs>
static std::vector<std::pair<size_t, BinderHub::File>> write_refs(Writer& w, const Refs& refs, const std::vector<BinderHub::File>& files) {
    std::vector<std::pair<size_t, BinderHub::File>> places;
    size_t next = 0;
    w.u32(static_cast<uint32_t>(refs.size()));
    for (const auto& ref : refs) {
        w.u32(ref.offset).u32(ref.owner);
        if (ref.owner == kDescriptor) {
            places.emplace_back(w.bytes.size(), files[next++]);
            if (ref.object >> 32) places.emplace_back(w.bytes.size() + 4, files[next++]);
        }
        w.u64(ref.owner == kDescriptor ? 0 : ref.object);
    }
    return places;
}

std::vector<uint32_t> BinderHub::handles(const std::string& message) {
    Reader r(message);
    const uint32_t kind = r.u32();
    if (kind != kCall && kind != kReply) return {};
    // What comes before the references: see the kinds.
    for (int i = 0; i < (kind == kCall ? 8 : 2); ++i) r.u32();
    std::vector<Ref> refs;
    return read_refs(r, refs) ? handles_of(refs) : std::vector<uint32_t>();
}

void BinderHub::call(uint32_t source, const std::string& message, uint64_t now, const Files& files, Outs& out) {
    Reader r(message);
    r.u32();
    const uint32_t id = r.u32(), owner = r.u32();
    const uint64_t object = r.u64();
    const uint32_t code = r.u32(), flags = r.u32(), options = r.u32(), handling = r.u32();
    std::vector<Ref> refs;
    if (!read_refs(r, refs)) {
        Out o; o.kind = Out::Kind::drop; o.process = source; o.bytes = "malformed call"; out.push_back(std::move(o));
        return;
    }
    Process& from = processes_.at(source);
    const auto refuse = [&](uint32_t status) { unused(source, refs, out); answered(source, id, status, out); };
    if (message.size() > limits_.message || from.queued + message.size() > limits_.queued || (id && from.calls >= limits_.calls) ||
        !complete(refs, files, limits_.files))
        return refuse(kFailed);
    if (owner == 0) {  // a question to the engine, from a system app's process
        if (!from.user || !id || !refs.empty()) return refuse(kFailed);
        Out o; o.kind = Out::Kind::question; o.process = source; o.call = id; o.bytes = message.substr(r.at);
        out.push_back(std::move(o));
        return;
    }
    uint32_t target = owner;
    if (owner < kFirstProcess) {
        if (owner > users_.size() || object != kEntry) return refuse(kFailed);
        if (!users_[owner - 1].process && !(options & kOnlyRunning)) begin(owner, now, out);
        target = users_[owner - 1].process;
        if (!target) return refuse(kDead);
        if ((options & kOnlyRunning) && !processes_.at(target).up) return refuse(kDead);
    } else {
        const auto to = processes_.find(owner);
        if (to == processes_.end()) return refuse(kDead);
        // A system app's process reaches the entry object of everyone, an app that of the system apps only.
        const bool entry = object == kEntry && (from.user || to->second.user);
        if (!entry && !holds(source, owner, object)) return refuse(kFailed);
    }
    if (target == source) return refuse(kFailed);
    if (!give(source, target, refs)) return refuse(kFailed);
    // The call this one is made in, if it is one the process handles.
    uint32_t parent = 0, waiting = 0;
    if (handling) {
        const auto outer = calls_.find(handling);
        if (outer != calls_.end() && outer->second.target == source) parent = handling;
    }
    // A process that waits up this chain handles the call on the thread that waits.
    size_t steps = 0;
    for (uint32_t at = parent; at && id && steps < 64; ++steps) {
        const auto outer = calls_.find(at);
        if (outer == calls_.end()) break;
        if (outer->second.source == target) { waiting = outer->second.call; break; }
        at = outer->second.handling;
    }
    uint32_t number = 0;
    if (id) {
        do { number = next_call_++; } while (!number || calls_.count(number));
        calls_[number] = Call{source, id, target, parent};
        ++from.calls;
    }
    Writer w;
    w.u32(kIncoming).u32(number).u32(source).u32(from.uid).u32(from.pid).u64(object).u32(code).u32(flags).u32(waiting);
    auto places = write_refs(w, refs, files);
    w.bytes.append(message, r.at, std::string::npos);
    put(target, source, std::move(w.bytes), out, std::move(places));
}

void BinderHub::reply(uint32_t source, const std::string& message, const Files& files, Outs& out) {
    Reader r(message);
    r.u32();
    const uint32_t number = r.u32();
    uint32_t status = r.u32();
    std::vector<Ref> refs;
    if (!read_refs(r, refs)) {
        Out o; o.kind = Out::Kind::drop; o.process = source; o.bytes = "malformed reply"; out.push_back(std::move(o));
        return;
    }
    const auto found = calls_.find(number);
    if (found == calls_.end() || found->second.target != source) return unused(source, refs, out);
    const Call call = found->second;
    calls_.erase(found);
    const auto to = processes_.find(call.source);
    if (to == processes_.end()) return unused(source, refs, out);
    if (to->second.calls) --to->second.calls;
    if (status > kUnknown) status = kFailed;
    if (status == kOk && (message.size() > limits_.message || !complete(refs, files, limits_.files) || !give(source, call.source, refs))) status = kFailed;
    if (status != kOk) { unused(source, refs, out); return answered(call.source, call.call, status, out); }
    Writer w;
    w.u32(kAnswer).u32(call.call).u32(status);
    auto places = write_refs(w, refs, files);
    w.bytes.append(message, r.at, std::string::npos);
    put(call.source, source, std::move(w.bytes), out, std::move(places));
}

void BinderHub::release(uint32_t source, const std::string& message, Outs& out) {
    Reader r(message);
    r.u32();
    const uint32_t owner = r.u32();
    const uint64_t object = r.u64();
    const uint32_t times = r.u32();
    if (r.ok) forget({owner, object}, source, times, out);
}

BinderHub::Outs BinderHub::answer(uint32_t process, uint32_t call, const std::string& text) {
    const std::lock_guard<std::mutex> hold(lock_);
    Outs out;
    put(process, 0, Writer().u32(kAnswer).u32(call).u32(kOk).u32(0).text(text).bytes, out);
    return out;
}

BinderHub::Outs BinderHub::gone(uint32_t process) {
    const std::lock_guard<std::mutex> hold(lock_);
    Outs out;
    const auto found = processes_.find(process);
    if (found == processes_.end()) return out;
    if (found->second.user) users_[found->second.user - 1].process = 0;
    processes_.erase(found);
    // Its own objects are dead; what it held is released.
    for (auto it = objects_.lower_bound({process, 0}); it != objects_.end() && it->first.first == process;) it = objects_.erase(it);
    std::vector<Key> held;
    for (const auto& object : objects_) if (object.second.holders.count(process)) held.push_back(object.first);
    for (const auto& key : held) forget(key, process, UINT32_MAX, out);
    // Who waits for it learns that it died; its own calls are nobody's now.
    for (auto it = calls_.begin(); it != calls_.end();) {
        if (it->second.target != process) { ++it; continue; }
        const auto source = processes_.find(it->second.source);
        if (source != processes_.end()) {
            if (source->second.calls) --source->second.calls;
            answered(it->second.source, it->second.call, kDead, out);
        }
        it = calls_.erase(it);
    }
    everyone(Writer().u32(kGone).u32(process).bytes, process, out);
    return out;
}

}  // namespace androdos
