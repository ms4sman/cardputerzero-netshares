/*
 * SPDX-License-Identifier: MIT
 *
 * A saved server (SMB or SFTP). Plain data with no LVGL, SMB or SSH types.
 */

#pragma once

#include <cstdint>
#include <string>

namespace model {

enum class ServerType {
    Smb,
    Sftp,
};

struct ServerConfig {
    ServerType type = ServerType::Smb;
    std::string name;      // optional label; the host is shown when empty
    std::string host;      // name or IP, optionally "host:port"
    // SMB: the share; optional, when empty the app lists the server's shares.
    // SFTP: the folder to start in; optional, empty means the home folder.
    std::string share;
    std::string username;
    std::string password;
    std::string domain;    // SMB only: optional workgroup or domain
    bool guest = false;    // SMB only: connect without credentials
    // SFTP only: path of a private key to log in with; empty = password login.
    // The password field then holds the key's passphrase (empty if it has none).
    std::string key_file;
    bool remember_password = true;  // false: never saved, asked for on connect

    // SFTP, this session only (never saved): a host key fingerprint the user
    // just chose to trust. It is saved to known_hosts on the next connect.
    std::string accepted_host_key;

    std::string display_name() const { return name.empty() ? host : name; }
    bool is_sftp() const { return type == ServerType::Sftp; }
    bool uses_key() const { return is_sftp() && !key_file.empty(); }
};

// 445 for SMB, 22 for SFTP.
uint16_t default_port(ServerType type);

// Returns an empty string when the config can be saved, otherwise a short
// message for the user.
std::string validate(const ServerConfig& config);

// Splits "host" or "host:port" (port defaults to `default_port`). Returns
// false when the port part is not a number in 1..65535.
bool split_host_port(const std::string& text, std::string& host, uint16_t& port, uint16_t default_port = 445);

} // namespace model
