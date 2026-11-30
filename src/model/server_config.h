/*
 * SPDX-License-Identifier: MIT
 *
 * A saved server (SMB, SFTP or WebDAV). Plain data with no LVGL, SMB, SSH or
 * HTTP types.
 */

#pragma once

#include <cstdint>
#include <string>

namespace model {

enum class ServerType {
    Smb,
    Sftp,
    WebDav,
};

struct ServerConfig {
    ServerType type = ServerType::Smb;
    std::string name;      // optional label; the host is shown when empty
    std::string host;      // name or IP, optionally "host:port"
    // SMB: the share; optional, when empty the app lists the server's shares.
    // SFTP: the folder to start in; optional, empty means the home folder.
    // WebDAV: the server's WebDAV path ("remote.php/dav/files/me"); empty = "/".
    std::string share;
    std::string username;
    std::string password;
    std::string domain;    // SMB only: optional workgroup or domain
    bool guest = false;    // SMB only: connect without credentials
    bool tls = true;       // WebDAV only: HTTPS (false: plain HTTP)
    // SFTP only: path of a private key to log in with; empty = password login.
    // The password field then holds the key's passphrase (empty if it has none).
    std::string key_file;
    bool remember_password = true;  // false: never saved, asked for on connect

    // SFTP, this session only (never saved): a host key fingerprint the user
    // just chose to trust. It is saved to known_hosts on the next connect.
    std::string accepted_host_key;

    std::string display_name() const { return name.empty() ? host : name; }
    bool is_sftp() const { return type == ServerType::Sftp; }
    bool is_webdav() const { return type == ServerType::WebDav; }
    // SMB servers can list their shares; the others open straight at a folder.
    bool has_share_list() const { return type == ServerType::Smb; }
    bool uses_key() const { return is_sftp() && !key_file.empty(); }
};

// 445 for SMB, 22 for SFTP, 443 for WebDAV (HTTPS).
uint16_t default_port(ServerType type);

// The same, for this server: 80 for WebDAV over plain HTTP.
uint16_t default_port(const ServerConfig& server);

// Returns an empty string when the config can be saved, otherwise a short
// message for the user.
std::string validate(const ServerConfig& config);

// Splits "host" or "host:port" (port defaults to `default_port`). Returns
// false when the port part is not a number in 1..65535.
bool split_host_port(const std::string& text, std::string& host, uint16_t& port, uint16_t default_port = 445);

} // namespace model
