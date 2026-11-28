/*
 * SPDX-License-Identifier: MIT
 *
 * App settings, saved in ~/.config/netshares/settings.conf.
 *
 * Format: "key=value" lines; '#' starts a comment. Unknown keys are ignored
 * so newer files still load in older versions.
 *
 *   download_dir=/home/pi/Music
 */

#pragma once

#include <string>

namespace model {

struct Settings {
    std::string download_dir;  // absolute; empty = the default folder
};

// <config_dir()>/settings.conf.
std::string default_settings_path();

// ~/Downloads/NetShares (where other CardputerZero apps save downloads too).
std::string default_download_dir();

// The folder downloads go to: the setting, or the default.
std::string download_dir(const Settings& settings);

// Turns what the user typed ("~/Music", "/media/usb/") into an absolute,
// normalized path in `resolved`. Returns an empty string if it can be used
// as a download folder (it exists and is writable, or can be created), or a
// short message saying why not. `home` expands a leading "~".
std::string resolve_download_dir(const std::string& input, const std::string& home, std::string& resolved);

// "/home/pi/Downloads" -> "~/Downloads" for showing to the user.
std::string display_path(const std::string& path, const std::string& home);

// $HOME, or "/" if it isn't set.
std::string home_dir();

// A missing file is not an error: it loads as the defaults.
bool load_settings(const std::string& path, Settings& settings, std::string& error);
bool save_settings(const std::string& path, const Settings& settings, std::string& error);

// Exposed for tests.
std::string serialize_settings(const Settings& settings);
Settings parse_settings(const std::string& text);

} // namespace model
