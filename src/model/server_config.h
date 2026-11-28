/*
 * SPDX-License-Identifier: MIT
 *
 * A saved SMB server. Plain data with no LVGL or SMB types.
 */

#pragma once

#include <cstdint>
#include <string>

namespace model {

struct ServerConfig {
    std::string name;      // optional label; the host is shown when empty
    std::string host;      // name or IP, optionally "host:port"
    std::string share;     // optional; when empty the app lists the server's shares
    std::string username;
    std::string password;
    std::string domain;    // optional workgroup or domain
    bool guest = false;    // connect without credentials
    bool remember_password = true;  // false: never saved, asked for on connect

    std::string display_name() const { return name.empty() ? host : name; }
};

// Returns an empty string when the config can be saved, otherwise a short
// message for the user.
std::string validate(const ServerConfig& config);

// Splits "host" or "host:port" (port defaults to 445). Returns false when the
// port part is not a number in 1..65535.
bool split_host_port(const std::string& text, std::string& host, uint16_t& port);

} // namespace model
