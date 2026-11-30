/*
 * SPDX-License-Identifier: MIT
 *
 * Uploading files and folders from the device to a RemoteFs. Runs on the
 * worker thread, like downloads (see download.h).
 *
 * Every file is written to "<name>.netshares-part" on the server and renamed
 * once complete; a cancelled or failed upload removes the part file, so the
 * share never shows a half-written file under the real name.
 *
 * If the app is killed mid-upload, those temporary files stay on the server;
 * clean_up_leftovers() tidies them up when the folder is next listed.
 */

#pragma once

#include "remote_fs.h"
#include "transfer.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace remote {

struct UploadItem {
    std::string local_path;       // absolute
    std::string remote_relative;  // relative to the destination folder
    uint64_t size = 0;
};

struct UploadPlan {
    std::vector<UploadItem> files;
    std::vector<std::string> folders;  // relative folders to create, parents first
    uint64_t total_bytes = 0;
    std::size_t conflicts = 0;         // files that already exist on the server
};

// Lists a local folder as Entries (sizes, modified times). Follows symlinks;
// skips anything that isn't a regular file or folder.
bool list_local_dir(const std::string& path, std::vector<Entry>& entries, std::string& error);

// Expands `selection` (entries inside `local_dir`) and checks which files
// already exist under `remote_dir` on the server.
bool plan_upload(RemoteFs& fs,
                 const std::string& local_dir,
                 const std::vector<Entry>& selection,
                 const std::string& remote_dir,
                 UploadPlan& plan,
                 std::string& error,
                 const std::atomic<bool>* cancel = nullptr);

TransferResult run_upload(RemoteFs& fs,
                          const UploadPlan& plan,
                          const std::string& remote_dir,
                          ConflictPolicy policy,
                          TransferProgress& progress);

// What clean_up_leftovers() did.
struct LeftoverCleanup {
    uint32_t removed = 0;                // unfinished uploads and stale backups deleted
    std::vector<std::string> restored;   // names restored from "<name>.netshares-old"
};

// Tidies up NetShares' own temporary files in `dir` (as listed in `entries`)
// left by an upload that was interrupted, usually because the app was killed:
//
//   "<name>.netshares-part"   an unfinished upload: deleted.
//   "<name>.netshares-old"    the original, moved aside while being replaced:
//                             deleted if <name> exists (the replace finished),
//                             renamed back to <name> if not (it's then the
//                             only copy of the user's file).
//
// Only files last modified more than `min_age` seconds before `now` are
// touched, so an upload in progress from another device is left alone (as is
// a file whose time is unknown). `entries` is updated to match. Failures are
// skipped: the next listing tries again.
LeftoverCleanup clean_up_leftovers(RemoteFs& fs, const std::string& dir, std::vector<Entry>& entries, int64_t now,
                                   int64_t min_age = 3600);

} // namespace remote
