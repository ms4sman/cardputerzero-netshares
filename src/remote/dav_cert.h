/*
 * SPDX-License-Identifier: MIT
 *
 * A server certificate's identity, from its PEM text (what libcurl's
 * CURLINFO_CERTINFO reports): the SHA-256 fingerprint shown to the user
 * (64 hex digits, as browsers show it) and the public key pin libcurl
 * checks (CURLOPT_PINNEDPUBLICKEY, "sha256//<base64>"). Uses OpenSSL's
 * libcrypto, which libcurl already depends on.
 */

#pragma once

#include "trusted_certs.h"

#include <string>

namespace remote {

// False if `pem` isn't a certificate.
bool cert_identity(const std::string& pem, TrustedCert& identity);

} // namespace remote
