/*
 * SPDX-License-Identifier: MIT
 */

#include "listing.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>

namespace remote {
namespace {

bool name_less(const std::string& a, const std::string& b) {
    const auto length = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < length; ++i) {
        const int ca = std::tolower(static_cast<unsigned char>(a[i]));
        const int cb = std::tolower(static_cast<unsigned char>(b[i]));
        if (ca != cb) {
            return ca < cb;
        }
    }
    if (a.size() != b.size()) {
        return a.size() < b.size();
    }
    return a < b;  // stable order for names differing only in case
}

} // namespace

void sort_entries(std::vector<Entry>& entries, SortKey key) {
    std::stable_sort(entries.begin(), entries.end(), [key](const Entry& a, const Entry& b) {
        if (a.is_dir != b.is_dir) {
            return a.is_dir;
        }
        switch (key) {
            case SortKey::Size:
                if (!a.is_dir && a.size != b.size) {
                    return a.size > b.size;
                }
                break;
            case SortKey::Date:
                if (a.modified != b.modified) {
                    return a.modified > b.modified;
                }
                break;
            case SortKey::Name:
                break;
        }
        return name_less(a.name, b.name);
    });
}

void filter_hidden(std::vector<Entry>& entries, bool show_hidden) {
    if (show_hidden) {
        return;
    }
    entries.erase(std::remove_if(entries.begin(), entries.end(),
                                 [](const Entry& e) { return !e.name.empty() && e.name[0] == '.'; }),
                  entries.end());
}

std::string format_size(uint64_t bytes) {
    static const char* const kUnits[] = {"KB", "MB", "GB", "TB", "PB"};
    if (bytes < 1024) {
        return std::to_string(bytes) + " B";
    }
    double value = static_cast<double>(bytes) / 1024.0;
    std::size_t unit = 0;
    while (value >= 1024.0 && unit + 1 < sizeof(kUnits) / sizeof(kUnits[0])) {
        value /= 1024.0;
        ++unit;
    }
    char buffer[32];
    // One decimal below 100 ("3.5 MB"), none above ("512 MB").
    std::snprintf(buffer, sizeof(buffer), value < 99.95 ? "%.1f %s" : "%.0f %s", value, kUnits[unit]);
    return buffer;
}

namespace {

std::string format_local(int64_t seconds, const char* format) {
    if (seconds <= 0) {
        return {};
    }
    const std::time_t time = static_cast<std::time_t>(seconds);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), format, &local);
    return buffer;
}

} // namespace

std::string format_time(int64_t seconds) {
    return format_local(seconds, "%Y-%m-%d %H:%M");
}

std::string format_date(int64_t seconds) {
    return format_local(seconds, "%Y-%m-%d");
}

std::string join_path(const std::vector<std::string>& parts) {
    std::string path;
    for (const auto& part : parts) {
        if (!path.empty()) {
            path += '/';
        }
        path += part;
    }
    return path;
}

std::string validate_name(const std::string& name, Protocol protocol) {
    if (name.empty()) {
        return "Enter a name";
    }
    if (name == "." || name == "..") {
        return "That name isn't allowed";
    }
    const bool windows_rules = protocol == Protocol::Smb;
    const auto bad = name.find_first_of(windows_rules ? "\\/:*?\"<>|" : "/");
    if (bad != std::string::npos) {
        return std::string("Names can't contain ") + name[bad];
    }
    for (const unsigned char c : name) {
        if (c < 32) {
            return "Names can't contain control characters";
        }
    }
    if (windows_rules && (name.back() == '.' || name.back() == ' ')) {
        return "Names can't end with a dot or a space";
    }
    if (name.size() > 255) {
        return "That name is too long";
    }
    return {};
}

std::string location_title(const std::string& share, const std::vector<std::string>& parts) {
    if (parts.empty()) {
        return share;
    }
    return share + "/" + join_path(parts);
}

} // namespace remote
