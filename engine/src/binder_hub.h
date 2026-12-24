// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Binder transactions between the processes of one device (an app, and the
// system apps' own processes; art/framework/SYSTEM-APPS.md "Processes of
// their own"): the part the Binder driver has in Android's kernel. Portable
// and without threads or handles; system_host.cpp moves the bytes.
//
// Nothing a process writes is trusted. The hub alone says who calls (UID and
// PID), lets a process use only the objects it was given, and bounds what one
// process can make it or another process hold.
//
// Messages are little endian, unsigned: a u32 kind, then the fields named at
// each kind. "refs" is a u32 count, then for each the u32 offset of the
// binder's record in the data, the u32 process that owns the object and its
// u64 number there. "data" is the rest of the message.
//
// An owner of 0 is a file descriptor instead, whose record is in the data as a
// binder's is: the u64 holds up to two Windows handles of the process that
// sends (low and high u32; the high one 0 for a file), made for this message
// alone. The Windows side takes them out of that process before the hub sees
// the message, and puts them into the receiver's as it writes the message.
#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace androdos {

class BinderHub {
public:
    // From a process.
    static constexpr uint32_t kCall = 1;     // u32 call (0: one way), u32 owner, u64 object, u32 code, u32 flags, u32 options, u32 handling, refs, data
    static constexpr uint32_t kReply = 2;    // u32 call, u32 status, refs, data
    static constexpr uint32_t kRelease = 3;  // u32 owner, u64 object, u32 times received
    // To a process.
    static constexpr uint32_t kWelcome = 10;   // u32 own number
    static constexpr uint32_t kIncoming = 11;  // u32 call (0: one way), u32 source, u32 uid, u32 pid, u64 object, u32 code, u32 flags, u32 waiting, refs, data
    static constexpr uint32_t kAnswer = 12;    // u32 call, u32 status, refs, data
    static constexpr uint32_t kReleased = 13;  // u64 object, u32 times sent
    static constexpr uint32_t kGone = 14;      // u32 process
    static constexpr uint32_t kPeer = 15;      // u32 process, u32 system user (1 and up; 0: an app), u32 uid, name
    static constexpr uint32_t kPackage = 16;   // u32 uid, "<app id> <folder>": an app this device has, its APKs at /data/app/<folder>
    // Status of a reply.
    static constexpr uint32_t kOk = 0, kDead = 1, kFailed = 2, kUnknown = 3;  // kUnknown: the object does not know the code
    // Options of a call: only when the system process already runs.
    static constexpr uint32_t kOnlyRunning = 1;
    // Owners below this number name a system user (1 and up), whichever
    // process runs it now; 0 is the engine itself (a question).
    static constexpr uint32_t kFirstProcess = 1000;
    // Every process's entry object (HostPeer).
    static constexpr uint64_t kEntry = 1;

    struct Limits {
        size_t message = 4u << 20;       // of one message
        size_t queued = 16u << 20;       // one process's bytes in the system processes' queues
        size_t inbox = 32u << 20;        // an app's own queue: one that does not read is ended
        size_t calls = 128;              // of one process that wait for an answer
        size_t objects = 65536;          // one process's objects that others hold
        size_t files = 128;              // descriptors of one message
        size_t starts = 5;               // of one system process in start_window_ms
        uint64_t start_window_ms = 60000;
    };
    // A handle the hub keeps for a message on its way: closed with the last of these.
    using File = std::shared_ptr<void>;
    // What a descriptor costs in the bounds of a queue, in bytes.
    static constexpr size_t kFileCost = 4096;
    struct Out {
        enum class Kind {
            message,  // `bytes` and `files` for `process`; then sent(process, source, cost())
            start,    // start system user `user` as `process`: then connected() or gone()
            question, // `bytes`, asked by `process` in call `call`: then answer()
            drop,     // end `process`: it broke the protocol (`bytes` says how)
        } kind = Kind::message;
        uint32_t process = 0;
        uint32_t source = 0;
        std::string bytes;
        uint32_t user = 0;
        uint32_t call = 0;
        // Where in `bytes` the receiver's own u32 handle of each goes.
        std::vector<std::pair<size_t, File>> files;
        size_t cost() const { return bytes.size() + files.size() * kFileCost; }
    };
    using Outs = std::vector<Out>;

    // The system users in the manifest's order: name and UID.
    explicit BinderHub(std::vector<std::pair<std::string, uint32_t>> users) : BinderHub(std::move(users), Limits()) {}
    BinderHub(std::vector<std::pair<std::string, uint32_t>> users, Limits limits);

    // An app this device has (known to the system apps, running or not) and where they find its APKs.
    // Told again only when the folder is another: the APKs changed.
    Outs package(uint32_t uid, const std::string& app_id, const std::string& folder);
    // An app's process; its number is in `process`.
    Outs app(uint32_t uid, const std::string& app_id, uint32_t& process);
    // Starts a system user's process if it does not run (`now` in ms).
    Outs start(uint32_t user, uint64_t now);
    // The process of a start request runs and reads messages.
    Outs connected(uint32_t process);
    void pid(uint32_t process, uint32_t value);
    // A process ended or could not start.
    Outs gone(uint32_t process);
    // The handles a message brings, in order, each of the process that sent it: to be
    // taken from there whether the hub passes them on or not. Empty for a malformed message.
    static std::vector<uint32_t> handles(const std::string& message);
    // `files`: what became of handles(message), a null for one that may not be passed on.
    Outs receive(uint32_t process, const std::string& message, uint64_t now, const std::vector<File>& files = {});
    Outs answer(uint32_t process, uint32_t call, const std::string& text);
    // A message left the queue it was in.
    void sent(uint32_t process, uint32_t source, size_t bytes);
    // The process of a system user, starting or up; 0: none.
    uint32_t running(uint32_t user);
    // How many apps run.
    size_t apps();

private:
    struct Ref { uint32_t offset; uint32_t owner; uint64_t object; };
    struct Process {
        uint32_t user = 0;  // 0: an app
        uint32_t uid = 0;
        uint32_t pid = 0;
        std::string name;
        bool up = false;
        std::vector<Out> waiting;  // for a process that starts
        size_t queued = 0, inbox = 0, calls = 0, objects = 0;
    };
    struct Object { uint32_t seen = 0; std::map<uint32_t, uint32_t> holders; };
    struct Call { uint32_t source, call, target, handling; };
    struct User { std::string name; uint32_t uid; uint32_t process = 0; std::deque<uint64_t> starts; };
    using Key = std::pair<uint32_t, uint64_t>;

    using Files = std::vector<File>;
    void call(uint32_t source, const std::string& message, uint64_t now, const Files& files, Outs& out);
    void reply(uint32_t source, const std::string& message, const Files& files, Outs& out);
    void release(uint32_t source, const std::string& message, Outs& out);
    bool holds(uint32_t process, uint32_t owner, uint64_t object) const;
    bool give(uint32_t from, uint32_t to, const std::vector<Ref>& refs);
    void unused(uint32_t from, const std::vector<Ref>& refs, Outs& out);
    void forget(Key key, uint32_t holder, uint32_t times, Outs& out);
    void begin(uint32_t user, uint64_t now, Outs& out);
    void put(uint32_t target, uint32_t source, std::string bytes, Outs& out, std::vector<std::pair<size_t, File>> files = {});
    void answered(uint32_t process, uint32_t call, uint32_t status, Outs& out);
    void everyone(const std::string& bytes, uint32_t except, Outs& out);
    std::string peer(uint32_t process) const;

    const Limits limits_;
    std::mutex lock_;
    std::vector<User> users_;
    struct Package { std::string id, folder; };
    std::map<uint32_t, Package> packages_;
    std::map<uint32_t, Process> processes_;
    std::map<Key, Object> objects_;
    std::unordered_map<uint32_t, Call> calls_;
    uint32_t next_process_ = kFirstProcess, next_call_ = 1;
};

}  // namespace androdos
