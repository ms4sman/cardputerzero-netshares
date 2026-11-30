/*
 * SPDX-License-Identifier: MIT
 */

#include "known_hosts.h"

#include "private_file.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace model {
namespace {

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// True if a known_hosts line names this server. The first field is a
// comma-separated list of names; host names compare without case.
bool line_matches(const std::string& line, const std::string& name) {
    std::size_t start = line.find_first_not_of(" \t");
    if (start == std::string::npos || line[start] == '#') {
        return false;
    }
    if (line[start] == '@') {  // "@cert-authority" / "@revoked" markers
        start = line.find_first_of(" \t", start);
        start = start == std::string::npos ? start : line.find_first_not_of(" \t", start);
        if (start == std::string::npos) {
            return false;
        }
    }
    const auto end = line.find_first_of(" \t", start);
    const std::string names = line.substr(start, end == std::string::npos ? std::string::npos : end - start);
    std::stringstream stream(names);
    for (std::string candidate; std::getline(stream, candidate, ',');) {
        if (lower(candidate) == name) {
            return true;
        }
    }
    return false;
}

std::string read_text(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream contents;
    contents << in.rdbuf();
    return contents.str();
}

} // namespace

std::string known_hosts_path() {
    return (std::filesystem::path(config_dir()) / "known_hosts").string();
}

std::string trusted_certs_path() {
    return (std::filesystem::path(config_dir()) / "trusted_certs").string();
}

std::string user_known_hosts_path() {
    const char* home = std::getenv("HOME");
    return (std::filesystem::path(home && *home ? home : ".") / ".ssh" / "known_hosts").string();
}

std::string known_host_name(const std::string& host, uint16_t port) {
    const std::string name = lower(host);
    return port == 22 ? name : "[" + name + "]:" + std::to_string(port);
}

bool has_known_host(const std::string& path, const std::string& host, uint16_t port) {
    std::ifstream in(path);
    const std::string name = known_host_name(host, port);
    for (std::string line; std::getline(in, line);) {
        if (line_matches(line, name)) {
            return true;
        }
    }
    return false;
}

std::string without_known_host(const std::string& text, const std::string& host, uint16_t port) {
    const std::string name = known_host_name(host, port);
    std::istringstream in(text);
    std::string out;
    for (std::string line; std::getline(in, line);) {
        if (!line_matches(line, name)) {
            out += line;
            out += '\n';
        }
    }
    return out;
}

bool forget_known_host(const std::string& path, const std::string& host, uint16_t port, std::string& error) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return true;
    }
    const std::string text = read_text(path);
    const std::string kept = without_known_host(text, host, port);
    if (kept == text) {
        return true;
    }
    return write_private_file(path, kept, error);
}

std::size_t count_known_hosts(const std::string& path) {
    std::ifstream in(path);
    std::size_t count = 0;
    for (std::string line; std::getline(in, line);) {
        const auto start = line.find_first_not_of(" \t\r");
        if (start != std::string::npos && line[start] != '#') {
            ++count;
        }
    }
    return count;
}

bool forget_all_known_hosts(const std::string& path, std::string& error) {
    std::error_code ec;
    std::filesystem::remove(path, ec);  // a missing file is fine
    if (ec) {
        error = ec.message();
        return false;
    }
    return true;
}

} // namespace model
