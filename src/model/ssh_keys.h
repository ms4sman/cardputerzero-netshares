/*
 * SPDX-License-Identifier: MIT
 *
 * SSH private key files for SFTP logins: finding them in ~/.ssh for the
 * server form's picker, and telling whether one needs a passphrase (so the
 * app asks for it only when it does). Reads the files; doesn't use libssh.
 */

#pragma once

#include <string>
#include <vector>

namespace model {

enum class KeyFileKind {
    Missing,    // no such file, or not readable
    NotAKey,    // a file, but not a private key NetShares recognises
    Plain,      // a private key without a passphrase
    Encrypted,  // a private key protected by a passphrase
};

// Looks at the file's contents: OpenSSH's own format ("BEGIN OPENSSH
// PRIVATE KEY", encrypted unless its cipher is "none") and the older PEM
// formats (RSA, EC, DSA, PKCS#8).
KeyFileKind inspect_key_file(const std::string& path);

// Exposed for tests: the same decision from the file's text.
KeyFileKind key_kind_from_text(const std::string& text);

// ~/.ssh.
std::string user_ssh_dir();

// The private keys directly inside `dir`, as full paths sorted by file
// name. Public keys, known_hosts, config and other files are left out. A
// missing folder gives an empty list.
std::vector<std::string> find_private_keys(const std::string& dir);

// "/home/pi/.ssh/id_ed25519" -> "id_ed25519".
std::string key_file_name(const std::string& path);

// Expands a leading "~" (or "~/") with `home`. Other paths are unchanged.
std::string expand_home(const std::string& path, const std::string& home);

} // namespace model
