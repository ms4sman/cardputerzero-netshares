/*
 * SPDX-License-Identifier: MIT
 *
 * The app's config folder, and saving files in it safely.
 */

#pragma once

#include <string>

namespace model {

// $XDG_CONFIG_HOME/netshares, else ~/.config/netshares.
std::string config_dir();

// Replaces `path` atomically (write a temp file, then rename), so a crash
// mid-save leaves the previous file intact. The file is readable by the user
// only (0600) and its folder is created as 0700.
bool write_private_file(const std::string& path, const std::string& contents, std::string& error);

} // namespace model
