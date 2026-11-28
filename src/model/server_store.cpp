/*
 * SPDX-License-Identifier: MIT
 */

#include "server_store.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace model {
namespace {

constexpr const char* kHeader =
    "# NetShares servers. Readable only by you: it can contain passwords.\n"
    "# Edited by the app; changes made while it is running may be overwritten.\n";

std::string escape(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    for (const char c : value) {
        if (c == '\\') {
            out += "\\\\";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else {
            out += c;
        }
    }
    return out;
}

std::string unescape(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '\\' && i + 1 < value.size()) {
            const char next = value[++i];
            out += next == 'n' ? '\n' : next == 'r' ? '\r' : next;
        } else {
            out += value[i];
        }
    }
    return out;
}

bool parse_bool(const std::string& value) {
    return value == "yes" || value == "true" || value == "1";
}

void set_field(ServerConfig& server, const std::string& key, const std::string& value) {
    if (key == "name") server.name = value;
    else if (key == "host") server.host = value;
    else if (key == "share") server.share = value;
    else if (key == "username") server.username = value;
    else if (key == "password") server.password = value;
    else if (key == "domain") server.domain = value;
    else if (key == "guest") server.guest = parse_bool(value);
    else if (key == "remember_password") server.remember_password = parse_bool(value);
    // Unknown keys are ignored so newer files still load in older versions.
}

std::string errno_message(const char* action, const std::string& path) {
    return std::string(action) + " " + path + ": " + std::strerror(errno);
}

#ifndef _WIN32
bool write_private_file(const std::string& path, const std::string& contents, std::string& error) {
    const std::filesystem::path target(path);
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    if (ec) {
        error = "can't create " + target.parent_path().string() + ": " + ec.message();
        return false;
    }
    ::chmod(target.parent_path().c_str(), 0700);

    const std::string temp = path + ".tmp";
    const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        error = errno_message("can't write", temp);
        return false;
    }
    // In case the temp file already existed with wider permissions.
    ::fchmod(fd, 0600);

    std::size_t written = 0;
    while (written < contents.size()) {
        const ssize_t n = ::write(fd, contents.data() + written, contents.size() - written);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            error = errno_message("can't write", temp);
            ::close(fd);
            ::unlink(temp.c_str());
            return false;
        }
        written += static_cast<std::size_t>(n);
    }
    if (::fsync(fd) != 0 || ::close(fd) != 0) {
        error = errno_message("can't write", temp);
        ::unlink(temp.c_str());
        return false;
    }
    if (::rename(temp.c_str(), path.c_str()) != 0) {
        error = errno_message("can't replace", path);
        ::unlink(temp.c_str());
        return false;
    }
    return true;
}
#else
// Windows desktop builds (development only): no POSIX permissions.
bool write_private_file(const std::string& path, const std::string& contents, std::string& error) {
    const std::filesystem::path target(path);
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    const std::string temp = path + ".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << contents;
        if (!out) {
            error = "can't write " + temp;
            return false;
        }
    }
    std::filesystem::rename(temp, target, ec);
    if (ec) {
        error = "can't replace " + path + ": " + ec.message();
        return false;
    }
    return true;
}
#endif

} // namespace

std::string default_server_store_path() {
    std::filesystem::path root;
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg && std::filesystem::path(xdg).is_absolute()) {
        root = xdg;
    } else if (const char* home = std::getenv("HOME"); home && *home) {
        root = std::filesystem::path(home) / ".config";
    } else {
        root = ".";
    }
    return (root / "netshares" / "servers.conf").string();
}

std::string serialize_servers(const std::vector<ServerConfig>& servers) {
    std::ostringstream out;
    out << kHeader;
    for (const auto& server : servers) {
        out << "\n[server]\n";
        out << "name=" << escape(server.name) << '\n';
        out << "host=" << escape(server.host) << '\n';
        out << "share=" << escape(server.share) << '\n';
        out << "guest=" << (server.guest ? "yes" : "no") << '\n';
        out << "username=" << escape(server.username) << '\n';
        out << "domain=" << escape(server.domain) << '\n';
        out << "remember_password=" << (server.remember_password ? "yes" : "no") << '\n';
        if (server.remember_password && !server.guest) {
            out << "password=" << escape(server.password) << '\n';
        }
    }
    return out.str();
}

std::vector<ServerConfig> parse_servers(const std::string& text) {
    std::vector<ServerConfig> servers;
    bool in_server = false;
    ServerConfig current;

    const auto finish = [&]() {
        if (in_server && !current.host.empty()) {
            servers.push_back(current);
        }
        current = ServerConfig{};
    };

    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line[0] == '#') {
            continue;
        }
        if (line == "[server]") {
            finish();
            in_server = true;
            continue;
        }
        const auto equals = line.find('=');
        if (!in_server || equals == std::string::npos) {
            continue;
        }
        set_field(current, line.substr(0, equals), unescape(line.substr(equals + 1)));
    }
    finish();
    return servers;
}

bool load_servers(const std::string& path, std::vector<ServerConfig>& servers, std::string& error) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        servers.clear();
        return true;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "can't read " + path;
        return false;
    }
    std::ostringstream contents;
    contents << in.rdbuf();
    servers = parse_servers(contents.str());
    return true;
}

bool save_servers(const std::string& path, const std::vector<ServerConfig>& servers, std::string& error) {
    return write_private_file(path, serialize_servers(servers), error);
}

} // namespace model
