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
#include "transfer.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace remote {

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

using DownloadResult = TransferResult;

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

// Deletes "*.netshares-part" files under `dir` (recursively, without
// following symlinks): what's left when the app is killed mid-download.
// Stops after looking at `max_entries` entries so a huge folder can't stall
// the worker. Returns how many files it deleted. Must not run while a
// download is in progress: post it to the worker, which runs jobs in order.
std::size_t remove_partial_files(const std::string& dir, std::size_t max_entries = 50000);

} // namespace remote
