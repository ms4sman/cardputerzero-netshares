/*
 * SPDX-License-Identifier: MIT
 */

#include "upload.h"

#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <system_error>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace fs = std::filesystem;

namespace remote {
namespace {

constexpr int kMaxDepth = 64;

std::string join(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    return a + "/" + b;
}

std::string parent_of(const std::string& path) {
    const auto slash = path.rfind('/');
    return slash == std::string::npos ? std::string{} : path.substr(0, slash);
}

std::string name_of(const std::string& path) {
    const auto slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

int64_t modified_time(const fs::path& path) {
#ifndef _WIN32
    struct stat st {};
    if (::stat(path.c_str(), &st) == 0) {
        return static_cast<int64_t>(st.st_mtime);
    }
#else
    (void)path;
#endif
    return 0;
}

bool walk_local(const fs::path& dir,
                const std::string& relative,
                int depth,
                UploadPlan& plan,
                std::string& error,
                const std::atomic<bool>* cancel) {
    if (cancel && cancel->load()) {
        error = "Cancelled";
        return false;
    }
    if (depth > kMaxDepth) {
        error = "Folders are nested too deeply";
        return false;
    }
    plan.folders.push_back(relative);

    std::vector<Entry> entries;
    if (!list_local_dir(dir.string(), entries, error)) {
        return false;
    }
    for (const auto& entry : entries) {
        const std::string child_relative = join(relative, entry.name);
        if (entry.is_dir) {
            if (!walk_local(dir / entry.name, child_relative, depth + 1, plan, error, cancel)) {
                return false;
            }
        } else {
            plan.files.push_back({(dir / entry.name).string(), child_relative, entry.size});
            plan.total_bytes += entry.size;
        }
    }
    return true;
}

// Finds "name (n).ext" that doesn't exist in remote folder `dir`.
bool unique_remote_name(RemoteFs& remote, const std::string& dir, const std::string& name, std::string& out,
                        std::string& error) {
    for (int i = 1; i < 10000; ++i) {
        const std::string candidate = numbered_name(name, i);
        Entry entry;
        bool exists = false;
        if (!remote.stat(join(dir, candidate), entry, exists, error)) {
            return false;
        }
        if (!exists) {
            out = candidate;
            return true;
        }
    }
    error = "Couldn't find a free name";
    return false;
}

// Uploads one local file to remote `part`. False with `error` set, or false
// with error empty when cancelled.
bool upload_to_part(RemoteFs& remote, const UploadItem& item, const std::string& part, TransferProgress& progress,
                    std::string& error) {
    std::ifstream in(item.local_path, std::ios::binary);
    if (!in) {
        error = "Can't read " + name_of(item.local_path);
        return false;
    }
    auto writer = remote.open_write_sized(part, item.size, error);
    if (!writer) {
        return false;
    }
    const std::size_t chunk = writer->preferred_chunk();
    std::unique_ptr<char[]> buffer(new char[chunk]);
    uint64_t offset = 0;
    for (;;) {
        if (progress.cancel.load()) {
            return false;
        }
        in.read(buffer.get(), static_cast<std::streamsize>(chunk));
        const auto n = static_cast<std::size_t>(in.gcount());
        if (n == 0) {
            break;
        }
        if (!writer->write(reinterpret_cast<const uint8_t*>(buffer.get()), n, offset, error)) {
            return false;
        }
        offset += n;
        progress.bytes_done += n;
        if (!in) {
            break;  // end of file (or a read error, checked below)
        }
    }
    if (in.bad()) {
        error = "Can't read " + name_of(item.local_path);
        return false;
    }
    return writer->finish(error);
}

} // namespace

bool list_local_dir(const std::string& path, std::vector<Entry>& entries, std::string& error) {
    entries.clear();
    std::error_code ec;
    fs::directory_iterator it(path, fs::directory_options::skip_permission_denied, ec);
    if (ec) {
        error = "Can't open " + name_of(path) + ": " + ec.message();
        return false;
    }
    for (const auto& item : it) {
        std::error_code status_ec;
        const auto status = item.status(status_ec);  // follows symlinks
        if (status_ec) {
            continue;  // e.g. a broken symlink
        }
        Entry entry;
        entry.name = item.path().filename().string();
        if (fs::is_directory(status)) {
            entry.is_dir = true;
        } else if (fs::is_regular_file(status)) {
            entry.size = static_cast<uint64_t>(item.file_size(status_ec));
        } else {
            continue;  // sockets, devices, fifos
        }
        entry.modified = modified_time(item.path());
        entries.push_back(std::move(entry));
    }
    return true;
}

bool plan_upload(RemoteFs& remote,
                 const std::string& local_dir,
                 const std::vector<Entry>& selection,
                 const std::string& remote_dir,
                 UploadPlan& plan,
                 std::string& error,
                 const std::atomic<bool>* cancel) {
    plan = UploadPlan{};
    for (const auto& entry : selection) {
        const fs::path local = fs::path(local_dir) / entry.name;
        if (entry.is_dir) {
            if (!walk_local(local, entry.name, 0, plan, error, cancel)) {
                return false;
            }
        } else {
            plan.files.push_back({local.string(), entry.name, entry.size});
            plan.total_bytes += entry.size;
        }
    }

    // Which files already exist on the server? Folders that don't exist yet
    // can't contain anything, so their files aren't checked one by one.
    std::set<std::string> missing_folders;
    for (const auto& folder : plan.folders) {
        if (missing_folders.count(parent_of(folder))) {
            missing_folders.insert(folder);
            continue;
        }
        Entry entry;
        bool exists = false;
        if (!remote.stat(join(remote_dir, folder), entry, exists, error)) {
            return false;
        }
        if (!exists) {
            missing_folders.insert(folder);
        } else if (!entry.is_dir) {
            error = "A file named " + name_of(folder) + " is in the way on the server";
            return false;
        }
    }
    for (const auto& file : plan.files) {
        if (cancel && cancel->load()) {
            error = "Cancelled";
            return false;
        }
        if (missing_folders.count(parent_of(file.remote_relative))) {
            continue;
        }
        Entry entry;
        bool exists = false;
        if (!remote.stat(join(remote_dir, file.remote_relative), entry, exists, error)) {
            return false;
        }
        if (exists) {
            if (entry.is_dir) {
                error = "A folder named " + name_of(file.remote_relative) + " is in the way on the server";
                return false;
            }
            ++plan.conflicts;
        }
    }
    return true;
}

TransferResult run_upload(RemoteFs& remote,
                          const UploadPlan& plan,
                          const std::string& remote_dir,
                          ConflictPolicy policy,
                          TransferProgress& progress) {
    TransferResult result;
    progress.bytes_total = plan.total_bytes;
    progress.files_total = static_cast<uint32_t>(plan.files.size());

    for (const auto& folder : plan.folders) {
        std::string error;
        if (!remote.make_dir(join(remote_dir, folder), error)) {
            result.error = error;
            result.failed_item = folder;
            return result;
        }
    }

    for (const auto& item : plan.files) {
        if (progress.cancel.load()) {
            result.cancelled = true;
            return result;
        }
        progress.set_current(name_of(item.remote_relative));

        std::string error;
        std::string target = join(remote_dir, item.remote_relative);
        Entry existing;
        bool exists = false;
        if (!remote.stat(target, existing, exists, error)) {
            result.error = error;
            result.failed_item = item.remote_relative;
            return result;
        }
        if (exists) {
            if (policy == ConflictPolicy::Skip) {
                ++result.skipped;
                progress.bytes_done += item.size;
                ++progress.files_done;
                continue;
            }
            if (policy == ConflictPolicy::KeepBoth) {
                const std::string dir = parent_of(target);
                std::string name;
                if (!unique_remote_name(remote, dir, name_of(target), name, error)) {
                    result.error = error;
                    result.failed_item = item.remote_relative;
                    return result;
                }
                target = join(dir, name);
                exists = false;
            }
        }

        const std::string part = target + kPartSuffix;
        const bool uploaded = upload_to_part(remote, item, part, progress, error);
        if (!uploaded) {
            std::string ignored;
            remote.remove_file(part, ignored);
            if (progress.cancel.load()) {
                result.cancelled = true;
            } else {
                result.error = error;
                result.failed_item = item.remote_relative;
            }
            return result;
        }

        // SMB renames don't replace an existing file. To replace without ever
        // risking both copies: move the old file aside, move the new one into
        // place, then delete the old one. If the second step fails, the old
        // file is moved back.
        std::string backup;
        if (exists) {
            backup = target + kOldSuffix;
            std::string ignored;
            remote.remove_file(backup, ignored);  // leftover from an interrupted replace
            if (!remote.rename(target, backup, error)) {
                remote.remove_file(part, ignored);
                result.error = "Can't replace the existing file: " + error;
                result.failed_item = item.remote_relative;
                return result;
            }
        }
        if (!remote.rename(part, target, error)) {
            std::string ignored;
            if (!backup.empty()) {
                remote.rename(backup, target, ignored);
            }
            remote.remove_file(part, ignored);
            result.error = "Can't save the file: " + error;
            result.failed_item = item.remote_relative;
            return result;
        }
        if (!backup.empty()) {
            std::string ignored;
            remote.remove_file(backup, ignored);
        }
        ++result.transferred;
        ++progress.files_done;
    }

    result.ok = true;
    return result;
}

namespace {

bool ends_with(const std::string& text, const std::string& suffix) {
    return text.size() > suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

} // namespace

LeftoverCleanup clean_up_leftovers(RemoteFs& remote, const std::string& dir, std::vector<Entry>& entries,
                                   int64_t now, int64_t min_age) {
    LeftoverCleanup result;
    const auto path_of = [&dir](const std::string& name) { return dir.empty() ? name : dir + "/" + name; };
    const auto old_enough = [&](const Entry& entry) {
        return !entry.is_dir && entry.modified > 0 && now - entry.modified > min_age;
    };
    std::set<std::string> names;
    for (const auto& entry : entries) {
        names.insert(entry.name);
    }

    std::vector<Entry> kept;
    kept.reserve(entries.size());
    for (const auto& entry : entries) {
        std::string ignored;
        if (old_enough(entry) && ends_with(entry.name, kPartSuffix)) {
            if (remote.remove_file(path_of(entry.name), ignored)) {
                ++result.removed;
                continue;
            }
        } else if (old_enough(entry) && ends_with(entry.name, kOldSuffix)) {
            const std::string original = entry.name.substr(0, entry.name.size() - std::string(kOldSuffix).size());
            if (names.count(original)) {
                if (remote.remove_file(path_of(entry.name), ignored)) {
                    ++result.removed;
                    continue;
                }
            } else if (remote.rename(path_of(entry.name), path_of(original), ignored)) {
                // The replace was interrupted after the original was moved
                // aside: put it back.
                result.restored.push_back(original);
                names.insert(original);
                Entry restored = entry;
                restored.name = original;
                kept.push_back(restored);
                continue;
            }
        }
        kept.push_back(entry);
    }
    entries = std::move(kept);
    return result;
}

} // namespace remote
