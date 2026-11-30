/*
 * SPDX-License-Identifier: MIT
 *
 * Protocol-independent access to a remote file server. The UI only talks to
 * this interface; SMB (libsmb2), SFTP (libssh) and WebDAV (libcurl) are its
 * backends.
 *
 * Every call blocks on the network, so only call these from the worker
 * thread (see worker.h), never from the LVGL thread.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace remote {

enum class Protocol {
    Smb,
    Sftp,
    WebDav,
};

struct ConnectParams {
    Protocol protocol = Protocol::Smb;
    std::string host;       // name or IP
    uint16_t port = 445;
    // SMB: the share; empty means server only (e.g. to list shares).
    // SFTP: the folder browsing starts in; empty means the user's home.
    // WebDAV: the server's WebDAV path ("remote.php/dav/files/me"); empty = "/".
    std::string share;
    std::string username;
    std::string password;
    std::string domain;     // SMB only
    // SFTP: a private key file to log in with; `password` is then its
    // passphrase (empty if none). Empty: log in with the password.
    std::string key_file;
    bool guest = false;     // SMB only
    bool tls = true;        // WebDAV only: HTTPS (false: plain HTTP)
    // SFTP: a host key the user has just chosen to trust, as "SHA256:<base64>".
    // If the server's key is unknown and matches it, it's saved as trusted
    // and the connection goes ahead. It never overrides a changed key. Not
    // part of the connection's identity (operator== ignores it).
    std::string host_key;

    bool operator==(const ConnectParams& other) const {
        return protocol == other.protocol && host == other.host && port == other.port && share == other.share &&
               username == other.username && password == other.password && domain == other.domain &&
               key_file == other.key_file && guest == other.guest && tls == other.tls;
    }
    bool operator!=(const ConnectParams& other) const { return !(*this == other); }
};

// Why the last SFTP connect() stopped at the server's key, so the UI can ask
// the user (Unknown) or warn them (Changed) instead of just showing an error.
struct HostKeyProblem {
    enum class Kind {
        None,
        Unknown,  // never seen: ask whether to trust it
        Changed,  // differs from the saved key: refuse, warn
    };
    Kind kind = Kind::None;
    std::string fingerprint;  // the server's key now: "SHA256:<base64>"
    std::string key_type;     // e.g. "ssh-ed25519"
};

struct ShareInfo {
    std::string name;
    std::string comment;
};

struct Entry {
    std::string name;
    bool is_dir = false;
    uint64_t size = 0;
    int64_t modified = 0;  // seconds since the Unix epoch
};

// A file opened for reading. Closed when destroyed.
class RemoteReader {
public:
    virtual ~RemoteReader() = default;
    // Reads up to `size` bytes at `offset`. Returns the number read (0 at
    // the end of the file), or -1 with `error` set.
    virtual int64_t read(uint8_t* buffer, std::size_t size, uint64_t offset, std::string& error) = 0;
    // Largest read the server accepts in one request; buffers this size are efficient.
    virtual std::size_t preferred_chunk() const = 0;
};

// A file opened for writing (created or truncated). Destroying it without
// finish() abandons the file as it is.
class RemoteWriter {
public:
    virtual ~RemoteWriter() = default;
    // Writes all of `size` bytes at `offset`. Returns false with `error` set.
    virtual bool write(const uint8_t* data, std::size_t size, uint64_t offset, std::string& error) = 0;
    // Closes the file, reporting any error the server returns on close.
    virtual bool finish(std::string& error) = 0;
    virtual std::size_t preferred_chunk() const = 0;
};

class RemoteFs {
public:
    virtual ~RemoteFs() = default;

    // The protocol of the current connection (name rules differ).
    virtual Protocol protocol() const = 0;

    // Lists the disk shares a user can see on a server. Opens and closes its
    // own connection; doesn't affect connect()/disconnect().
    virtual bool list_shares(const ConnectParams& params, std::vector<ShareInfo>& shares, std::string& error) = 0;

    // Connects to params.share. Replaces any existing connection.
    virtual bool connect(const ConnectParams& params, std::string& error) = 0;
    // After a failed connect(): whether it stopped at the server's host key.
    virtual HostKeyProblem host_key_problem() const { return {}; }
    virtual void disconnect() = 0;
    virtual bool connected() const = 0;
    // True if connected with exactly these parameters (same server, share
    // and login), so the connection can be reused.
    virtual bool connected_to(const ConnectParams& params) const = 0;

    // Paths are relative to the share root, '/'-separated, "" for the root.
    virtual bool list_dir(const std::string& path, std::vector<Entry>& entries, std::string& error) = 0;

    // Opens a file on the connected share for reading; nullptr on failure.
    // The reader must be destroyed before disconnect().
    virtual std::unique_ptr<RemoteReader> open_read(const std::string& path, std::string& error) = 0;

    // Creates or truncates a file for writing.
    virtual std::unique_ptr<RemoteWriter> open_write(const std::string& path, std::string& error) = 0;

    // Like open_write(), when the file's size is known up front. WebDAV
    // sends it as Content-Length (some servers refuse uploads without one);
    // the other backends don't need it. Writing a different amount fails.
    virtual std::unique_ptr<RemoteWriter> open_write_sized(const std::string& path, uint64_t size,
                                                           std::string& error) {
        (void)size;
        return open_write(path, error);
    }

    // Fills `entry` and sets `exists`; false only for real errors (a missing
    // path is exists = false, not an error).
    virtual bool stat(const std::string& path, Entry& entry, bool& exists, std::string& error) = 0;

    // Creates a folder. An existing folder is not an error.
    virtual bool make_dir(const std::string& path, std::string& error) = 0;

    // Renames within the share. Fails if `to` exists.
    virtual bool rename(const std::string& from, const std::string& to, std::string& error) = 0;

    virtual bool remove_file(const std::string& path, std::string& error) = 0;
    virtual bool remove_dir(const std::string& path, std::string& error) = 0;  // must be empty

    // Free bytes on the share; 0 if the server doesn't say.
    virtual uint64_t free_space(const std::string& path) = 0;
};

std::unique_ptr<RemoteFs> make_smb_fs();

struct SftpOptions {
    // OpenSSH cipher list in order of preference; empty for the built-in order.
    std::string ciphers;
    // Requests kept in flight while reading or writing. 1 = one at a time.
    std::size_t read_ahead = 16;
    // Trusted host keys, OpenSSH format. `known_hosts` is NetShares' own
    // file: checked, and newly trusted keys are added to it. `user_known_hosts`
    // (the user's ~/.ssh/known_hosts) is only read. Empty: not used.
    std::string known_hosts;
    std::string user_known_hosts;
};

std::unique_ptr<RemoteFs> make_sftp_fs(const SftpOptions& options = {});

struct WebDavOptions {
    // OpenSSL cipher preferences, for speed tests; empty for the built-in
    // order (ChaCha20 first: the CardputerZero has no AES instructions).
    std::string tls13_ciphers;  // e.g. "TLS_AES_128_GCM_SHA256"
    std::string tls12_ciphers;  // e.g. "ECDHE-RSA-AES128-GCM-SHA256"
    // Certificates the user trusted (see trusted_certs.h): read, and added
    // to when the user trusts another. Empty: not used.
    std::string trusted_certs;
};

std::unique_ptr<RemoteFs> make_webdav_fs(const WebDavOptions& options = {});

// What the app uses: one RemoteFs that connects with the backend named by
// ConnectParams::protocol and sends every later call to it.
std::unique_ptr<RemoteFs> make_remote_fs(const SftpOptions& sftp_options = {}, const WebDavOptions& webdav_options = {});
std::unique_ptr<RemoteFs> make_routing_fs(std::unique_ptr<RemoteFs> smb, std::unique_ptr<RemoteFs> sftp,
                                          std::unique_ptr<RemoteFs> webdav = nullptr);

} // namespace remote
