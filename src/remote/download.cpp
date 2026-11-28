/*
 * SPDX-License-Identifier: MIT
 */

#include "download.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <system_error>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace remote {
namespace {

constexpr int kMaxDepth = 64;  // guards against pathological or looping trees

std::string join(const std::string& a, const std::string& b) {
    return a.empty() ? b : a + "/" + b;
}

bool cancelled(const std::atomic<bool>* flag) {
    return flag && flag->load();
}

bool path_exists(const fs::path& path) {
    std::error_code ec;
    return fs::exists(path, ec);
}

bool walk(RemoteFs& remote,
          const std::string& remote_path,
          const std::string& local_relative,
          int depth,
          DownloadPlan& plan,
          std::string& error,
          const std::atomic<bool>* cancel) {
    if (cancelled(cancel)) {
        error = "Cancelled";
        return false;
    }
    if (depth > kMaxDepth) {
        error = "Folders are nested too deeply";
        return false;
    }
    plan.folders.push_back(local_relative);

    std::vector<Entry> entries;
    if (!remote.list_dir(remote_path, entries, error)) {
        error = remote_path + ": " + error;
        return false;
    }
    for (const auto& entry : entries) {
        const std::string child_remote = join(remote_path, entry.name);
        const std::string child_local = join(local_relative, entry.name);
        if (entry.is_dir) {
            if (!walk(remote, child_remote, child_local, depth + 1, plan, error, cancel)) {
                return false;
            }
        } else {
            plan.files.push_back({child_remote, child_local, entry.size, entry.modified});
            plan.total_bytes += entry.size;
        }
    }
    return true;
}

#ifndef _WIN32
// Writes one file to `part`, reporting progress. Returns false with `error`
// set, or false with error empty when cancelled.
bool copy_to_part(RemoteReader& reader,
                  const std::string& part,
                  TransferProgress& progress,
                  std::string& error) {
    const int fd = ::open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        error = std::string("Can't write here: ") + std::strerror(errno);
        return false;
    }
    std::unique_ptr<uint8_t[]> buffer(new uint8_t[reader.preferred_chunk()]);
    uint64_t offset = 0;
    bool ok = true;
    for (;;) {
        if (progress.cancel.load()) {
            ok = false;
            break;
        }
        const int64_t n = reader.read(buffer.get(), reader.preferred_chunk(), offset, error);
        if (n < 0) {
            ok = false;
            break;
        }
        if (n == 0) {
            break;
        }
        std::size_t written = 0;
        while (written < static_cast<std::size_t>(n)) {
            const ssize_t w = ::write(fd, buffer.get() + written, static_cast<std::size_t>(n) - written);
            if (w < 0) {
                if (errno == EINTR) {
                    continue;
                }
                error = errno == ENOSPC ? "The CardputerZero's storage is full"
                                        : std::string("Can't write: ") + std::strerror(errno);
                ok = false;
                break;
            }
            written += static_cast<std::size_t>(w);
        }
        if (!ok) {
            break;
        }
        offset += static_cast<uint64_t>(n);
        progress.bytes_done += static_cast<uint64_t>(n);
    }
    // Make sure the data is on the SD card before the rename makes it "done".
    if (ok && ::fsync(fd) != 0) {
        error = std::string("Can't write: ") + std::strerror(errno);
        ok = false;
    }
    if (::close(fd) != 0 && ok) {
        error = std::string("Can't write: ") + std::strerror(errno);
        ok = false;
    }
    return ok;
}

void set_mtime(const std::string& path, int64_t modified) {
    if (modified <= 0) {
        return;
    }
    timespec times[2]{};
    times[0].tv_nsec = UTIME_OMIT;  // leave the access time
    times[1].tv_sec = static_cast<time_t>(modified);
    ::utimensat(AT_FDCWD, path.c_str(), times, 0);
}
#else
bool copy_to_part(RemoteReader&, const std::string&, TransferProgress&, std::string& error) {
    error = "Downloads aren't supported on Windows builds";
    return false;
}
void set_mtime(const std::string&, int64_t) {}
#endif

} // namespace

bool plan_download(RemoteFs& remote,
                   const std::string& remote_dir,
                   const std::vector<Entry>& selection,
                   const std::string& local_dir,
                   DownloadPlan& plan,
                   std::string& error,
                   const std::atomic<bool>* cancel) {
    plan = DownloadPlan{};
    for (const auto& entry : selection) {
        const std::string remote_path = join(remote_dir, entry.name);
        if (entry.is_dir) {
            if (!walk(remote, remote_path, entry.name, 0, plan, error, cancel)) {
                return false;
            }
        } else {
            plan.files.push_back({remote_path, entry.name, entry.size, entry.modified});
            plan.total_bytes += entry.size;
        }
    }
    for (const auto& file : plan.files) {
        if (path_exists(fs::path(local_dir) / file.local_relative)) {
            ++plan.conflicts;
        }
    }
    return true;
}

DownloadResult run_download(RemoteFs& remote,
                            const DownloadPlan& plan,
                            const std::string& local_dir,
                            ConflictPolicy policy,
                            TransferProgress& progress) {
    DownloadResult result;
    progress.bytes_total = plan.total_bytes;
    progress.files_total = static_cast<uint32_t>(plan.files.size());

    std::error_code ec;
    fs::create_directories(local_dir, ec);
    for (const auto& folder : plan.folders) {
        fs::create_directories(fs::path(local_dir) / folder, ec);
        if (ec) {
            result.error = "Can't create folder: " + ec.message();
            result.failed_item = folder;
            return result;
        }
    }

    for (const auto& item : plan.files) {
        if (progress.cancel.load()) {
            result.cancelled = true;
            return result;
        }
        progress.set_current(fs::path(item.local_relative).filename().string());

        fs::path target = fs::path(local_dir) / item.local_relative;
        if (path_exists(target)) {
            if (policy == ConflictPolicy::Skip) {
                ++result.skipped;
                progress.bytes_done += item.size;
                ++progress.files_done;
                continue;
            }
            if (policy == ConflictPolicy::KeepBoth) {
                target = target.parent_path() / unique_name(target.parent_path().string(), target.filename().string());
            }
        }

        const std::string part = target.string() + kPartSuffix;
        std::string error;
        auto reader = remote.open_read(item.remote_path, error);
        const bool copied = reader && copy_to_part(*reader, part, progress, error);
        reader.reset();
        if (!copied) {
            fs::remove(part, ec);
            if (progress.cancel.load()) {
                result.cancelled = true;
            } else {
                result.error = error;
                result.failed_item = item.local_relative;
            }
            return result;
        }

        set_mtime(part, item.modified);
        fs::rename(part, target, ec);  // replaces an existing file atomically
        if (ec) {
            fs::remove(part, ec);
            result.error = "Can't save the file: " + ec.message();
            result.failed_item = item.local_relative;
            return result;
        }
        ++result.transferred;
        ++progress.files_done;
    }

    result.ok = true;
    return result;
}

std::string numbered_name(const std::string& name, int number) {
    const fs::path base(name);
    std::string stem = base.stem().string();
    std::string extension = base.extension().string();
    if (stem.empty() || stem == "." ) {  // ".bashrc": keep it whole
        stem = name;
        extension.clear();
    }
    return stem + " (" + std::to_string(number) + ")" + extension;
}

std::string unique_name(const std::string& dir, const std::string& name) {
    for (int i = 1; i < 10000; ++i) {
        const std::string candidate = numbered_name(name, i);
        if (!path_exists(fs::path(dir) / candidate)) {
            return candidate;
        }
    }
    return name;
}

uint64_t free_space(const std::string& path) {
    fs::path probe(path);
    while (!probe.empty() && !path_exists(probe)) {
        probe = probe.parent_path();
    }
    std::error_code ec;
    const auto info = fs::space(probe.empty() ? fs::path(".") : probe, ec);
    return ec ? 0 : static_cast<uint64_t>(info.available);
}

std::size_t remove_partial_files(const std::string& dir, std::size_t max_entries) {
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) {
        return 0;
    }
    const std::string suffix = kPartSuffix;
    const auto is_part = [&suffix](const std::string& name) {
        return name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
    };

    std::size_t removed = 0;
    std::size_t seen = 0;
    fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (++seen > max_entries) {
            break;
        }
        const auto& entry = *it;
        std::error_code entry_ec;
        if (entry.is_symlink(entry_ec) || !entry.is_regular_file(entry_ec)) {
            continue;
        }
        if (is_part(entry.path().filename().string()) && fs::remove(entry.path(), entry_ec)) {
            ++removed;
        }
    }
    return removed;
}

} // namespace remote
