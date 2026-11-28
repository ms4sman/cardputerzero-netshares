/*
 * SPDX-License-Identifier: MIT
 */

#include "private_file.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace model {
namespace {

std::string errno_message(const char* action, const std::string& path) {
    return std::string(action) + " " + path + ": " + std::strerror(errno);
}

} // namespace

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

std::string config_dir() {
    std::filesystem::path root;
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg && std::filesystem::path(xdg).is_absolute()) {
        root = xdg;
    } else if (const char* home = std::getenv("HOME"); home && *home) {
        root = std::filesystem::path(home) / ".config";
    } else {
        root = ".";
    }
    return (root / "netshares").string();
}

} // namespace model
