/*
 * SPDX-License-Identifier: MIT
 */

#include "trusted_certs.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace remote {
namespace {

std::string read_text(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream contents;
    contents << in.rdbuf();
    return contents.str();
}

// The first field of a line, or "" for blank lines and comments.
std::string name_of(const std::string& line) {
    const auto start = line.find_first_not_of(" \t");
    if (start == std::string::npos || line[start] == '#') {
        return {};
    }
    const auto end = line.find_first_of(" \t", start);
    return line.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

// The file's lines, without this server's.
std::string without(const std::string& text, const std::string& name) {
    std::istringstream in(text);
    std::string out;
    for (std::string line; std::getline(in, line);) {
        if (name_of(line) != name) {
            out += line;
            out += '\n';
        }
    }
    return out;
}

// Written to a temporary file with mode 0600, then renamed into place; the
// folder is created with mode 0700 if needed (like servers.conf).
bool write_private(const std::string& path, const std::string& contents, std::string& error) {
    const std::filesystem::path target(path);
    std::error_code ec;
    if (!target.parent_path().empty() && !std::filesystem::exists(target.parent_path(), ec)) {
        std::filesystem::create_directories(target.parent_path(), ec);
        ::chmod(target.parent_path().c_str(), 0700);
    }
    const std::string temp = path + ".tmp";
    const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        error = "can't write " + temp + ": " + std::strerror(errno);
        return false;
    }
    ::fchmod(fd, 0600);
    std::size_t written = 0;
    while (written < contents.size()) {
        const ssize_t n = ::write(fd, contents.data() + written, contents.size() - written);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0) {
            error = "can't write " + temp + ": " + std::strerror(errno);
            ::close(fd);
            ::unlink(temp.c_str());
            return false;
        }
        written += static_cast<std::size_t>(n);
    }
    if (::fsync(fd) != 0 || ::close(fd) != 0 || ::rename(temp.c_str(), path.c_str()) != 0) {
        error = "can't write " + path + ": " + std::strerror(errno);
        ::unlink(temp.c_str());
        return false;
    }
    return true;
}

} // namespace

std::string trusted_cert_name(const std::string& host, uint16_t port) {
    std::string name = host;
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (name.find(':') != std::string::npos) {
        name = "[" + name + "]";  // IPv6
    }
    return name + ":" + std::to_string(port);
}

bool find_trusted_cert(const std::string& path, const std::string& host, uint16_t port, TrustedCert& cert) {
    std::ifstream in(path);
    const std::string name = trusted_cert_name(host, port);
    for (std::string line; std::getline(in, line);) {
        if (name_of(line) != name) {
            continue;
        }
        std::istringstream fields(line);
        std::string ignored;
        TrustedCert found;
        if (fields >> ignored >> found.pin >> found.fingerprint && found.pin.rfind("sha256//", 0) == 0) {
            cert = found;
            return true;
        }
    }
    return false;
}

bool add_trusted_cert(const std::string& path, const std::string& host, uint16_t port, const TrustedCert& cert,
                      std::string& error) {
    if (cert.pin.find_first_of(" \t\r\n") != std::string::npos ||
        cert.fingerprint.find_first_of(" \t\r\n") != std::string::npos) {
        error = "invalid certificate details";
        return false;
    }
    const std::string name = trusted_cert_name(host, port);
    std::string text = without(read_text(path), name);
    if (text.empty()) {
        text = "# Certificates trusted by NetShares (WebDAV servers without a certificate from a known authority).\n";
    }
    text += name + " " + cert.pin + " " + cert.fingerprint + "\n";
    return write_private(path, text, error);
}

bool forget_trusted_cert(const std::string& path, const std::string& host, uint16_t port, std::string& error) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return true;
    }
    const std::string text = read_text(path);
    const std::string kept = without(text, trusted_cert_name(host, port));
    return kept == text || write_private(path, kept, error);
}

std::size_t count_trusted_certs(const std::string& path) {
    std::ifstream in(path);
    std::size_t count = 0;
    for (std::string line; std::getline(in, line);) {
        if (!name_of(line).empty()) {
            ++count;
        }
    }
    return count;
}

bool forget_all_trusted_certs(const std::string& path, std::string& error) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
    if (ec) {
        error = ec.message();
        return false;
    }
    return true;
}

} // namespace remote
