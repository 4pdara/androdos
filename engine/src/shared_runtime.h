// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The runtime every app of one data folder runs from, made once and read-only
// for all of them (engine/SHARED-RUNTIME.md). See shared_runtime.cpp.
#pragma once
#include "sandbox.hpp"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace androdos {

// The protected ACL of a file or folder: the system and `user` have full
// access; each SID of `apps` reads and executes, or has full access to what is
// in it when `writable`.
void set_acl(const std::filesystem::path& path, const std::wstring& user, const std::vector<std::wstring>& apps, bool writable, bool directory);
// A folder one app container writes and every AndroDos app reads (runtime_capability_sid), with all that is made in it.
void set_published_acl(const std::filesystem::path& folder, const std::wstring& user, const std::wstring& writer);

// The SID of AndroDos' own capability, which every run-app process gets and
// the shared copy names as its only reader besides the user and the system.
const std::wstring& runtime_capability_sid();

// Runs work(0) ... work(count - 1) on up to eight threads; the first exception
// is thrown again once all have ended.
void run_parallel(size_t count, const std::function<void(size_t)>& work);

std::string sha256_text(const std::string& bytes);

// Adds what is in `folder` (names, sizes and last write times) to `text`.
void describe_folder(const std::filesystem::path& folder, std::string& text);

// Why something failed, without a path of the user's.
std::string plain_reason(const std::exception& error);

struct RuntimeCopyPlan {
    std::filesystem::path data_root;
    std::string key;    // 64 hex digits: what the copy is made of
    std::wstring user;  // the user's SID
    // Puts the files into the new folder, each readable (set_acl) for
    // runtime_capability_sid() alone, and returns the lines a run logs about them.
    std::function<std::vector<std::string>(const std::filesystem::path& folder)> make;
    // The SHA-256 the file "a/b" must have; "" where nothing pins it.
    std::function<std::string(const std::string& file)> pinned;
};

// One run's use of the shared copy: its files are open without write or delete
// sharing, so what was checked stays as it is until this ends.
class SharedRuntime {
public:
    // Finds a copy with this key and checks all of it, or makes one. Throws
    // when there is none to use: the caller stages a copy of its own.
    explicit SharedRuntime(const RuntimeCopyPlan& plan);
    ~SharedRuntime();
    SharedRuntime(const SharedRuntime&) = delete;
    SharedRuntime& operator=(const SharedRuntime&) = delete;

    const std::filesystem::path& folder() const { return folder_; }
    const std::vector<std::string>& lines() const { return lines_; }
    bool made() const { return made_; }
    size_t files() const { return files_.size(); }
    uint64_t bytes() const { return bytes_; }
    // Why an earlier copy with this key was not used; "" when there was none.
    const std::string& refused() const { return refused_; }

    // Removes the copies no run uses, except the one used last, and what an
    // interrupted run left. Does nothing while another run makes a copy.
    static void clean(const std::filesystem::path& data_root);

private:
    struct Row { std::string sha256; uint64_t bytes = 0; std::string path; };
    bool find(const RuntimeCopyPlan& plan);
    void use(const std::filesystem::path& copy, const RuntimeCopyPlan& plan);
    void make(const RuntimeCopyPlan& plan);
    // Opens and hashes everything in folder_.
    std::vector<Row> hold(const std::wstring& user, std::vector<std::string>& directories);
    void release();
    std::filesystem::path folder_;
    std::vector<std::string> lines_;
    std::string refused_;
    std::vector<Handle> files_, directories_;
    Handle in_use_;
    uint64_t bytes_ = 0;
    bool made_ = false;
};

}  // namespace androdos
