/*
 * SPDX-License-Identifier: MIT
 *
 * File management on a RemoteFs beyond single calls. Runs on the worker thread.
 */

#pragma once

#include "remote_fs.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace remote {

struct DeleteResult {
    bool ok = false;
    bool cancelled = false;
    uint32_t files_deleted = 0;
    uint32_t folders_deleted = 0;
    std::string error;
    std::string failed_item;
};

// Deletes a file, or a folder and everything in it (deepest first). Stops at
// the first failure, leaving whatever wasn't deleted yet. `deleted` (if set)
// counts files and folders removed so far, for a progress display.
DeleteResult delete_tree(RemoteFs& fs,
                         const std::string& path,
                         bool is_dir,
                         const std::atomic<bool>* cancel = nullptr,
                         std::atomic<uint32_t>* deleted = nullptr);

// Deletes several items in `dir` (files, or folders with everything in them),
// in order, sharing one result. Stops at the first failure or cancel.
DeleteResult delete_items(RemoteFs& fs,
                          const std::string& dir,
                          const std::vector<Entry>& items,
                          const std::atomic<bool>* cancel = nullptr,
                          std::atomic<uint32_t>* deleted = nullptr);

// Creates `name` inside `dir`; fails if anything with that name exists.
bool create_folder(RemoteFs& fs, const std::string& dir, const std::string& name, std::string& error);

// Renames `from` to `to` inside `dir`; fails if `to` exists (case-only
// changes, "photo.JPG" -> "photo.jpg", are allowed).
bool rename_item(RemoteFs& fs, const std::string& dir, const std::string& from, const std::string& to,
                 std::string& error);

} // namespace remote
