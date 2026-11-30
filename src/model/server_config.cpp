/*
 * SPDX-License-Identifier: MIT
 */

#include "server_config.h"

#include <cctype>

namespace model {
namespace {

std::string trimmed(const std::string& text) {
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(" \t");
    return text.substr(first, last - first + 1);
}

} // namespace

uint16_t default_port(ServerType type) {
    switch (type) {
        case ServerType::Sftp: return 22;
        case ServerType::WebDav: return 443;
        case ServerType::Smb:
        default: return 445;
    }
}

uint16_t default_port(const ServerConfig& server) {
    return server.is_webdav() && !server.tls ? 80 : default_port(server.type);
}

bool split_host_port(const std::string& text, std::string& host, uint16_t& port, uint16_t default_port) {
    const std::string value = trimmed(text);
    port = default_port;

    const auto colon = value.rfind(':');
    // A second colon means an IPv6 literal without a port; leave it whole.
    if (colon == std::string::npos || value.find(':') != colon) {
        host = value;
        return true;
    }

    host = value.substr(0, colon);
    const std::string port_text = value.substr(colon + 1);
    if (port_text.empty() || port_text.size() > 5) {
        return false;
    }
    unsigned long number = 0;
    for (const char c : port_text) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            return false;
        }
        number = number * 10 + static_cast<unsigned long>(c - '0');
    }
    if (number < 1 || number > 65535) {
        return false;
    }
    port = static_cast<uint16_t>(number);
    return true;
}

std::string validate(const ServerConfig& config) {
    std::string host;
    uint16_t port = 0;
    if (!split_host_port(config.host, host, port)) {
        return "Port must be a number from 1 to 65535";
    }
    if (host.empty()) {
        return "Enter the server's name or IP address";
    }
    if (host.find_first_of(" \t/\\") != std::string::npos) {
        return "Host can't contain spaces or slashes";
    }
    if (config.is_webdav()) {
        // The path is a URL path; a pasted URL has been split by now.
        if (config.share.find_first_of("\r\n") != std::string::npos) {
            return "The path can't contain line breaks";
        }
        return {};  // a user name is optional: some servers allow guests
    }
    if (config.is_sftp()) {
        // The folder can be a path ("Music", "/srv/media").
        if (config.share.find_first_of("\r\n") != std::string::npos) {
            return "The folder can't contain line breaks";
        }
        if (trimmed(config.username).empty()) {
            return "Enter a username";
        }
        if (config.key_file.find_first_of("\r\n") != std::string::npos) {
            return "The key file path can't contain line breaks";
        }
        return {};
    }
    if (config.share.find_first_of("/\\") != std::string::npos) {
        return "Share is just the share name, without slashes";
    }
    if (!config.guest && trimmed(config.username).empty()) {
        return "Enter a username, or turn on guest access";
    }
    return {};
}

} // namespace model
