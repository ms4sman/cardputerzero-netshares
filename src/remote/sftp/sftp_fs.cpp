/*
 * SPDX-License-Identifier: MIT
 *
 * SFTP backend on libssh 0.11 (LGPL-2.1, linked dynamically).
 *
 * Paths from the UI are relative to a root folder: ConnectParams::share, or
 * the user's home folder when that is empty. So a server opens like an SMB
 * share, and the rest of the app doesn't care which protocol it talks to.
 *
 * Phase 1 of docs/SFTP.md: connect with a password, list, stat and download
 * (with pipelined reads). Writing, renaming and deleting come in phase 2.
 */

#include "remote_fs.h"

#include <libssh/libssh.h>
#include <libssh/sftp.h>

#include <fcntl.h>

#include <algorithm>
#include <cstring>
#include <deque>
#include <mutex>
#include <vector>

namespace remote {
namespace {

constexpr long kConnectTimeoutSeconds = 10;
constexpr std::size_t kDefaultChunk = 32 * 1024;  // what every SFTP server accepts
constexpr std::size_t kMaxChunk = 256 * 1024;

const char* kNotYet = "Not supported over SFTP yet";

// ChaCha20 first: the CardputerZero's CPU has no AES instructions, and in
// measurements on the device ChaCha20 used under half the CPU time of
// AES-GCM at the same (Wi-Fi-limited) speed. See docs/SFTP.md, "Speed".
// AES-CTR stays last for older servers.
const char* kDefaultCiphers =
    "chacha20-poly1305@openssh.com,aes128-gcm@openssh.com,aes256-gcm@openssh.com,aes128-ctr,aes256-ctr";

void init_libssh_once() {
    static std::once_flag once;
    std::call_once(once, []() { ssh_init(); });
}

bool contains(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

// libssh's connection errors as the short messages the UI shows.
std::string connect_error_text(const std::string& detail) {
    if (contains(detail, "refused")) {
        return "The server refused the connection (is SSH on, and the port right?)";
    }
    if (contains(detail, "imeout") || contains(detail, "timed out")) {
        return "The server didn't answer";
    }
    if (contains(detail, "resolve") || contains(detail, "not known")) {
        return "Server name not found";
    }
    if (contains(detail, "unreachable")) {
        return "Server not reachable";
    }
    return "Can't connect: " + detail;
}

std::string sftp_status_text(int status) {
    switch (status) {
        case SSH_FX_NO_SUCH_FILE: return "Not found";
        case SSH_FX_PERMISSION_DENIED: return "Permission denied";
        case SSH_FX_FILE_ALREADY_EXISTS: return "Already exists";
        case SSH_FX_NO_CONNECTION:
        case SSH_FX_CONNECTION_LOST: return "Connection lost";
        case SSH_FX_OP_UNSUPPORTED: return "The server doesn't support this";
        default: return "The server reported an error (" + std::to_string(status) + ")";
    }
}

Entry entry_from(const char* name, const sftp_attributes_struct& attributes) {
    Entry entry;
    entry.name = name;
    entry.is_dir = attributes.type == SSH_FILEXFER_TYPE_DIRECTORY;
    entry.size = entry.is_dir ? 0 : attributes.size;
    entry.modified = attributes.mtime64 ? static_cast<int64_t>(attributes.mtime64)
                                        : static_cast<int64_t>(attributes.mtime);
    return entry;
}

// Reads a file in order, keeping up to `window` requests in flight so the
// network round trip isn't paid for every chunk. Reads at another offset
// (or after a short read) drop the queued requests and start again there.
class SftpReader : public RemoteReader {
public:
    SftpReader(sftp_session sftp, sftp_file file, std::size_t chunk, std::size_t window, uint64_t size)
        : sftp_(sftp), file_(file), chunk_(chunk), window_(std::max<std::size_t>(window, 1)), size_(size) {}

    ~SftpReader() override {
        drain();
        sftp_close(file_);
    }

    int64_t read(uint8_t* buffer, std::size_t size, uint64_t offset, std::string& error) override {
        if (!pending_.empty() && pending_.front().offset != offset) {
            drain();
        }
        if (pending_.empty()) {
            next_offset_ = offset;
            if (sftp_seek64(file_, offset) < 0) {
                error = sftp_status_text(sftp_get_error(sftp_));
                return -1;
            }
        }
        if (!fill(error)) {
            return -1;
        }
        if (pending_.empty()) {
            return 0;  // at or past the end
        }

        Request request = pending_.front();
        pending_.pop_front();
        // The caller's buffer is at least preferred_chunk(); read into a
        // scratch buffer if it was given less.
        uint8_t* target = buffer;
        if (size < request.length) {
            scratch_.resize(request.length);
            target = scratch_.data();
        }
        const ssize_t n = sftp_aio_wait_read(&request.aio, target, std::max(size, request.length));
        if (n < 0) {
            error = sftp_status_text(sftp_get_error(sftp_));
            drain();
            return -1;
        }
        const std::size_t got = std::min(static_cast<std::size_t>(n), size);
        if (target != buffer) {
            std::memcpy(buffer, target, got);
        }
        if (got < request.length) {
            // A short read: the requests behind it start at the wrong place.
            // The next call (at offset + got) re-requests from there.
            drain();
        }
        return static_cast<int64_t>(got);
    }

    std::size_t preferred_chunk() const override { return chunk_; }

private:
    struct Request {
        sftp_aio aio{nullptr};
        uint64_t offset{0};
        std::size_t length{0};
    };

    bool fill(std::string& error) {
        while (pending_.size() < window_ && next_offset_ < size_) {
            Request request;
            request.offset = next_offset_;
            const ssize_t length = sftp_aio_begin_read(file_, chunk_, &request.aio);
            if (length < 0) {
                error = sftp_status_text(sftp_get_error(sftp_));
                return false;
            }
            request.length = static_cast<std::size_t>(length);
            next_offset_ += request.length;
            pending_.push_back(request);
        }
        return true;
    }

    // Waits for and discards every request in flight (libssh keeps their
    // answers in memory until they're collected).
    void drain() {
        scratch_.resize(chunk_);
        for (auto& request : pending_) {
            sftp_aio_wait_read(&request.aio, scratch_.data(), scratch_.size());
            SFTP_AIO_FREE(request.aio);
        }
        pending_.clear();
    }

    sftp_session sftp_;
    sftp_file file_;
    std::size_t chunk_;
    std::size_t window_;
    uint64_t size_;
    uint64_t next_offset_{0};
    std::deque<Request> pending_;
    std::vector<uint8_t> scratch_;
};

class SftpFs : public RemoteFs {
public:
    explicit SftpFs(SftpOptions options) : options_(std::move(options)) { init_libssh_once(); }
    ~SftpFs() override { disconnect(); }

    bool list_shares(const ConnectParams&, std::vector<ShareInfo>&, std::string& error) override {
        error = "SFTP servers have no shares";
        return false;
    }

    bool connect(const ConnectParams& params, std::string& error) override {
        disconnect();

        session_ = ssh_new();
        if (!session_) {
            error = "Out of memory";
            return false;
        }
        unsigned int port = params.port;
        long timeout = kConnectTimeoutSeconds;
        bool no = false;
        ssh_options_set(session_, SSH_OPTIONS_HOST, params.host.c_str());
        ssh_options_set(session_, SSH_OPTIONS_PORT, &port);
        ssh_options_set(session_, SSH_OPTIONS_USER, params.username.c_str());
        ssh_options_set(session_, SSH_OPTIONS_TIMEOUT, &timeout);
        // Only what the server entry says: ignore ~/.ssh/config and /etc/ssh.
        ssh_options_set(session_, SSH_OPTIONS_PROCESS_CONFIG, &no);
        const std::string ciphers = options_.ciphers.empty() ? kDefaultCiphers : options_.ciphers;
        if (ssh_options_set(session_, SSH_OPTIONS_CIPHERS_C_S, ciphers.c_str()) < 0 ||
            ssh_options_set(session_, SSH_OPTIONS_CIPHERS_S_C, ciphers.c_str()) < 0) {
            error = "Unknown cipher: " + ciphers;
            disconnect();
            return false;
        }

        if (ssh_connect(session_) != SSH_OK) {
            error = connect_error_text(ssh_get_error(session_));
            disconnect();
            return false;
        }
        if (!check_host_key(params, error) || !authenticate(params, error) || !start_sftp(params, error)) {
            disconnect();
            return false;
        }
        params_ = params;
        return true;
    }

    void disconnect() override {
        if (sftp_) {
            sftp_free(sftp_);
            sftp_ = nullptr;
        }
        if (session_) {
            if (ssh_is_connected(session_)) {
                ssh_disconnect(session_);
            }
            ssh_free(session_);
            session_ = nullptr;
        }
        root_.clear();
        params_ = ConnectParams{};
    }

    bool connected() const override { return sftp_ != nullptr && ssh_is_connected(session_); }

    bool connected_to(const ConnectParams& params) const override { return connected() && params_ == params; }

    bool list_dir(const std::string& path, std::vector<Entry>& entries, std::string& error) override {
        entries.clear();
        if (!require_connection(error)) {
            return false;
        }
        const std::string dir_path = full_path(path);
        sftp_dir dir = sftp_opendir(sftp_, dir_path.c_str());
        if (!dir) {
            error = last_error();
            return false;
        }
        while (sftp_attributes attributes = sftp_readdir(sftp_, dir)) {
            const std::string name = attributes->name ? attributes->name : "";
            if (name.empty() || name == "." || name == "..") {
                sftp_attributes_free(attributes);
                continue;
            }
            if (attributes->type == SSH_FILEXFER_TYPE_SYMLINK) {
                // Follow it, so a link to a folder opens like a folder. A
                // broken link stays a (zero-size) file.
                const std::string target = join(dir_path, name);
                if (sftp_attributes followed = sftp_stat(sftp_, target.c_str())) {
                    entries.push_back(entry_from(name.c_str(), *followed));
                    sftp_attributes_free(followed);
                    sftp_attributes_free(attributes);
                    continue;
                }
            }
            entries.push_back(entry_from(name.c_str(), *attributes));
            sftp_attributes_free(attributes);
        }
        const bool complete = sftp_dir_eof(dir) == 1;
        if (!complete) {
            error = last_error();
        }
        sftp_closedir(dir);
        return complete;
    }

    std::unique_ptr<RemoteReader> open_read(const std::string& path, std::string& error) override {
        if (!require_connection(error)) {
            return nullptr;
        }
        const std::string file_path = full_path(path);
        sftp_file file = sftp_open(sftp_, file_path.c_str(), O_RDONLY, 0);
        if (!file) {
            error = last_error();
            return nullptr;
        }
        uint64_t size = 0;
        if (sftp_attributes attributes = sftp_fstat(file)) {
            size = attributes->size;
            sftp_attributes_free(attributes);
        } else {
            error = last_error();
            sftp_close(file);
            return nullptr;
        }
        return std::make_unique<SftpReader>(sftp_, file, chunk_, options_.read_ahead, size);
    }

    std::unique_ptr<RemoteWriter> open_write(const std::string&, std::string& error) override {
        error = kNotYet;
        return nullptr;
    }

    bool stat(const std::string& path, Entry& entry, bool& exists, std::string& error) override {
        exists = false;
        if (!require_connection(error)) {
            return false;
        }
        const std::string target = full_path(path);
        sftp_attributes attributes = sftp_stat(sftp_, target.c_str());
        if (!attributes) {
            if (sftp_get_error(sftp_) == SSH_FX_NO_SUCH_FILE) {
                return true;
            }
            error = last_error();
            return false;
        }
        const auto slash = path.rfind('/');
        entry = entry_from(slash == std::string::npos ? path.c_str() : path.c_str() + slash + 1, *attributes);
        sftp_attributes_free(attributes);
        exists = true;
        return true;
    }

    bool make_dir(const std::string&, std::string& error) override {
        error = kNotYet;
        return false;
    }
    bool rename(const std::string&, const std::string&, std::string& error) override {
        error = kNotYet;
        return false;
    }
    bool remove_file(const std::string&, std::string& error) override {
        error = kNotYet;
        return false;
    }
    bool remove_dir(const std::string&, std::string& error) override {
        error = kNotYet;
        return false;
    }
    uint64_t free_space(const std::string&) override { return 0; }

private:
    bool check_host_key(const ConnectParams& params, std::string& error) {
        ssh_key key = nullptr;
        if (ssh_get_server_publickey(session_, &key) != SSH_OK) {
            error = "The server sent no host key";
            return false;
        }
        unsigned char* hash = nullptr;
        size_t hash_length = 0;
        const int rc = ssh_get_publickey_hash(key, SSH_PUBLICKEY_HASH_SHA256, &hash, &hash_length);
        ssh_key_free(key);
        if (rc != SSH_OK) {
            error = "Can't read the server's host key";
            return false;
        }
        char* fingerprint = ssh_get_fingerprint_hash(SSH_PUBLICKEY_HASH_SHA256, hash, hash_length);
        ssh_clean_pubkey_hash(&hash);
        const std::string actual = fingerprint ? fingerprint : "";
        ssh_string_free_char(fingerprint);

        // Phase 3 replaces this with known_hosts and the trust dialog.
        if (params.host_key.empty()) {
            error = "Unknown host key " + actual;
            return false;
        }
        if (params.host_key != actual) {
            error = "The server's host key has changed (now " + actual + ")";
            return false;
        }
        return true;
    }

    bool authenticate(const ConnectParams& params, std::string& error) {
        // Ask which methods the server offers (this also logs in, rarely, if
        // the server needs no authentication at all).
        int rc = ssh_userauth_none(session_, nullptr);
        if (rc == SSH_AUTH_SUCCESS) {
            return true;
        }
        const int methods = ssh_userauth_list(session_, nullptr);
        if (methods & SSH_AUTH_METHOD_PASSWORD) {
            rc = ssh_userauth_password(session_, nullptr, params.password.c_str());
            if (rc == SSH_AUTH_SUCCESS) {
                return true;
            }
        }
        // Many servers take passwords only through keyboard-interactive (PAM).
        if (rc != SSH_AUTH_ERROR && (methods & SSH_AUTH_METHOD_INTERACTIVE)) {
            rc = keyboard_interactive(params.password);
            if (rc == SSH_AUTH_SUCCESS) {
                return true;
            }
        }
        if (rc == SSH_AUTH_ERROR) {
            error = connect_error_text(ssh_get_error(session_));
        } else if (!(methods & (SSH_AUTH_METHOD_PASSWORD | SSH_AUTH_METHOD_INTERACTIVE))) {
            error = "The server doesn't accept passwords (it needs a key)";
        } else {
            error = "Wrong user name or password";
        }
        return false;
    }

    // Answers password prompts (the ones that don't echo) with the password.
    // Gives up on anything else, such as a one-time code.
    int keyboard_interactive(const std::string& password) {
        int rc = ssh_userauth_kbdint(session_, nullptr, nullptr);
        for (int rounds = 0; rc == SSH_AUTH_INFO && rounds < 4; ++rounds) {
            const int prompts = ssh_userauth_kbdint_getnprompts(session_);
            for (int i = 0; i < prompts; ++i) {
                char echo = 0;
                ssh_userauth_kbdint_getprompt(session_, static_cast<unsigned int>(i), &echo);
                if (echo) {
                    return SSH_AUTH_DENIED;
                }
                if (ssh_userauth_kbdint_setanswer(session_, static_cast<unsigned int>(i), password.c_str()) < 0) {
                    return SSH_AUTH_ERROR;
                }
            }
            rc = ssh_userauth_kbdint(session_, nullptr, nullptr);
        }
        return rc;
    }

    bool start_sftp(const ConnectParams& params, std::string& error) {
        sftp_ = sftp_new(session_);
        if (!sftp_ || sftp_init(sftp_) != SSH_OK) {
            error = "The server has no SFTP service";
            return false;
        }

        const std::string start = params.share.empty() ? "." : params.share;
        char* canonical = sftp_canonicalize_path(sftp_, start.c_str());
        if (!canonical) {
            error = params.share.empty() ? "Can't find your home folder" : "Folder not found: " + params.share;
            return false;
        }
        root_ = canonical;
        ssh_string_free_char(canonical);

        chunk_ = kDefaultChunk;
        if (sftp_limits_t limits = sftp_limits(sftp_)) {
            if (limits->max_read_length > 0) {
                chunk_ = static_cast<std::size_t>(std::min<uint64_t>(limits->max_read_length, kMaxChunk));
            }
            sftp_limits_free(limits);
        }
        return true;
    }

    bool require_connection(std::string& error) const {
        if (!connected()) {
            error = "Not connected";
            return false;
        }
        return true;
    }

    std::string last_error() const { return sftp_status_text(sftp_get_error(sftp_)); }

    static std::string join(const std::string& dir, const std::string& name) {
        return dir == "/" ? "/" + name : dir + "/" + name;
    }

    std::string full_path(const std::string& relative) const {
        return relative.empty() ? root_ : join(root_, relative);
    }

    SftpOptions options_;
    ssh_session session_{nullptr};
    sftp_session sftp_{nullptr};
    std::string root_;
    std::size_t chunk_{kDefaultChunk};
    ConnectParams params_;
};

} // namespace

std::unique_ptr<RemoteFs> make_sftp_fs(const SftpOptions& options) {
    return std::make_unique<SftpFs>(options);
}

} // namespace remote
