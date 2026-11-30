/*
 * SPDX-License-Identifier: MIT
 *
 * SFTP backend on libssh 0.11 (LGPL-2.1, linked dynamically).
 *
 * Paths from the UI are relative to a root folder: ConnectParams::share, or
 * the user's home folder when that is empty. So a server opens like an SMB
 * share, and the rest of the app doesn't care which protocol it talks to.
 *
 * Reads and writes keep several requests in flight (libssh's sftp_aio API):
 * waiting for each request's answer before sending the next costs a network
 * round trip per chunk. See docs/SFTP.md, "Speed".
 *
 * Host keys are checked like OpenSSH does, against NetShares' known_hosts
 * and the user's ~/.ssh/known_hosts (SftpOptions). An unknown key stops the
 * connection with host_key_problem() set, so the UI can ask; once the user
 * trusts it, the next connect() passes it as ConnectParams::host_key and it
 * is saved. A changed key is always refused.
 *
 * Logins use the password (also through keyboard-interactive, as PAM asks),
 * or a private key file (ConnectParams::key_file), with the password as
 * its passphrase.
 */

#include "error_text.h"
#include "remote_fs.h"

#include <libssh/libssh.h>
#include <libssh/sftp.h>

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <type_traits>
#include <vector>

namespace remote {
namespace {

constexpr long kConnectTimeoutSeconds = 10;
constexpr std::size_t kDefaultChunk = 32 * 1024;  // what every SFTP server accepts
constexpr std::size_t kMaxChunk = 256 * 1024;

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

struct KeyDeleter {
    void operator()(ssh_key key) const { ssh_key_free(key); }
};
using KeyPtr = std::unique_ptr<std::remove_pointer_t<ssh_key>, KeyDeleter>;

// Loads the private key named by params.key_file, decrypting it with
// params.password (its passphrase) if it has one. The passphrase is never
// part of an error message.
bool load_key(const ConnectParams& params, KeyPtr& key, std::string& error) {
    const std::string& path = params.key_file;
    const auto slash = path.find_last_of('/');
    const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    if (::access(path.c_str(), F_OK) != 0) {
        error = "Key file not found: " + name;
        return false;
    }
    if (::access(path.c_str(), R_OK) != 0) {
        error = "Can't read the key file " + name;
        return false;
    }
    ssh_key loaded = nullptr;
    // Without a passphrase (nullptr) and with no prompt callback, libssh
    // fails on an encrypted key instead of asking on a terminal.
    const char* passphrase = params.password.empty() ? nullptr : params.password.c_str();
    const int rc = ssh_pki_import_privkey_file(path.c_str(), passphrase, nullptr, nullptr, &loaded);
    if (rc != SSH_OK || !loaded) {
        if (loaded) {
            ssh_key_free(loaded);
        }
        error = params.password.empty() ? "The key " + name + " needs its passphrase (or isn't a private key)"
                                        : "Wrong passphrase for the key " + name;
        return false;
    }
    key.reset(loaded);
    return true;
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

// What the reader and writer need to report errors in the app's words.
struct ErrorSource {
    ssh_session session;
    sftp_session sftp;
    std::string host;

    std::string text() const {
        return describe_sftp_status(sftp_get_error(sftp), ssh_is_connected(session) != 0, host);
    }
};

// Reads a file in order, keeping up to `window` requests in flight. A read
// at another offset (or after a short answer) drops the queued requests and
// starts again there. When the caller asks for less than an answer holds,
// the rest is kept for the next read.
class SftpReader final : public RemoteReader {
public:
    SftpReader(ErrorSource errors, sftp_file file, std::size_t chunk, std::size_t window, uint64_t size)
        : errors_(std::move(errors)),
          file_(file),
          chunk_(chunk),
          window_(std::max<std::size_t>(window, 1)),
          size_(size) {}

    ~SftpReader() override {
        drain();
        sftp_close(file_);
    }

    int64_t read(uint8_t* buffer, std::size_t size, uint64_t offset, std::string& error) override {
        if (size == 0) {
            return 0;
        }
        // Left over from the previous answer?
        if (!leftover_.empty()) {
            if (offset == leftover_offset_) {
                const std::size_t n = std::min(size, leftover_.size() - leftover_start_);
                std::memcpy(buffer, leftover_.data() + leftover_start_, n);
                leftover_start_ += n;
                leftover_offset_ += n;
                if (leftover_start_ == leftover_.size()) {
                    leftover_.clear();
                    leftover_start_ = 0;
                }
                return static_cast<int64_t>(n);
            }
            leftover_.clear();
            leftover_start_ = 0;
        }

        if (!pending_.empty() && pending_.front().offset != offset) {
            drain();
        }
        if (pending_.empty()) {
            next_offset_ = offset;
            if (sftp_seek64(file_, offset) < 0) {
                error = errors_.text();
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
        const bool direct = size >= request.length;
        if (!direct) {
            scratch_.resize(request.length);
        }
        const ssize_t n = sftp_aio_wait_read(&request.aio, direct ? buffer : scratch_.data(),
                                             direct ? size : scratch_.size());
        if (n < 0) {
            error = errors_.text();
            drain();
            return -1;
        }
        const auto got = static_cast<std::size_t>(n);
        if (got < request.length) {
            // A short answer: the queued requests start at the wrong place.
            // The next read (at offset + what was returned) asks again.
            drain();
        }
        if (direct) {
            return static_cast<int64_t>(got);
        }
        const std::size_t now = std::min(size, got);
        std::memcpy(buffer, scratch_.data(), now);
        if (now < got) {
            leftover_.assign(scratch_.begin() + static_cast<std::ptrdiff_t>(now),
                             scratch_.begin() + static_cast<std::ptrdiff_t>(got));
            leftover_start_ = 0;
            leftover_offset_ = offset + now;
        }
        return static_cast<int64_t>(now);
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
                error = errors_.text();
                return false;
            }
            request.length = static_cast<std::size_t>(length);
            next_offset_ += request.length;
            pending_.push_back(request);
        }
        return true;
    }

    // Collects and discards every answer still due (libssh keeps them in
    // memory until they're collected).
    void drain() {
        std::vector<uint8_t> discard(chunk_);
        for (auto& request : pending_) {
            sftp_aio_wait_read(&request.aio, discard.data(), discard.size());
            SFTP_AIO_FREE(request.aio);
        }
        pending_.clear();
    }

    ErrorSource errors_;
    sftp_file file_;
    std::size_t chunk_;
    std::size_t window_;
    uint64_t size_;
    uint64_t next_offset_{0};
    std::deque<Request> pending_;
    std::vector<uint8_t> scratch_;
    std::vector<uint8_t> leftover_;
    std::size_t leftover_start_{0};
    uint64_t leftover_offset_{0};
};

// Writes a file in order, keeping up to `window` requests in flight; finish()
// waits for all of them. libssh copies the data into the request, so the
// caller's buffer is free again as soon as write() returns.
class SftpWriter final : public RemoteWriter {
public:
    SftpWriter(ErrorSource errors, sftp_file file, std::size_t chunk, std::size_t window)
        : errors_(std::move(errors)), file_(file), chunk_(chunk), window_(std::max<std::size_t>(window, 1)) {}

    ~SftpWriter() override {
        // Abandoned without finish(): collect what's due, then close.
        if (file_) {
            std::string ignored;
            wait_all(ignored);
            sftp_close(file_);
        }
    }

    bool write(const uint8_t* data, std::size_t size, uint64_t offset, std::string& error) override {
        if (failed_) {
            error = failure_;
            return false;
        }
        if (offset != next_offset_) {
            if (!wait_all(error) || sftp_seek64(file_, offset) < 0) {
                return fail(error.empty() ? errors_.text() : error, error);
            }
            next_offset_ = offset;
        }
        std::size_t done = 0;
        while (done < size) {
            if (pending_.size() >= window_ && !wait_one(error)) {
                return false;
            }
            sftp_aio aio = nullptr;
            const ssize_t sent = sftp_aio_begin_write(file_, data + done, std::min(size - done, chunk_), &aio);
            if (sent <= 0) {
                SFTP_AIO_FREE(aio);
                return fail(errors_.text(), error);
            }
            pending_.push_back({aio, static_cast<std::size_t>(sent)});
            done += static_cast<std::size_t>(sent);
            next_offset_ += static_cast<uint64_t>(sent);
        }
        return true;
    }

    bool finish(std::string& error) override {
        const bool written = wait_all(error);
        const int rc = sftp_close(file_);
        file_ = nullptr;
        if (!written) {
            return false;
        }
        if (rc != SSH_NO_ERROR) {
            error = errors_.text();
            return false;
        }
        return true;
    }

    std::size_t preferred_chunk() const override { return chunk_; }

private:
    struct Request {
        sftp_aio aio{nullptr};
        std::size_t length{0};
    };

    bool wait_one(std::string& error) {
        Request request = pending_.front();
        pending_.pop_front();
        const ssize_t n = sftp_aio_wait_write(&request.aio);
        SFTP_AIO_FREE(request.aio);
        if (n < 0 || static_cast<std::size_t>(n) != request.length) {
            return fail(n < 0 ? errors_.text() : "The server stopped accepting data", error);
        }
        return true;
    }

    // Waits for every request; after a failure the rest are still collected.
    bool wait_all(std::string& error) {
        bool ok = !failed_;
        while (!pending_.empty()) {
            ok = wait_one(error) && ok;
        }
        if (failed_) {
            error = failure_;
        }
        return ok;
    }

    bool fail(const std::string& message, std::string& error) {
        if (!failed_) {
            failed_ = true;
            failure_ = message;
        }
        error = failure_;
        return false;
    }

    ErrorSource errors_;
    sftp_file file_;
    std::size_t chunk_;
    std::size_t window_;
    uint64_t next_offset_{0};
    std::deque<Request> pending_;
    bool failed_{false};
    std::string failure_;
};

class SftpFs final : public RemoteFs {
public:
    explicit SftpFs(SftpOptions options) : options_(std::move(options)) { init_libssh_once(); }
    ~SftpFs() override { disconnect(); }

    Protocol protocol() const override { return Protocol::Sftp; }

    HostKeyProblem host_key_problem() const override { return problem_; }

    bool list_shares(const ConnectParams&, std::vector<ShareInfo>&, std::string& error) override {
        error = "SFTP servers have no shares";
        return false;
    }

    bool connect(const ConnectParams& params, std::string& error) override {
        disconnect();
        problem_ = HostKeyProblem{};
        host_ = params.host;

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
        // Trusted keys: our file (read and added to) and the user's own (read
        // only). Without them, /dev/null: libssh's defaults would use
        // ~/.ssh/known_hosts and /etc/ssh/ssh_known_hosts.
        const std::string known = options_.known_hosts.empty() ? "/dev/null" : options_.known_hosts;
        const std::string user_known = options_.user_known_hosts.empty() ? "/dev/null" : options_.user_known_hosts;
        ssh_options_set(session_, SSH_OPTIONS_KNOWNHOSTS, known.c_str());
        ssh_options_set(session_, SSH_OPTIONS_GLOBAL_KNOWNHOSTS, user_known.c_str());
        const std::string ciphers = options_.ciphers.empty() ? kDefaultCiphers : options_.ciphers;
        if (ssh_options_set(session_, SSH_OPTIONS_CIPHERS_C_S, ciphers.c_str()) < 0 ||
            ssh_options_set(session_, SSH_OPTIONS_CIPHERS_S_C, ciphers.c_str()) < 0) {
            error = "Unknown cipher: " + ciphers;
            disconnect();
            return false;
        }

        // Load the key first: a missing file or wrong passphrase needs no
        // network to find out.
        KeyPtr key;
        if (!params.key_file.empty() && !load_key(params, key, error)) {
            disconnect();
            return false;
        }
        if (ssh_connect(session_) != SSH_OK) {
            error = describe_ssh_error(ssh_get_error(session_), host_);
            disconnect();
            return false;
        }
        if (!check_host_key(params, error) || !authenticate(params, key, error) || !start_sftp(params, error)) {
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
        sftp_attributes attributes = sftp_fstat(file);
        if (!attributes) {
            error = last_error();
            sftp_close(file);
            return nullptr;
        }
        const uint64_t size = attributes->size;
        sftp_attributes_free(attributes);
        return std::make_unique<SftpReader>(error_source(), file, read_chunk_, options_.read_ahead, size);
    }

    std::unique_ptr<RemoteWriter> open_write(const std::string& path, std::string& error) override {
        if (!require_connection(error)) {
            return nullptr;
        }
        const std::string file_path = full_path(path);
        sftp_file file = sftp_open(sftp_, file_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (!file) {
            error = last_error();
            return nullptr;
        }
        return std::make_unique<SftpWriter>(error_source(), file, write_chunk_, options_.read_ahead);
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

    bool make_dir(const std::string& path, std::string& error) override {
        if (!require_connection(error)) {
            return false;
        }
        const std::string target = full_path(path);
        if (sftp_mkdir(sftp_, target.c_str(), 0755) == 0) {
            return true;
        }
        // An existing folder is not an error (servers answer "failure" or
        // "already exists", so look).
        const std::string failure = last_error();
        Entry entry;
        bool exists = false;
        std::string ignored;
        if (stat(path, entry, exists, ignored) && exists && entry.is_dir) {
            return true;
        }
        error = exists ? "Something with that name already exists" : failure;
        return false;
    }

    bool rename(const std::string& from, const std::string& to, std::string& error) override {
        if (!require_connection(error)) {
            return false;
        }
        // SFTP version 3 rename fails if `to` exists (OpenSSH links the new
        // name, then unlinks the old one), which is what the interface
        // promises. A case-only rename on a case-sensitive server is just a
        // rename.
        Entry entry;
        bool exists = false;
        std::string ignored;
        const bool same_name_ignoring_case = to.size() == from.size() &&
            std::equal(from.begin(), from.end(), to.begin(), [](char a, char b) {
                return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
            });
        if (!same_name_ignoring_case && stat(to, entry, exists, ignored) && exists) {
            error = "Something with that name already exists";
            return false;
        }
        if (sftp_rename(sftp_, full_path(from).c_str(), full_path(to).c_str()) != 0) {
            error = last_error();
            return false;
        }
        return true;
    }

    bool remove_file(const std::string& path, std::string& error) override {
        if (!require_connection(error)) {
            return false;
        }
        if (sftp_unlink(sftp_, full_path(path).c_str()) != 0) {
            error = last_error();
            return false;
        }
        return true;
    }

    bool remove_dir(const std::string& path, std::string& error) override {
        if (!require_connection(error)) {
            return false;
        }
        if (sftp_rmdir(sftp_, full_path(path).c_str()) != 0) {
            error = sftp_get_error(sftp_) == SSH_FX_FAILURE ? "Folder isn't empty" : last_error();
            return false;
        }
        return true;
    }

    uint64_t free_space(const std::string& path) override {
        if (!connected() || !sftp_extension_supported(sftp_, "statvfs@openssh.com", "2")) {
            return 0;
        }
        sftp_statvfs_t info = sftp_statvfs(sftp_, full_path(path).c_str());
        if (!info) {
            return 0;
        }
        const uint64_t bytes = info->f_bavail * (info->f_frsize ? info->f_frsize : info->f_bsize);
        sftp_statvfs_free(info);
        return bytes;
    }

private:
    // Checks the server's key against the known_hosts files, as OpenSSH does.
    // Known and matching: go ahead. Unknown: go ahead only if the user just
    // approved exactly this key (params.host_key), saving it. Changed (or
    // known with a different key type): always refuse.
    bool check_host_key(const ConnectParams& params, std::string& error) {
        ssh_key key = nullptr;
        if (ssh_get_server_publickey(session_, &key) != SSH_OK) {
            error = "The server sent no host key";
            return false;
        }
        unsigned char* hash = nullptr;
        size_t hash_length = 0;
        const int rc = ssh_get_publickey_hash(key, SSH_PUBLICKEY_HASH_SHA256, &hash, &hash_length);
        const char* type_name = ssh_key_type_to_char(ssh_key_type(key));
        const std::string key_type = type_name ? type_name : "";
        ssh_key_free(key);
        if (rc != SSH_OK) {
            error = "Can't read the server's host key";
            return false;
        }
        char* fingerprint = ssh_get_fingerprint_hash(SSH_PUBLICKEY_HASH_SHA256, hash, hash_length);
        ssh_clean_pubkey_hash(&hash);
        const std::string actual = fingerprint ? fingerprint : "";
        ssh_string_free_char(fingerprint);

        switch (ssh_session_is_known_server(session_)) {
            case SSH_KNOWN_HOSTS_OK:
                return true;
            case SSH_KNOWN_HOSTS_CHANGED:
            case SSH_KNOWN_HOSTS_OTHER:
                problem_ = {HostKeyProblem::Kind::Changed, actual, key_type};
                error = "The server's key has changed";
                return false;
            case SSH_KNOWN_HOSTS_UNKNOWN:
            case SSH_KNOWN_HOSTS_NOT_FOUND:
                if (!params.host_key.empty() && params.host_key == actual) {
                    // Saving can fail (a read-only home): the connection
                    // still goes ahead, and the next one asks again.
                    if (!options_.known_hosts.empty()) {
                        ssh_session_update_known_hosts(session_);
                    }
                    return true;
                }
                problem_ = {HostKeyProblem::Kind::Unknown, actual, key_type};
                error = "Unknown host key " + actual;
                return false;
            case SSH_KNOWN_HOSTS_ERROR:
            default:
                error = "Can't check the server's key: " + std::string(ssh_get_error(session_));
                return false;
        }
    }

    bool authenticate(const ConnectParams& params, const KeyPtr& key, std::string& error) {
        // Ask which methods the server offers (this also logs in, rarely, if
        // the server needs no authentication at all).
        int rc = ssh_userauth_none(session_, nullptr);
        if (rc == SSH_AUTH_SUCCESS) {
            return true;
        }
        const int methods = ssh_userauth_list(session_, nullptr);
        if (key) {
            // A key login doesn't fall back to the password: with a key, the
            // password field holds the key's passphrase.
            if (!(methods & SSH_AUTH_METHOD_PUBLICKEY)) {
                error = "The server doesn't accept keys (it needs a password)";
                return false;
            }
            rc = ssh_userauth_publickey(session_, nullptr, key.get());
            if (rc == SSH_AUTH_SUCCESS) {
                return true;
            }
            if (rc == SSH_AUTH_ERROR) {
                error = describe_ssh_error(ssh_get_error(session_), host_);
            } else if (rc == SSH_AUTH_PARTIAL) {
                error = "The server wants a second login step, which isn't supported";
            } else {
                error = "The server didn't accept this key for " + params.username;
            }
            return false;
        }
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
            error = describe_ssh_error(ssh_get_error(session_), host_);
        } else if (!(methods & (SSH_AUTH_METHOD_PASSWORD | SSH_AUTH_METHOD_INTERACTIVE))) {
            error = "The server doesn't accept passwords (it needs a key)";
        } else {
            error = "Wrong username or password";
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
            error = params.share.empty() ? "Can't find your home folder on " + host_
                                         : "Folder not found: " + params.share;
            return false;
        }
        root_ = canonical;
        ssh_string_free_char(canonical);
        if (sftp_attributes attributes = sftp_stat(sftp_, root_.c_str())) {
            const bool is_dir = attributes->type == SSH_FILEXFER_TYPE_DIRECTORY;
            sftp_attributes_free(attributes);
            if (!is_dir) {
                error = "Not a folder: " + params.share;
                return false;
            }
        } else {
            error = "Folder not found: " + (params.share.empty() ? root_ : params.share);
            return false;
        }

        read_chunk_ = kDefaultChunk;
        write_chunk_ = kDefaultChunk;
        if (sftp_limits_t limits = sftp_limits(sftp_)) {
            if (limits->max_read_length > 0) {
                read_chunk_ = static_cast<std::size_t>(std::min<uint64_t>(limits->max_read_length, kMaxChunk));
            }
            if (limits->max_write_length > 0) {
                write_chunk_ = static_cast<std::size_t>(std::min<uint64_t>(limits->max_write_length, kMaxChunk));
            }
            sftp_limits_free(limits);
        }
        return true;
    }

    bool require_connection(std::string& error) const {
        if (!connected()) {
            error = sftp_ ? "The connection to " + host_ + " was lost" : "Not connected";
            return false;
        }
        return true;
    }

    ErrorSource error_source() const { return {session_, sftp_, host_}; }

    std::string last_error() const { return error_source().text(); }

    static std::string join(const std::string& dir, const std::string& name) {
        return dir == "/" ? "/" + name : dir + "/" + name;
    }

    std::string full_path(const std::string& relative) const {
        return relative.empty() ? root_ : join(root_, relative);
    }

    SftpOptions options_;
    ssh_session session_{nullptr};
    sftp_session sftp_{nullptr};
    std::string host_;
    std::string root_;
    std::size_t read_chunk_{kDefaultChunk};
    std::size_t write_chunk_{kDefaultChunk};
    ConnectParams params_;
    HostKeyProblem problem_;
};

} // namespace

std::unique_ptr<RemoteFs> make_sftp_fs(const SftpOptions& options) {
    return std::make_unique<SftpFs>(options);
}

} // namespace remote
