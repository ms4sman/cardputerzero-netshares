/*
 * SPDX-License-Identifier: MIT
 */

#include "settings.h"

#include "private_file.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace model {
namespace {

namespace fs = std::filesystem;

std::string trim(const std::string& value) {
    const auto first = value.find_first_not_of(" \t");
    if (first == std::string::npos) {
        return {};
    }
    const auto last = value.find_last_not_of(" \t");
    return value.substr(first, last - first + 1);
}

bool writable(const fs::path& path) {
#ifndef _WIN32
    return ::access(path.c_str(), W_OK | X_OK) == 0;
#else
    (void)path;
    return true;
#endif
}

} // namespace

std::string default_settings_path() {
    return (fs::path(config_dir()) / "settings.conf").string();
}

std::string home_dir() {
    const char* home = std::getenv("HOME");
    return home && *home ? home : "/";
}

std::string default_download_dir() {
    const char* home = std::getenv("HOME");
    const fs::path base = home && *home ? fs::path(home) / "Downloads" : fs::path("Downloads");
    return (base / "NetShares").string();
}

std::string download_dir(const Settings& settings) {
    return settings.download_dir.empty() ? default_download_dir() : settings.download_dir;
}

namespace {

// "~/Music/" -> "/home/pi/Music". Returns a message if it isn't a usable
// absolute path.
std::string normalize_folder(const std::string& input, const std::string& home, std::string& normal) {
    std::string text = trim(input);
    if (text.empty()) {
        return "Enter a folder, like ~/Downloads";
    }
    if (text.find_first_of("\r\n") != std::string::npos) {
        return "The folder name can't contain line breaks";
    }
    if (text == "~" || text.rfind("~/", 0) == 0) {
        text = home + text.substr(1);
    }
    if (text.empty() || text[0] != '/') {
        return "Use a full path, like ~/Downloads";
    }
    normal = fs::path(text).lexically_normal().string();
    while (normal.size() > 1 && normal.back() == '/') {
        normal.pop_back();
    }
    return {};
}

} // namespace

const char* existing_files_label(ExistingFiles choice) {
    switch (choice) {
        case ExistingFiles::KeepBoth: return "Keep both";
        case ExistingFiles::Replace: return "Replace";
        case ExistingFiles::Skip: return "Skip";
        case ExistingFiles::Ask:
        default: return "Ask";
    }
}

std::string upload_dir(const Settings& settings) {
    std::error_code ec;
    if (!settings.upload_dir.empty() && fs::is_directory(settings.upload_dir, ec)) {
        return settings.upload_dir;
    }
    return home_dir();
}

std::string resolve_upload_dir(const std::string& input, const std::string& home, std::string& resolved) {
    resolved.clear();
    std::string normal;
    if (auto error = normalize_folder(input, home, normal); !error.empty()) {
        return error;
    }
    std::error_code ec;
    if (!fs::exists(normal, ec)) {
        return "There's no folder there";
    }
    if (!fs::is_directory(normal, ec)) {
        return "That's a file, not a folder";
    }
#ifndef _WIN32
    if (::access(normal.c_str(), R_OK | X_OK) != 0) {
        return "You can't open that folder";
    }
#endif
    resolved = normal;
    return {};
}

std::string resolve_download_dir(const std::string& input, const std::string& home, std::string& resolved) {
    resolved.clear();
    std::string normal;
    if (auto error = normalize_folder(input, home, normal); !error.empty()) {
        return error;
    }
    const fs::path path = normal;

    std::error_code ec;
    if (fs::exists(path, ec)) {
        if (!fs::is_directory(path, ec)) {
            return "That's a file, not a folder";
        }
        if (!writable(path)) {
            return "You can't save files in that folder";
        }
    } else {
        // Created on the first download: the nearest existing parent must allow that.
        fs::path parent = path.parent_path();
        while (!parent.empty() && !fs::exists(parent, ec)) {
            parent = parent.parent_path();
        }
        if (parent.empty() || !fs::is_directory(parent, ec) || !writable(parent)) {
            return "Can't create that folder";
        }
    }
    resolved = normal;
    return {};
}

std::string display_path(const std::string& path, const std::string& home) {
    if (home.empty() || home == "/" || path.rfind(home, 0) != 0) {
        return path;
    }
    if (path.size() == home.size()) {
        return "~";
    }
    if (path[home.size()] == '/') {
        return "~" + path.substr(home.size());
    }
    return path;  // "/home/pi2" is not under "/home/pi"
}

std::string serialize_settings(const Settings& settings) {
    std::ostringstream out;
    out << "# NetShares settings. Edited by the app.\n";
    if (!settings.download_dir.empty()) {
        out << "download_dir=" << settings.download_dir << '\n';
    }
    if (!settings.upload_dir.empty()) {
        out << "upload_dir=" << settings.upload_dir << '\n';
    }
    static const char* existing[] = {"ask", "keep_both", "replace", "skip"};
    out << "existing_files=" << existing[static_cast<int>(settings.existing_files)] << '\n';
    static const char* sort[] = {"name", "size", "date"};
    out << "sort=" << sort[static_cast<int>(settings.sort_order)] << '\n';
    out << "show_hidden=" << (settings.show_hidden ? "yes" : "no") << '\n';
    return out.str();
}

Settings parse_settings(const std::string& text) {
    Settings settings;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line[0] == '#') {
            continue;
        }
        const auto equals = line.find('=');
        if (equals == std::string::npos) {
            continue;
        }
        const std::string key = trim(line.substr(0, equals));
        const std::string value = line.substr(equals + 1);
        // Only absolute paths; anything else falls back to the default. An
        // unknown value keeps the default too.
        const bool absolute = !value.empty() && value[0] == '/';
        if (key == "download_dir") {
            settings.download_dir = absolute ? value : std::string();
        } else if (key == "upload_dir") {
            settings.upload_dir = absolute ? value : std::string();
        } else if (key == "existing_files") {
            settings.existing_files = value == "keep_both" ? ExistingFiles::KeepBoth
                                      : value == "replace" ? ExistingFiles::Replace
                                      : value == "skip"    ? ExistingFiles::Skip
                                                           : ExistingFiles::Ask;
        } else if (key == "sort") {
            settings.sort_order = value == "size" ? SortOrder::Size
                                  : value == "date" ? SortOrder::Date
                                                    : SortOrder::Name;
        } else if (key == "show_hidden") {
            settings.show_hidden = value == "yes";
        }
    }
    return settings;
}

bool load_settings(const std::string& path, Settings& settings, std::string& error) {
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        settings = Settings{};
        return true;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "can't read " + path;
        return false;
    }
    std::ostringstream contents;
    contents << in.rdbuf();
    settings = parse_settings(contents.str());
    return true;
}

bool save_settings(const std::string& path, const Settings& settings, std::string& error) {
    return write_private_file(path, serialize_settings(settings), error);
}

} // namespace model
