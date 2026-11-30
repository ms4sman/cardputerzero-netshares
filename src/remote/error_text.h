/*
 * SPDX-License-Identifier: MIT
 *
 * Turns SMB and SFTP status codes and socket errors into short messages for the
 * 320x170 screen. No libsmb2 or libssh dependency, so it can be unit tested.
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

// SFTP: a connection-level error from libssh's text (ssh_get_error), e.g.
// "Failed to connect: Connection refused".
std::string describe_ssh_error(const std::string& detail, const std::string& host);

// SFTP: a file operation's status code (SSH_FX_*, SFTP version 3).
// `connected` false means the connection itself is gone.
std::string describe_sftp_status(int status, bool connected, const std::string& host);

// WebDAV: an HTTP status the server answered with (4xx, 5xx, an unexpected 3xx).
std::string describe_http_status(long status, const std::string& host);

// WebDAV: a libcurl error (its CURLcode as an int, and curl's own text).
std::string describe_curl_error(int code, const std::string& detail, const std::string& host);

} // namespace remote
