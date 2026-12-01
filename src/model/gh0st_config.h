/*
 * SPDX-License-Identifier: MIT
 *
 * Reads the one setting NetShares needs from the device's shared config,
 * ~/.config/cardputerzero/config.json: Gh0st's "System sounds" switch,
 * `gh0st.sounds`. The file is shared by the OS and the stock apps; a nested
 * object counts as dotted keys, so {"gh0st": {"sounds": false}} and
 * {"gh0st.sounds": false} mean the same. NetShares never writes it.
 */

#pragma once

#include <string>

namespace model {

// ~/.config/cardputerzero/config.json (where Gh0st keeps it, whatever
// XDG_CONFIG_HOME says).
std::string device_config_path();

// Whether Gh0st's system sounds are on, from the config file's text. On unless
// the file says otherwise: missing, unreadable or broken counts as on, as
// Gh0st itself reads it. Accepts true/false, 1/0, "on"/"off" and their
// string forms.
bool gh0st_sounds_on(const std::string& json);

} // namespace model
