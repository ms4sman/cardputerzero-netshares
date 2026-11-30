/*
 * SPDX-License-Identifier: MIT
 */

#include "ssh_keys.h"

#include "settings.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace model {
namespace {

// Private keys are a few KiB; anything much larger isn't one.
constexpr std::uintmax_t kMaxKeySize = 64 * 1024;

constexpr const char* kOpenSshBegin = "-----BEGIN OPENSSH PRIVATE KEY-----";
constexpr const char* kOpenSshEnd = "-----END OPENSSH PRIVATE KEY-----";

bool starts_with(const std::string& text, const std::string& prefix) {
    return text.compare(0, prefix.size(), prefix) == 0;
}

int base64_value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

// Decodes base64, skipping line breaks and stopping at '=' or after `limit`
// bytes (only the start of the key is needed).
std::string base64_prefix(const std::string& text, std::size_t limit) {
    std::string out;
    uint32_t bits = 0;
    int count = 0;
    for (const char c : text) {
        if (c == '=' || out.size() >= limit) {
            break;
        }
        const int value = base64_value(c);
        if (value < 0) {
            continue;
        }
        bits = (bits << 6) | static_cast<uint32_t>(value);
        count += 6;
        if (count >= 8) {
            count -= 8;
            out += static_cast<char>((bits >> count) & 0xFF);
        }
    }
    return out;
}

// OpenSSH's format: "openssh-key-v1\0", then the cipher name as a
// length-prefixed string ("none" when there's no passphrase).
KeyFileKind openssh_kind(const std::string& text) {
    const auto begin = text.find(kOpenSshBegin);
    const auto end = text.find(kOpenSshEnd);
    if (begin == std::string::npos || end == std::string::npos || end < begin) {
        return KeyFileKind::NotAKey;
    }
    const std::string body = text.substr(begin + std::string(kOpenSshBegin).size(),
                                         end - begin - std::string(kOpenSshBegin).size());
    const std::string data = base64_prefix(body, 64);
    const std::string magic("openssh-key-v1\0", 15);
    if (!starts_with(data, magic) || data.size() < magic.size() + 4) {
        return KeyFileKind::NotAKey;
    }
    uint32_t length = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        length = (length << 8) | static_cast<unsigned char>(data[magic.size() + i]);
    }
    const std::size_t name_at = magic.size() + 4;
    if (length == 0 || length > 32 || data.size() < name_at + length) {
        return KeyFileKind::NotAKey;
    }
    return data.compare(name_at, length, "none") == 0 ? KeyFileKind::Plain : KeyFileKind::Encrypted;
}

} // namespace

KeyFileKind key_kind_from_text(const std::string& text) {
    if (text.find(kOpenSshBegin) != std::string::npos) {
        return openssh_kind(text);
    }
    if (text.find("-----BEGIN ENCRYPTED PRIVATE KEY-----") != std::string::npos) {
        return KeyFileKind::Encrypted;  // PKCS#8 with a passphrase
    }
    for (const char* type : {"RSA ", "EC ", "DSA ", ""}) {
        if (text.find(std::string("-----BEGIN ") + type + "PRIVATE KEY-----") != std::string::npos) {
            // Old-style PEM keys mark a passphrase with a header.
            return text.find("Proc-Type: 4,ENCRYPTED") != std::string::npos ? KeyFileKind::Encrypted
                                                                             : KeyFileKind::Plain;
        }
    }
    return KeyFileKind::NotAKey;
}

KeyFileKind inspect_key_file(const std::string& path) {
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec)) {
        return KeyFileKind::Missing;
    }
    if (!std::filesystem::is_regular_file(path, ec)) {
        return KeyFileKind::NotAKey;
    }
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size > kMaxKeySize) {
        return ec ? KeyFileKind::Missing : KeyFileKind::NotAKey;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return KeyFileKind::Missing;
    }
    std::ostringstream contents;
    contents << in.rdbuf();
    return key_kind_from_text(contents.str());
}

std::string user_ssh_dir() {
    return (std::filesystem::path(home_dir()) / ".ssh").string();
}

std::vector<std::string> find_private_keys(const std::string& dir) {
    std::vector<std::string> keys;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".pub") == 0) {
            continue;
        }
        const KeyFileKind kind = inspect_key_file(it->path().string());
        if (kind == KeyFileKind::Plain || kind == KeyFileKind::Encrypted) {
            keys.push_back(it->path().string());
        }
    }
    std::sort(keys.begin(), keys.end(),
              [](const std::string& a, const std::string& b) { return key_file_name(a) < key_file_name(b); });
    return keys;
}

std::string key_file_name(const std::string& path) {
    const auto slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string expand_home(const std::string& path, const std::string& home) {
    if (path == "~") {
        return home;
    }
    if (starts_with(path, "~/")) {
        return (std::filesystem::path(home) / path.substr(2)).string();
    }
    return path;
}

} // namespace model
