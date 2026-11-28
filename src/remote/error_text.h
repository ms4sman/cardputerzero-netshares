/*
 * SPDX-License-Identifier: MIT
 *
 * Turns SMB status codes and socket errors into short messages for the
 * 320x170 screen. No libsmb2 dependency, so it can be unit tested.
 */

#pragma once

#include <cstdint>
#include <string>

namespace remote {

// nt_status: the server's NT status (0 if none); rc: the -errno libsmb2
// returned; detail: libsmb2's own error text, used only as a last resort.
std::string describe_error(uint32_t nt_status, int rc, const std::string& detail, const std::string& host);

// Extracts the NT status from libsmb2's error text, e.g.
// "Session setup failed with (0xc000006d) STATUS_LOGON_FAILURE".
// (Debian's libsmb2 6.2 doesn't export smb2_get_nterror().) Returns 0 if none.
uint32_t nt_status_from_text(const std::string& detail);

} // namespace remote
