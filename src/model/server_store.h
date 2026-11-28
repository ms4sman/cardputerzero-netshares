/*
 * SPDX-License-Identifier: MIT
 *
 * Loads and saves the server list.
 *
 * The file can contain passwords, so it is created readable by the user only
 * (0600, in a 0700 folder) and replaced atomically: a crash mid-save leaves
 * the previous file intact. Passwords are stored as plain text; the file
 * permissions are the protection, as with other Linux client configs.
 *
 * Format (one block per server; values escape '\' as "\\" and newlines as
 * "\n"):
 *
 *   [server]
 *   type=smb            (or sftp; files without it are SMB)
 *   name=Tower
 *   host=tower
 *   ...
 */

#pragma once

#include "server_config.h"

#include <string>
#include <vector>

namespace model {

// $XDG_CONFIG_HOME/netshares/servers.conf, else ~/.config/netshares/servers.conf.
std::string default_server_store_path();

// A missing file is not an error: it loads as an empty list.
bool load_servers(const std::string& path, std::vector<ServerConfig>& servers, std::string& error);
bool save_servers(const std::string& path, const std::vector<ServerConfig>& servers, std::string& error);

// Exposed for tests.
std::string serialize_servers(const std::vector<ServerConfig>& servers);
std::vector<ServerConfig> parse_servers(const std::string& text);

} // namespace model
