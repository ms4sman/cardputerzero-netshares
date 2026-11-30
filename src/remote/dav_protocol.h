/*
 * SPDX-License-Identifier: MIT
 *
 * The WebDAV protocol pieces that don't touch the network, so they can be
 * unit tested: the PROPFIND request body, parsing the server's multistatus
 * answer (expat), URL paths and HTTP dates. The backend (webdav/dav_fs.cpp)
 * sends the requests with libcurl.
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace remote {

// One <response> of a PROPFIND answer.
struct DavResource {
    std::string path;       // decoded URL path, e.g. "/remote.php/dav/files/me/My file.txt"
    bool is_dir = false;
    uint64_t size = 0;
    int64_t modified = 0;   // seconds since the Unix epoch; 0 if unknown
    // RFC 4331 quota-available-bytes; negative or absent = unknown
    // (Nextcloud sends -3 for "unlimited").
    int64_t quota_available = -1;
};

// The PROPFIND body asking for what the listing needs.
std::string propfind_body();

// Parses a 207 Multi-Status answer. Only properties under a 200 propstat
// count. Returns false with `error` set if it isn't valid XML or not a
// multistatus document.
bool parse_multistatus(const std::string& xml, std::vector<DavResource>& resources, std::string& error);

// "My file.txt" -> "My%20file.txt". Keeps '/' and the RFC 3986 unreserved
// characters; everything else (including non-ASCII bytes) is %XX.
std::string encode_path(const std::string& path);

// "%20" -> " ". Malformed escapes are kept as they are.
std::string decode_path(const std::string& path);

// A <href> as a decoded path: drops "https://host" if present, decodes,
// collapses repeated slashes and drops a trailing slash ("/" stays).
std::string href_path(const std::string& href);

// The folder path a server entry starts at: "remote.php/dav/files/me/" ->
// "/remote.php/dav/files/me" ("" or "/" -> "/").
std::string normalize_root(const std::string& path);

// "Mon, 30 Nov 2026 16:10:10 GMT" (RFC 1123, what WebDAV servers send) ->
// seconds since the epoch; 0 if it can't be read.
int64_t parse_http_date(const std::string& text);

// Splits what a user may paste into the Host field, such as
// "https://cloud.example.com/remote.php/dav/files/me/", into its parts.
// Returns false if it isn't an http(s) URL; then nothing is set.
bool split_dav_url(const std::string& url, bool& tls, std::string& host_port, std::string& path);

} // namespace remote
