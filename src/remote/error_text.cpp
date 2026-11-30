/*
 * SPDX-License-Identifier: MIT
 */

#include "error_text.h"

#include <cerrno>

namespace remote {
namespace {

// NT status codes (MS-ERREF 2.3.1) the app can explain.
constexpr uint32_t kStatusAccessDenied        = 0xC0000022;
constexpr uint32_t kStatusObjectNameNotFound  = 0xC0000034;
constexpr uint32_t kStatusObjectNameCollision = 0xC0000035;
constexpr uint32_t kStatusObjectPathNotFound  = 0xC000003A;
constexpr uint32_t kStatusSharingViolation    = 0xC0000043;
constexpr uint32_t kStatusLogonFailure        = 0xC000006D;
constexpr uint32_t kStatusAccountRestriction  = 0xC000006E;
constexpr uint32_t kStatusPasswordExpired     = 0xC0000071;
constexpr uint32_t kStatusAccountDisabled     = 0xC0000072;
constexpr uint32_t kStatusDiskFull            = 0xC000007F;
constexpr uint32_t kStatusBadNetworkName      = 0xC00000CC;
constexpr uint32_t kStatusNotSupported        = 0xC00000BB;
constexpr uint32_t kStatusDirectoryNotEmpty   = 0xC0000101;
constexpr uint32_t kStatusAccountLockedOut    = 0xC0000234;
constexpr uint32_t kStatusPasswordMustChange  = 0xC0000224;

bool contains(const std::string& text, const char* needle) {
    return text.find(needle) != std::string::npos;
}

} // namespace

uint32_t nt_status_from_text(const std::string& detail) {
    // Prefer the hex code: "(0xc000006d)".
    for (std::size_t pos = detail.find("0x"); pos != std::string::npos; pos = detail.find("0x", pos + 2)) {
        uint32_t value = 0;
        std::size_t digits = 0;
        for (std::size_t i = pos + 2; i < detail.size() && digits < 8; ++i, ++digits) {
            const char c = detail[i];
            int nibble = -1;
            if (c >= '0' && c <= '9') nibble = c - '0';
            else if (c >= 'a' && c <= 'f') nibble = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') nibble = c - 'A' + 10;
            if (nibble < 0) break;
            value = (value << 4) | static_cast<uint32_t>(nibble);
        }
        // NT error codes have the severity bits 11 (0xC...).
        if (digits == 8 && (value & 0xC0000000) == 0xC0000000) {
            return value;
        }
    }

    // Otherwise the status name.
    static const struct {
        const char* name;
        uint32_t code;
    } kNames[] = {
        {"STATUS_LOGON_FAILURE", kStatusLogonFailure},
        {"STATUS_ACCESS_DENIED", kStatusAccessDenied},
        {"STATUS_BAD_NETWORK_NAME", kStatusBadNetworkName},
        {"STATUS_OBJECT_NAME_NOT_FOUND", kStatusObjectNameNotFound},
        {"STATUS_OBJECT_PATH_NOT_FOUND", kStatusObjectPathNotFound},
        {"STATUS_OBJECT_NAME_COLLISION", kStatusObjectNameCollision},
        {"STATUS_SHARING_VIOLATION", kStatusSharingViolation},
        {"STATUS_DISK_FULL", kStatusDiskFull},
        {"STATUS_DIRECTORY_NOT_EMPTY", kStatusDirectoryNotEmpty},
        {"STATUS_ACCOUNT_DISABLED", kStatusAccountDisabled},
        {"STATUS_ACCOUNT_LOCKED_OUT", kStatusAccountLockedOut},
        {"STATUS_PASSWORD_EXPIRED", kStatusPasswordExpired},
        {"STATUS_NOT_SUPPORTED", kStatusNotSupported},
    };
    for (const auto& entry : kNames) {
        if (contains(detail, entry.name)) {
            return entry.code;
        }
    }
    return 0;
}

std::string describe_error(uint32_t nt_status, int rc, const std::string& detail, const std::string& host) {
    switch (nt_status) {
        case kStatusLogonFailure:
            return "Wrong username or password";
        case kStatusAccessDenied:
            return "Access denied";
        case kStatusBadNetworkName:
            return "Share not found on " + host;
        case kStatusObjectNameNotFound:
        case kStatusObjectPathNotFound:
            return "Not found (it may have been moved or deleted)";
        case kStatusObjectNameCollision:
            return "Something with that name already exists";
        case kStatusSharingViolation:
            return "File is in use on the server";
        case kStatusDiskFull:
            return "The server's disk is full";
        case kStatusDirectoryNotEmpty:
            return "Folder isn't empty";
        case kStatusAccountDisabled:
        case kStatusAccountRestriction:
            return "This account isn't allowed to log in";
        case kStatusAccountLockedOut:
            return "This account is locked out";
        case kStatusPasswordExpired:
        case kStatusPasswordMustChange:
            return "Password expired: change it on the server";
        case kStatusNotSupported:
            return "The server doesn't support this";
        default:
            break;
    }

    // libsmb2 reports socket errors as text with a generic code, e.g.
    // "Socket connect failed with 111" and rc = -1.
    // The text can nest ("... failed with : Socket connect failed with 111"),
    // so look at every occurrence.
    int err = -rc;
    for (auto pos = detail.find("failed with "); pos != std::string::npos; pos = detail.find("failed with ", pos + 1)) {
        int value = 0;
        bool any = false;
        for (std::size_t i = pos + 12; i < detail.size() && detail[i] >= '0' && detail[i] <= '9'; ++i) {
            value = value * 10 + (detail[i] - '0');
            any = true;
        }
        if (any && value > 0 && value < 4096) {
            err = value;
        }
    }

    switch (err) {
        case ECONNREFUSED:
            return host + " refused the connection. Is SMB turned on?";
        case ETIMEDOUT:
            return host + " didn't respond in time";
        case EHOSTUNREACH:
        case ENETUNREACH:
            return "Can't reach " + host + ". Check Wi-Fi and the address";
        case ECONNRESET:
        case EPIPE:
            return "The connection to " + host + " was lost";
        default:
            // Note: libsmb2 also returns -ENOMEM for failures that have
            // nothing to do with memory (e.g. authentication setup), so
            // other codes fall through to its own text.
            break;
    }

    // libsmb2 reports name lookup failures as text only.
    if (contains(detail, "getaddrinfo") || contains(detail, "Invalid address") ||
        contains(detail, "resolve")) {
        return "Couldn't find " + host + ". Try its IP address";
    }

    if (detail.empty()) {
        return "Couldn't connect to " + host;
    }
    return detail;
}

std::string describe_ssh_error(const std::string& detail, const std::string& host) {
    if (contains(detail, "refused")) {
        return host + " refused the connection. Is SSH turned on?";
    }
    if (contains(detail, "imeout") || contains(detail, "timed out")) {
        return host + " didn't respond in time";
    }
    if (contains(detail, "resolve") || contains(detail, "not known") || contains(detail, "getaddrinfo")) {
        return "Couldn't find " + host + ". Try its IP address";
    }
    if (contains(detail, "unreachable") || contains(detail, "No route")) {
        return "Can't reach " + host + ". Check Wi-Fi and the address";
    }
    if (contains(detail, "reset") || contains(detail, "disconnected") || contains(detail, "Broken pipe") ||
        contains(detail, "closed")) {
        return "The connection to " + host + " was lost";
    }
    if (contains(detail, "no match") || contains(detail, "kex error") || contains(detail, "algorithm")) {
        return host + " and NetShares have no encryption method in common";
    }
    if (detail.empty()) {
        return "Couldn't connect to " + host;
    }
    return detail;
}

std::string describe_sftp_status(int status, bool connected, const std::string& host) {
    if (!connected) {
        return "The connection to " + host + " was lost";
    }
    // SSH_FX_* codes from the SFTP version 3 draft (what OpenSSH speaks).
    switch (status) {
        case 2:  // SSH_FX_NO_SUCH_FILE
        case 10:  // SSH_FX_NO_SUCH_PATH
            return "Not found (it may have been moved or deleted)";
        case 3:  // SSH_FX_PERMISSION_DENIED
            return "Access denied";
        case 6:  // SSH_FX_NO_CONNECTION
        case 7:  // SSH_FX_CONNECTION_LOST
            return "The connection to " + host + " was lost";
        case 8:  // SSH_FX_OP_UNSUPPORTED
            return "The server doesn't support this";
        case 11:  // SSH_FX_FILE_ALREADY_EXISTS
            return "Something with that name already exists";
        case 12:  // SSH_FX_WRITE_PROTECT
            return "The server's disk is read-only";
        case 4:  // SSH_FX_FAILURE: the server gives no reason (e.g. a full disk,
                 // a folder that isn't empty, renaming onto an existing name)
        default:
            return "The server refused (no reason given)";
    }
}


std::string describe_http_status(long status, const std::string& host) {
    switch (status) {
        case 401:
            return "Wrong username or password";
        case 403:
            return "Access denied";
        case 404:
        case 410:
            return "Not found (it may have been moved or deleted)";
        case 405:
            return "The server doesn't allow that here";
        case 409:
            return "The folder it goes in doesn't exist";
        case 412:
            return "Something with that name already exists";
        case 413:
            return "Too big for this server (or a proxy in front of it)";
        case 423:
            return "It's locked (open in another app?)";
        case 500:
            return host + " had an internal error";
        case 502:
        case 503:
        case 504:
            return host + " isn't available right now";
        case 507:
            return "Not enough space on the server";
        default:
            break;
    }
    if (status >= 300 && status < 400) {
        return host + " redirected elsewhere: check the path";
    }
    return "The server answered " + std::to_string(status);
}

std::string describe_curl_error(int code, const std::string& detail, const std::string& host) {
    // CURLcode values (stable in libcurl's ABI).
    switch (code) {
        case 6:  // COULDNT_RESOLVE_HOST
            return "Couldn't find " + host + ". Try its IP address";
        case 7:  // COULDNT_CONNECT
            return contains(detail, "refused") ? host + " refused the connection. Check the port"
                                               : "Can't reach " + host + ". Check Wi-Fi and the address";
        case 28:  // OPERATION_TIMEDOUT
            return host + " didn't respond in time";
        case 35:  // SSL_CONNECT_ERROR
            return "Couldn't start a secure connection to " + host + " (does it speak HTTPS?)";
        case 60:  // PEER_FAILED_VERIFICATION
            return host + "'s certificate isn't trusted";
        case 52:  // GOT_NOTHING
        case 55:  // SEND_ERROR
        case 56:  // RECV_ERROR
            return "The connection to " + host + " was lost";
        default:
            break;
    }
    return detail.empty() ? "Couldn't connect to " + host : detail;
}

} // namespace remote
