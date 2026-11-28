/*
 * SPDX-License-Identifier: MIT
 *
 * Types shared by downloads and uploads.
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace remote {

// Files are written under this suffix and renamed when complete, so an
// interrupted transfer never leaves a truncated file under the real name.
constexpr const char* kPartSuffix = ".netshares-part";
// An existing file being replaced is moved here until the new one is in place.
constexpr const char* kOldSuffix = ".netshares-old";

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

struct TransferResult {
    bool ok = false;
    bool cancelled = false;
    uint32_t transferred = 0;
    uint32_t skipped = 0;
    std::string error;        // set when !ok && !cancelled
    std::string failed_item;  // the file or folder that failed
};

// "photo.jpg" -> "photo (1).jpg": the stem/extension split used for
// keep-both names, with dot-files ("bashrc"-style) kept whole.
std::string numbered_name(const std::string& name, int number);

} // namespace remote
