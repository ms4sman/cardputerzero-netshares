/*
 * SPDX-License-Identifier: MIT
 *
 * Certificates the user chose to trust for WebDAV servers whose certificate
 * isn't from a known authority (self-signed, as on many NASes), kept in
 * ~/.config/netshares/trusted_certs, one per server:
 *
 *   nas.local:5006 sha256//<base64 public key hash> <certificate SHA-256, hex>
 *
 * The public key hash is what libcurl pins (CURLOPT_PINNEDPUBLICKEY); the
 * certificate fingerprint is what the user was shown and agreed to. A
 * server whose certificate is from a known authority is never listed.
 *
 * Plain text functions, no TLS library: the backend reads and adds to the
 * file, the UI asks about and forgets entries.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace remote {

struct TrustedCert {
    std::string pin;          // "sha256//<base64>"
    std::string fingerprint;  // certificate SHA-256, 64 hex digits
};

// The name a line uses: "nas.local:5006", "[fe80::1]:443" (lower case).
std::string trusted_cert_name(const std::string& host, uint16_t port);

// The entry for this server; false if there is none (or no file).
bool find_trusted_cert(const std::string& path, const std::string& host, uint16_t port, TrustedCert& cert);

// Adds (or replaces) this server's entry; the file is created with mode 0600.
bool add_trusted_cert(const std::string& path, const std::string& host, uint16_t port, const TrustedCert& cert,
                      std::string& error);

// Removes this server's entry. A missing file or entry is not an error.
bool forget_trusted_cert(const std::string& path, const std::string& host, uint16_t port, std::string& error);

// Entries in the file (0 if there is none), and removing them all.
std::size_t count_trusted_certs(const std::string& path);
bool forget_all_trusted_certs(const std::string& path, std::string& error);

} // namespace remote
