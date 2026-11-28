/*
 * SPDX-License-Identifier: MIT
 *
 * Protocol-independent helpers for showing folder listings: sorting,
 * filtering, formatting and paths. No LVGL, so it can be unit tested.
 */

#pragma once

#include "remote_fs.h"

#include <cstdint>
#include <string>
#include <vector>

namespace remote {

enum class SortKey {
    Name,  // A to Z, case-insensitive
    Size,  // largest first
    Date,  // newest first
};

// Folders always come first. Ties fall back to name order.
void sort_entries(std::vector<Entry>& entries, SortKey key);

// Removes dot-files and dot-folders ("hidden" by convention on Linux/macOS
// shares) unless show_hidden is set.
void filter_hidden(std::vector<Entry>& entries, bool show_hidden);

// "0 B", "512 B", "1.0 KB", "3.5 MB", "1.2 GB": 1 KB = 1024 bytes.
std::string format_size(uint64_t bytes);

// Local time as "2026-11-27 21:14"; empty for 0.
std::string format_time(int64_t seconds);
// Local date as "2026-11-27" (fits the list's detail column); empty for 0.
std::string format_date(int64_t seconds);

// Joins path components with '/', as libsmb2 expects ("" for the root).
std::string join_path(const std::vector<std::string>& parts);

// Checks a new file or folder name. Returns an empty string if it can be
// used, otherwise a short message. SMB uses Windows' rules: no
// \ / : * ? " < > |, no trailing dot or space. SFTP servers (Linux and
// other Unix systems) only forbid "/". Both reject control characters,
// "." and "..", and names over 255 bytes.
std::string validate_name(const std::string& name, Protocol protocol = Protocol::Smb);

// Title for a location: "media", "media/Movies/Sci-Fi". The title bar
// trims long ones from the front so the current folder stays visible.
std::string location_title(const std::string& share, const std::vector<std::string>& parts);

} // namespace remote
