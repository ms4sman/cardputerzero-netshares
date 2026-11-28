/*
 * SPDX-License-Identifier: MIT
 *
 * Downloading files and folders from a RemoteFs to a local folder.
 *
 * Runs on the worker thread. The UI reads progress from a TransferProgress
 * and can cancel through it at any time.
 *
 * Every file is written to "<name>.netshares-part" and renamed only once it
 * is complete, so a cancelled or failed download never leaves a truncated
 * file under the real name.
 */

#pragma once

#include "remote_fs.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace remote {

constexpr const char* kPartSuffix = ".netshares-part";

struct DownloadItem {
    std::string remote_path;     // relative to the share root
    std::string local_relative;  // relative to the destination folder
    uint64_t size = 0;
    int64_t modified = 0;
};

struct DownloadPlan {
    std::vector<DownloadItem> files;
    std::vector<std::string> folders;  // relative folders to create, parents first
    uint64_t total_bytes = 0;
    std::size_t conflicts = 0;         // files that already exist at the destination
};

enum class ConflictPolicy {
    Replace,
    Skip,
    KeepBoth,  // save the new copy as "name (1).ext"
};

// Shared between the worker (writes) and the UI (reads, cancels).
struct TransferProgress {
    std::atomic<uint64_t> bytes_done{0};
    std::atomic<uint64_t> bytes_total{0};
    std::atomic<uint32_t> files_done{0};
    std::atomic<uint32_t> files_total{0};
    std::atomic<bool> cancel{false};

    void set_current(const std::string& name) {
        std::lock_guard<std::mutex> lock(mutex_);
        current_ = name;
    }
    std::string current() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return current_;
    }

private:
    mutable std::mutex mutex_;
    std::string current_;
};

struct DownloadResult {
    bool ok = false;
    bool cancelled = false;
    uint32_t downloaded = 0;
    uint32_t skipped = 0;
    std::string error;        // set when !ok && !cancelled
    std::string failed_item;  // the file or folder that failed
};

// Expands `selection` (entries inside `remote_dir`) into a list of files,
// walking folders, and counts files that already exist under `local_dir`.
bool plan_download(RemoteFs& fs,
                   const std::string& remote_dir,
                   const std::vector<Entry>& selection,
                   const std::string& local_dir,
                   DownloadPlan& plan,
                   std::string& error,
                   const std::atomic<bool>* cancel = nullptr);

DownloadResult run_download(RemoteFs& fs,
                            const DownloadPlan& plan,
                            const std::string& local_dir,
                            ConflictPolicy policy,
                            TransferProgress& progress);

// "photo.jpg" -> "photo (1).jpg" (or (2), ...) so that it doesn't exist in `dir`.
std::string unique_name(const std::string& dir, const std::string& name);

// Free bytes available to this user at `path` (or its nearest existing
// parent); 0 if unknown.
uint64_t free_space(const std::string& path);

// ~/Downloads/NetShares (where other CardputerZero apps save downloads too).
std::string default_download_dir();

} // namespace remote
