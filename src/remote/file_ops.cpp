/*
 * SPDX-License-Identifier: MIT
 */

#include "file_ops.h"

#include "listing.h"

#include <algorithm>
#include <cctype>
#include <vector>

namespace remote {
namespace {

constexpr int kMaxDepth = 64;

std::string join(const std::string& a, const std::string& b) {
    return a.empty() ? b : a + "/" + b;
}

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text;
}

bool delete_recursive(RemoteFs& remote, const std::string& path, bool is_dir, int depth, DeleteResult& result,
                      const std::atomic<bool>* cancel, std::atomic<uint32_t>* deleted) {
    if (cancel && cancel->load()) {
        result.cancelled = true;
        return false;
    }
    std::string error;
    if (!is_dir) {
        if (!remote.remove_file(path, error)) {
            result.error = error;
            result.failed_item = path;
            return false;
        }
        ++result.files_deleted;
        if (deleted) ++*deleted;
        return true;
    }
    if (depth > kMaxDepth) {
        result.error = "Folders are nested too deeply";
        result.failed_item = path;
        return false;
    }
    std::vector<Entry> entries;
    if (!remote.list_dir(path, entries, error)) {
        result.error = error;
        result.failed_item = path;
        return false;
    }
    for (const auto& entry : entries) {
        if (!delete_recursive(remote, join(path, entry.name), entry.is_dir, depth + 1, result, cancel, deleted)) {
            return false;
        }
    }
    if (!remote.remove_dir(path, error)) {
        result.error = error;
        result.failed_item = path;
        return false;
    }
    ++result.folders_deleted;
    if (deleted) ++*deleted;
    return true;
}

} // namespace

DeleteResult delete_tree(RemoteFs& remote, const std::string& path, bool is_dir, const std::atomic<bool>* cancel,
                         std::atomic<uint32_t>* deleted) {
    DeleteResult result;
    result.ok = delete_recursive(remote, path, is_dir, 0, result, cancel, deleted);
    return result;
}

DeleteResult delete_items(RemoteFs& remote, const std::string& dir, const std::vector<Entry>& items,
                          const std::atomic<bool>* cancel, std::atomic<uint32_t>* deleted) {
    DeleteResult result;
    for (const auto& item : items) {
        const std::string path = dir.empty() ? item.name : dir + "/" + item.name;
        if (!delete_recursive(remote, path, item.is_dir, 0, result, cancel, deleted)) {
            return result;  // stops at the first failure (or cancel); the counts say how far it got
        }
    }
    result.ok = true;
    return result;
}

bool create_folder(RemoteFs& remote, const std::string& dir, const std::string& name, std::string& error) {
    if (const auto problem = validate_name(name, remote.protocol()); !problem.empty()) {
        error = problem;
        return false;
    }
    const std::string path = join(dir, name);
    Entry entry;
    bool exists = false;
    if (!remote.stat(path, entry, exists, error)) {
        return false;
    }
    if (exists) {
        error = (entry.is_dir ? "A folder" : "A file") + std::string(" with that name already exists");
        return false;
    }
    return remote.make_dir(path, error);
}

bool rename_item(RemoteFs& remote, const std::string& dir, const std::string& from, const std::string& to,
                 std::string& error) {
    if (const auto problem = validate_name(to, remote.protocol()); !problem.empty()) {
        error = problem;
        return false;
    }
    if (from == to) {
        return true;
    }
    // A case-only change refers to the same file on Windows-style servers,
    // so the "exists" check below would wrongly refuse it.
    if (lower(from) != lower(to)) {
        Entry entry;
        bool exists = false;
        if (!remote.stat(join(dir, to), entry, exists, error)) {
            return false;
        }
        if (exists) {
            error = "Something named " + to + " already exists";
            return false;
        }
    }
    return remote.rename(join(dir, from), join(dir, to), error);
}

} // namespace remote
