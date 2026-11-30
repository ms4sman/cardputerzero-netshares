/*
 * SPDX-License-Identifier: MIT
 */

#include "dav_cert.h"

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/sha.h>
#include <openssl/x509.h>

#include <memory>
#include <vector>

namespace remote {
namespace {

std::string hex(const unsigned char* data, std::size_t size) {
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    for (std::size_t i = 0; i < size; ++i) {
        out += digits[data[i] >> 4];
        out += digits[data[i] & 15];
    }
    return out;
}

} // namespace

bool cert_identity(const std::string& pem, TrustedCert& identity) {
    std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size())),
                                                  BIO_free);
    if (!bio) {
        return false;
    }
    std::unique_ptr<X509, decltype(&X509_free)> cert(PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr),
                                                     X509_free);
    if (!cert) {
        return false;
    }
    unsigned char digest[SHA256_DIGEST_LENGTH];

    // The certificate's fingerprint: SHA-256 of its DER encoding.
    const int cert_size = i2d_X509(cert.get(), nullptr);
    if (cert_size <= 0) {
        return false;
    }
    std::vector<unsigned char> der(static_cast<std::size_t>(cert_size));
    unsigned char* out = der.data();
    i2d_X509(cert.get(), &out);
    SHA256(der.data(), der.size(), digest);
    identity.fingerprint = hex(digest, sizeof(digest));

    // The pin: SHA-256 of the SubjectPublicKeyInfo, in base64.
    const int key_size = i2d_X509_PUBKEY(X509_get_X509_PUBKEY(cert.get()), nullptr);
    if (key_size <= 0) {
        return false;
    }
    std::vector<unsigned char> key(static_cast<std::size_t>(key_size));
    out = key.data();
    i2d_X509_PUBKEY(X509_get_X509_PUBKEY(cert.get()), &out);
    SHA256(key.data(), key.size(), digest);
    unsigned char base64[64] = {};
    EVP_EncodeBlock(base64, digest, sizeof(digest));
    identity.pin = std::string("sha256//") + reinterpret_cast<const char*>(base64);
    return true;
}

} // namespace remote
