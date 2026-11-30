/*
 * SPDX-License-Identifier: MIT
 *
 * NetShares' own list of trusted SFTP server keys,
 * ~/.config/netshares/known_hosts, in OpenSSH's format:
 *
 *   tower ssh-ed25519 AAAAC3Nz...
 *   [nas.local]:2222 ecdsa-sha2-nistp256 AAAAE2Vj...
 *
 * The SFTP backend (libssh) checks keys against it and adds to it when the
 * user trusts a new server. This module only answers "is a key saved for
 * this server?" and removes a server's keys ("Forget saved key"). The
 * user's own ~/.ssh/known_hosts is read by the backend but never changed.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace model {

// <config_dir()>/known_hosts.
std::string known_hosts_path();

// ~/.ssh/known_hosts (read only).
std::string user_known_hosts_path();

// <config_dir()>/trusted_certs: WebDAV certificates the user trusted (the
// format and functions are in remote/trusted_certs.h).
std::string trusted_certs_path();

// The name a known_hosts line uses for a server: "tower", or
// "[tower]:2222" for a port other than 22.
std::string known_host_name(const std::string& host, uint16_t port);

// True if the file at `path` has a line for this server. Hashed names
// ("|1|...") aren't matched: NetShares never writes them.
bool has_known_host(const std::string& path, const std::string& host, uint16_t port);

// Removes every line for this server. A missing file, or no such line, is
// not an error. Returns false with `error` set if the file can't be written.
bool forget_known_host(const std::string& path, const std::string& host, uint16_t port, std::string& error);

// Saved keys (lines) in the file; 0 if there is none.
std::size_t count_known_hosts(const std::string& path);

// Forgets every saved key (removes the file). A missing file is not an error.
bool forget_all_known_hosts(const std::string& path, std::string& error);

// Exposed for tests: the file's text without this server's lines.
std::string without_known_host(const std::string& text, const std::string& host, uint16_t port);

} // namespace model
