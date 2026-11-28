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

std::string resolve_download_dir(const std::string& input, const std::string& home, std::string& resolved) {
    resolved.clear();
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

    fs::path path = fs::path(text).lexically_normal();
    std::string normal = path.string();
    while (normal.size() > 1 && normal.back() == '/') {
        normal.pop_back();
    }
    path = normal;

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
        if (key == "download_dir") {
            // Only absolute paths; anything else falls back to the default.
            settings.download_dir = !value.empty() && value[0] == '/' ? value : std::string();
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
