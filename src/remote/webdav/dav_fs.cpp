/*
 * SPDX-License-Identifier: MIT
 *
 * WebDAV backend on libcurl (curl license, MIT-style; linked dynamically).
 *
 * Paths from the UI are relative to the server's WebDAV folder
 * (ConnectParams::share, e.g. "remote.php/dav/files/me"), so a server opens
 * like an SMB share. Every request runs on the worker thread. All handles
 * share one connection cache (CURLSH), so the whole session reuses one
 * kept-alive connection: on servers behind proxies a new connection and
 * login can take seconds.
 *
 * Transfers stream, one request per file: a download is one GET, an upload
 * one PUT. libcurl's multi interface drives them step by step from read()
 * and write(), so no extra thread is needed. The engines read and write in
 * order; a read elsewhere in the file restarts the GET at that offset.
 *
 * WebDAV requests: PROPFIND (list, stat, free space, and connect, which
 * checks address, login and certificate in one go), MKCOL, MOVE (always with
 * "Overwrite: F", so a rename never replaces anything) and DELETE. DELETE
 * removes a folder with everything in it, so remove_dir() checks first that
 * the folder is empty, as the interface promises.
 *
 * Certificates: one from a known authority is accepted as libcurl checks it.
 * Any other (self-signed, as on many NASes) stops the connection with
 * host_key_problem() set to Unknown and the certificate's fingerprint, read
 * in a handshake-only connection that sends nothing (no login). Once the user
 * trusts it, the next connect() passes the fingerprint as
 * ConnectParams::host_key: if the server still shows that certificate, its
 * public key is saved (trusted_certs) and pinned. A pinned server must show
 * the same key every time, or the connection is refused (Changed), before
 * anything is sent. See docs/WEBDAV.md, "Security".
 */

#include "dav_cert.h"
#include "dav_protocol.h"
#include "error_text.h"
#include "remote_fs.h"
#include "trusted_certs.h"

#include <curl/curl.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <limits>
#include <mutex>

namespace remote {
namespace {

constexpr long kConnectTimeoutSeconds = 10;
constexpr long kStallSeconds = 30;  // give up when nothing moves for this long
constexpr std::size_t kChunk = 256 * 1024;
constexpr std::size_t kMaxBuffered = 4 * 1024 * 1024;  // per download, before pausing the stream
constexpr uint64_t kUnknownSize = std::numeric_limits<uint64_t>::max();

// ChaCha20 first: the CardputerZero's CPU has no AES instructions (see
// docs/SFTP.md, "Speed"). AES-GCM stays for servers without ChaCha20.
constexpr const char* kTls13Ciphers = "TLS_CHACHA20_POLY1305_SHA256:TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384";
constexpr const char* kTls12Ciphers =
    "ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-CHACHA20-POLY1305:ECDHE-ECDSA-AES128-GCM-SHA256:"
    "ECDHE-RSA-AES128-GCM-SHA256:ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-RSA-AES256-GCM-SHA384";

void init_curl_once() {
    static std::once_flag once;
    std::call_once(once, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

std::size_t append_to_string(char* data, std::size_t size, std::size_t count, void* user) {
    static_cast<std::string*>(user)->append(data, size * count);
    return size * count;
}

std::size_t discard(char*, std::size_t size, std::size_t count, void*) {
    return size * count;
}

bool same_ignoring_case(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

// What every request of a session shares.
struct Session {
    ConnectParams params;
    std::string base;  // "https://cloud.example.com:8443"
    std::string root;  // decoded, normalized: "/remote.php/dav/files/me"
    CURLSH* share = nullptr;
    WebDavOptions options;
    std::string pin;  // a trusted certificate's public key ("sha256//..."), or empty
    char error_text[CURL_ERROR_SIZE] = {};

    // The URL of a path relative to the root; folders get a trailing slash
    // (some servers redirect without it).
    std::string url(const std::string& path, bool dir) const {
        std::string full = root;
        if (!path.empty()) {
            full += (full == "/" ? "" : "/") + path;
        }
        std::string out = base + encode_path(full);
        if (dir && out.back() != '/') {
            out += '/';
        }
        return out;
    }

    std::string full_path(const std::string& path) const { return href_path(root + "/" + path); }

    void configure(CURL* handle) {
        curl_easy_setopt(handle, CURLOPT_SHARE, share);
        curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, kConnectTimeoutSeconds);
        curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, kStallSeconds);
        curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 0L);
        curl_easy_setopt(handle, CURLOPT_USERAGENT, "NetShares");
        curl_easy_setopt(handle, CURLOPT_ERRORBUFFER, error_text);
        if (!params.username.empty()) {
            curl_easy_setopt(handle, CURLOPT_HTTPAUTH, static_cast<long>(CURLAUTH_BASIC));
            curl_easy_setopt(handle, CURLOPT_USERNAME, params.username.c_str());
            curl_easy_setopt(handle, CURLOPT_PASSWORD, params.password.c_str());
        }
        if (params.tls && !pin.empty()) {
            // Not from a known authority, but the key the user trusted: check
            // exactly that instead (libcurl refuses any other key before
            // sending anything).
            curl_easy_setopt(handle, CURLOPT_SSL_VERIFYPEER, 0L);
            curl_easy_setopt(handle, CURLOPT_SSL_VERIFYHOST, 0L);
            curl_easy_setopt(handle, CURLOPT_PINNEDPUBLICKEY, pin.c_str());
        }
        if (params.tls) {
            const std::string tls13 = options.tls13_ciphers.empty() ? kTls13Ciphers : options.tls13_ciphers;
            const std::string tls12 = options.tls12_ciphers.empty() ? kTls12Ciphers : options.tls12_ciphers;
            curl_easy_setopt(handle, CURLOPT_TLS13_CIPHERS, tls13.c_str());
            curl_easy_setopt(handle, CURLOPT_SSL_CIPHER_LIST, tls12.c_str());
        }
    }

    std::string curl_error(CURLcode code) const {
        return describe_curl_error(static_cast<int>(code), error_text[0] ? error_text : curl_easy_strerror(code),
                                   params.host);
    }
};

// One streamed request on its own easy handle, driven through a multi
// handle. Shared by downloads (GET) and uploads (PUT).
class Stream {
public:
    explicit Stream(Session& session) : session_(session) {}

    ~Stream() { stop(); }

    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;

protected:
    // Creates the handles; the caller then sets its own options and calls start().
    bool create() {
        stop();
        easy_ = curl_easy_init();
        multi_ = curl_multi_init();
        if (!easy_ || !multi_) {
            stop();
            return false;
        }
        session_.configure(easy_);
        done_ = false;
        paused_ = false;
        result_ = CURLE_OK;
        return true;
    }

    void start() { curl_multi_add_handle(multi_, easy_); }

    void stop() {
        if (multi_ && easy_) {
            curl_multi_remove_handle(multi_, easy_);
        }
        if (easy_) {
            curl_easy_cleanup(easy_);
            easy_ = nullptr;
        }
        if (multi_) {
            curl_multi_cleanup(multi_);
            multi_ = nullptr;
        }
        if (headers_) {
            curl_slist_free_all(headers_);
            headers_ = nullptr;
        }
    }

    void resume() {
        if (paused_) {
            paused_ = false;
            curl_easy_pause(easy_, CURLPAUSE_CONT);
        }
    }

    // Lets curl move the transfer on, waiting up to a second for the network.
    void pump() {
        int running = 0;
        curl_multi_perform(multi_, &running);
        int left = 0;
        while (CURLMsg* message = curl_multi_info_read(multi_, &left)) {
            if (message->msg == CURLMSG_DONE) {
                done_ = true;
                result_ = message->data.result;
            }
        }
        if (!done_ && running > 0) {
            curl_multi_poll(multi_, nullptr, 0, 1000, nullptr);
        }
    }

    long status() const {
        long status = 0;
        if (easy_) {
            curl_easy_getinfo(easy_, CURLINFO_RESPONSE_CODE, &status);
        }
        return status;
    }

    Session& session_;
    CURL* easy_ = nullptr;
    CURLM* multi_ = nullptr;
    curl_slist* headers_ = nullptr;
    bool paused_ = false;
    bool done_ = false;
    CURLcode result_ = CURLE_OK;
};

// --- Downloads ------------------------------------------------------------------

class DavReader final : public RemoteReader, private Stream {
public:
    DavReader(Session& session, std::string url) : Stream(session), url_(std::move(url)) {}

    bool open(std::string& error) { return begin(0, error); }

    int64_t read(uint8_t* buffer, std::size_t size, uint64_t offset, std::string& error) override {
        if (offset != position_ && !begin(offset, error)) {
            return -1;  // a read elsewhere: start again from there
        }
        while (available() < size && !done_ && http_status_ == 0) {
            resume();
            pump();
            check_status();
        }
        if (http_status_ != 0) {
            error = describe_http_status(http_status_, session_.params.host);
            return -1;
        }
        if (done_ && result_ != CURLE_OK && available() == 0) {
            error = session_.curl_error(result_);
            return -1;
        }
        const std::size_t n = std::min(size, available());
        std::memcpy(buffer, buffered_.data() + read_at_, n);
        read_at_ += n;
        position_ += n;
        if (read_at_ > kChunk && read_at_ * 2 > buffered_.size()) {
            buffered_.erase(0, read_at_);  // drop what's been read
            read_at_ = 0;
        }
        return static_cast<int64_t>(n);
    }

    std::size_t preferred_chunk() const override { return kChunk; }

private:
    bool begin(uint64_t offset, std::string& error) {
        if (!create()) {
            error = "Out of memory";
            return false;
        }
        buffered_.clear();
        read_at_ = 0;
        position_ = offset;
        start_ = offset;
        checked_status_ = false;
        http_status_ = 0;
        curl_easy_setopt(easy_, CURLOPT_URL, url_.c_str());
        curl_easy_setopt(easy_, CURLOPT_HTTPGET, 1L);
        curl_easy_setopt(easy_, CURLOPT_WRITEFUNCTION, write_cb);
        curl_easy_setopt(easy_, CURLOPT_WRITEDATA, this);
        if (offset > 0) {
            const std::string range = std::to_string(offset) + "-";
            curl_easy_setopt(easy_, CURLOPT_RANGE, range.c_str());  // copied by curl
        }
        start();
        return true;
    }

    std::size_t available() const { return buffered_.size() - read_at_; }

    static std::size_t write_cb(char* data, std::size_t size, std::size_t count, void* user) {
        return static_cast<DavReader*>(user)->on_data(data, size * count);
    }

    // The answer must be the file (200), or the asked-for part of it (206).
    void check_status() {
        if (checked_status_ || (!done_ && status() == 0)) {
            return;
        }
        if (done_ && result_ != CURLE_OK && status() == 0) {
            return;  // no answer at all: a connection error, reported by read()
        }
        checked_status_ = true;
        const long code = status();
        if (!(code == 200 && start_ == 0) && !(code == 206 && start_ > 0)) {
            http_status_ = code == 200 ? 416 : code;  // 200 for a range: the server can't resume
        }
    }

    std::size_t on_data(const char* data, std::size_t length) {
        check_status();
        if (http_status_ != 0) {
            return length;  // an error page, not the file
        }
        if (available() + length > kMaxBuffered) {
            paused_ = true;
            return CURL_WRITEFUNC_PAUSE;  // curl hands the same data over again after resuming
        }
        buffered_.append(data, length);
        return length;
    }

    std::string url_;
    std::string buffered_;
    std::size_t read_at_ = 0;
    uint64_t position_ = 0;  // file offset of the next byte read() returns
    uint64_t start_ = 0;     // where this GET started (a Range request if > 0)
    bool checked_status_ = false;
    long http_status_ = 0;  // non-zero: the server refused (e.g. 404)
};

// --- Uploads --------------------------------------------------------------------

class DavWriter final : public RemoteWriter, private Stream {
public:
    DavWriter(Session& session, std::string url, uint64_t size)
        : Stream(session), url_(std::move(url)), size_(size) {}

    bool open(std::string& error) {
        if (!create()) {
            error = "Out of memory";
            return false;
        }
        curl_easy_setopt(easy_, CURLOPT_URL, url_.c_str());
        curl_easy_setopt(easy_, CURLOPT_UPLOAD, 1L);  // PUT
        curl_easy_setopt(easy_, CURLOPT_READFUNCTION, read_cb);
        curl_easy_setopt(easy_, CURLOPT_READDATA, this);
        curl_easy_setopt(easy_, CURLOPT_WRITEFUNCTION, discard);
        curl_easy_setopt(easy_, CURLOPT_UPLOAD_BUFFERSIZE, static_cast<long>(kChunk));
        if (size_ != kUnknownSize) {
            curl_easy_setopt(easy_, CURLOPT_INFILESIZE_LARGE, static_cast<curl_off_t>(size_));
        }
        // Without "Expect: 100-continue", curl doesn't wait for the server's
        // go-ahead; a refusal (413, 401) still arrives and ends the upload.
        headers_ = curl_slist_append(headers_, "Expect:");
        headers_ = curl_slist_append(headers_, "Content-Type: application/octet-stream");
        curl_easy_setopt(easy_, CURLOPT_HTTPHEADER, headers_);
        start();
        return true;
    }

    bool write(const uint8_t* data, std::size_t size, uint64_t offset, std::string& error) override {
        if (offset != written_) {
            error = "Internal error: WebDAV uploads must be written in order";
            return false;
        }
        if (size_ != kUnknownSize && offset + size > size_) {
            error = "The file changed while uploading";
            return false;
        }
        pending_.assign(reinterpret_cast<const char*>(data), size);
        sent_ = 0;
        while (sent_ < pending_.size() && !done_) {
            resume();
            pump();
        }
        if (sent_ < pending_.size()) {
            error = failure();
            return false;
        }
        written_ += pending_.size();
        pending_.clear();
        sent_ = 0;
        return true;
    }

    bool finish(std::string& error) override {
        if (size_ != kUnknownSize && written_ != size_) {
            error = "The file changed while uploading";
            return false;
        }
        finished_ = true;  // read_cb now reports the end of the body
        while (!done_) {
            resume();
            pump();
        }
        const long code = status();
        if (result_ == CURLE_OK && (code == 200 || code == 201 || code == 204)) {
            return true;
        }
        error = failure();
        return false;
    }

    std::size_t preferred_chunk() const override { return kChunk; }

private:
    std::string failure() const {
        const long code = status();
        if (code >= 300) {
            return describe_http_status(code, session_.params.host);
        }
        if (result_ != CURLE_OK) {
            return session_.curl_error(result_);
        }
        return "The upload stopped";
    }

    static std::size_t read_cb(char* buffer, std::size_t size, std::size_t count, void* user) {
        return static_cast<DavWriter*>(user)->on_read(buffer, size * count);
    }

    std::size_t on_read(char* buffer, std::size_t capacity) {
        const std::size_t left = pending_.size() - sent_;
        if (left == 0) {
            if (finished_) {
                return 0;  // the end of the body
            }
            paused_ = true;
            return CURL_READFUNC_PAUSE;  // until write() has more
        }
        const std::size_t n = std::min(left, capacity);
        std::memcpy(buffer, pending_.data() + sent_, n);
        sent_ += n;
        return n;
    }

    std::string url_;
    uint64_t size_;
    std::string pending_;  // the chunk write() is sending
    std::size_t sent_ = 0;
    uint64_t written_ = 0;
    bool finished_ = false;
};

// --- The backend ------------------------------------------------------------------

class DavFs final : public RemoteFs {
public:
    explicit DavFs(const WebDavOptions& options) : options_(options) { init_curl_once(); }

    ~DavFs() override { disconnect(); }

    Protocol protocol() const override { return Protocol::WebDav; }

    bool list_shares(const ConnectParams&, std::vector<ShareInfo>&, std::string& error) override {
        error = "WebDAV servers have no shares";
        return false;
    }

    bool connect(const ConnectParams& params, std::string& error) override {
        disconnect();
        session_.params = params;
        session_.options = options_;
        const std::string scheme = params.tls ? "https://" : "http://";
        const uint16_t default_port = params.tls ? 443 : 80;
        const bool ipv6 = params.host.find(':') != std::string::npos;
        session_.base = scheme + (ipv6 ? "[" + params.host + "]" : params.host);
        if (params.port != 0 && params.port != default_port) {
            session_.base += ":" + std::to_string(params.port);
        }
        session_.root = normalize_root(params.share);
        session_.share = curl_share_init();
        main_ = curl_easy_init();
        if (!session_.share || !main_) {
            error = "Out of memory";
            disconnect();
            return false;
        }
        curl_share_setopt(session_.share, CURLSHOPT_SHARE, CURL_LOCK_DATA_CONNECT);
        curl_share_setopt(session_.share, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
        curl_share_setopt(session_.share, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);

        problem_ = HostKeyProblem{};
        const uint16_t port = params.port != 0 ? params.port : default_port;
        TrustedCert saved;
        const bool pinned = params.tls && !options_.trusted_certs.empty() &&
                            find_trusted_cert(options_.trusted_certs, params.host, port, saved);
        session_.pin = pinned ? saved.pin : std::string();

        // One PROPFIND on the folder checks the address, the login and the
        // certificate together.
        std::vector<DavResource> resources;
        long status = 0;
        bool ok = propfind(session_.url("", true), 0, resources, status, error);
        if (!ok && params.tls && last_result_ == CURLE_SSL_PINNEDPUBKEYNOTMATCH) {
            TrustedCert seen;
            fetch_certificate(seen);
            problem_ = {HostKeyProblem::Kind::Changed, seen.fingerprint, "certificate"};
            error = "The server's certificate has changed";
            disconnect_keeping_problem();
            return false;
        }
        if (!ok && params.tls && !pinned && last_result_ == CURLE_PEER_FAILED_VERIFICATION) {
            TrustedCert seen;
            if (!fetch_certificate(seen)) {
                disconnect();
                return false;  // keeps libcurl's "certificate isn't trusted" message
            }
            if (params.host_key.empty() || params.host_key != seen.fingerprint) {
                problem_ = {HostKeyProblem::Kind::Unknown, seen.fingerprint, "certificate"};
                error = params.host + "'s certificate isn't from a known authority";
                disconnect_keeping_problem();
                return false;
            }
            // The user trusts exactly this certificate: pin its key and save it.
            session_.pin = seen.pin;
            ok = propfind(session_.url("", true), 0, resources, status, error);
            if (ok && !options_.trusted_certs.empty()) {
                std::string save_error;
                add_trusted_cert(options_.trusted_certs, params.host, port, seen, save_error);
            }
        }
        if (!ok) {
            if (status == 404) {
                error = "Folder not found: " + session_.root;
            }
            disconnect();
            return false;
        }
        if (resources.empty() || !resources.front().is_dir) {
            error = "That path isn't a WebDAV folder";
            disconnect();
            return false;
        }
        connected_ = true;
        return true;
    }

    HostKeyProblem host_key_problem() const override { return problem_; }

    void disconnect() override {
        problem_ = HostKeyProblem{};
        disconnect_keeping_problem();
    }

    void disconnect_keeping_problem() {
        if (main_) {
            curl_easy_cleanup(main_);
            main_ = nullptr;
        }
        if (session_.share) {
            curl_share_cleanup(session_.share);
            session_.share = nullptr;
        }
        connected_ = false;
        session_.params = ConnectParams{};
        session_.pin.clear();
    }

    bool connected() const override { return connected_; }

    bool connected_to(const ConnectParams& params) const override {
        return connected_ && session_.params == params;
    }

    bool list_dir(const std::string& path, std::vector<Entry>& entries, std::string& error) override {
        entries.clear();
        if (!require_connection(error)) {
            return false;
        }
        std::vector<DavResource> resources;
        long status = 0;
        if (!propfind(session_.url(path, true), 1, resources, status, error)) {
            return false;
        }
        const std::string self = session_.full_path(path);
        for (const auto& resource : resources) {
            if (resource.path == self) {
                continue;  // the folder itself
            }
            const auto slash = resource.path.rfind('/');
            const std::string name = resource.path.substr(slash == std::string::npos ? 0 : slash + 1);
            if (name.empty() || name == "." || name == "..") {
                continue;
            }
            entries.push_back({name, resource.is_dir, resource.size, resource.modified});
        }
        return true;
    }

    std::unique_ptr<RemoteReader> open_read(const std::string& path, std::string& error) override {
        if (!require_connection(error)) {
            return nullptr;
        }
        auto reader = std::make_unique<DavReader>(session_, session_.url(path, false));
        return reader->open(error) ? std::move(reader) : nullptr;
    }

    std::unique_ptr<RemoteWriter> open_write(const std::string& path, std::string& error) override {
        return open_write_sized(path, kUnknownSize, error);  // sent with chunked encoding
    }

    std::unique_ptr<RemoteWriter> open_write_sized(const std::string& path, uint64_t size,
                                                   std::string& error) override {
        if (!require_connection(error)) {
            return nullptr;
        }
        auto writer = std::make_unique<DavWriter>(session_, session_.url(path, false), size);
        return writer->open(error) ? std::move(writer) : nullptr;
    }

    bool stat(const std::string& path, Entry& entry, bool& exists, std::string& error) override {
        exists = false;
        if (!require_connection(error)) {
            return false;
        }
        std::vector<DavResource> resources;
        long status = 0;
        bool ok = propfind(session_.url(path, false), 0, resources, status, error);
        if (!ok && status >= 300 && status < 400) {
            // A folder asked for without its trailing slash.
            ok = propfind(session_.url(path, true), 0, resources, status, error);
        }
        if (!ok) {
            if (status == 404) {
                error.clear();
                return true;
            }
            return false;
        }
        if (resources.empty()) {
            error = "The server's answer was empty";
            return false;
        }
        const auto& resource = resources.front();
        const auto slash = path.rfind('/');
        entry = {path.substr(slash == std::string::npos ? 0 : slash + 1), resource.is_dir, resource.size,
                 resource.modified};
        exists = true;
        return true;
    }

    bool make_dir(const std::string& path, std::string& error) override {
        if (!require_connection(error)) {
            return false;
        }
        long status = 0;
        if (request("MKCOL", session_.url(path, true), {}, status, error)) {
            return true;
        }
        if (status == 405) {
            // Something is already there: fine if it's a folder.
            Entry entry;
            bool exists = false;
            std::string ignored;
            if (stat(path, entry, exists, ignored) && exists && entry.is_dir) {
                error.clear();
                return true;
            }
            error = "Something with that name already exists";
        }
        return false;
    }

    bool rename(const std::string& from, const std::string& to, std::string& error) override {
        if (!require_connection(error)) {
            return false;
        }
        Entry entry;
        bool exists = false;
        if (!stat(from, entry, exists, error)) {
            return false;
        }
        if (!exists) {
            error = describe_http_status(404, session_.params.host);
            return false;
        }
        // A case-only rename ("a.txt" -> "A.txt") goes through a temporary
        // name: on a server that ignores case, the target "exists" (it is the
        // source), and overwriting it could delete the file.
        if (same_ignoring_case(from, to) && from != to) {
            const std::string temporary = from + ".netshares-rename";
            return move(from, temporary, entry.is_dir, error) && move(temporary, to, entry.is_dir, error);
        }
        return move(from, to, entry.is_dir, error);
    }

    bool remove_file(const std::string& path, std::string& error) override {
        if (!require_connection(error)) {
            return false;
        }
        long status = 0;
        return request("DELETE", session_.url(path, false), {}, status, error);
    }

    bool remove_dir(const std::string& path, std::string& error) override {
        // DELETE takes a folder's contents with it: only send it for an empty one.
        std::vector<Entry> entries;
        if (!list_dir(path, entries, error)) {
            return false;
        }
        if (!entries.empty()) {
            error = "Folder isn't empty";
            return false;
        }
        long status = 0;
        return request("DELETE", session_.url(path, true), {}, status, error);
    }

    uint64_t free_space(const std::string& path) override {
        std::vector<DavResource> resources;
        long status = 0;
        std::string ignored;
        if (!connected_ || !propfind(session_.url(path, true), 0, resources, status, ignored) || resources.empty()) {
            return 0;
        }
        const int64_t quota = resources.front().quota_available;
        return quota > 0 ? static_cast<uint64_t>(quota) : 0;  // negative: unknown or unlimited
    }

private:
    // MOVE with "Overwrite: F": the server refuses an existing target (412).
    bool move(const std::string& from, const std::string& to, bool dir, std::string& error) {
        long status = 0;
        const std::string destination = "Destination: " + session_.url(to, dir);
        if (request("MOVE", session_.url(from, dir), {destination, "Overwrite: F"}, status, error)) {
            return true;
        }
        if (status == 412) {
            error = "Something with that name already exists";
        }
        return false;
    }

    // Reads the server's certificate in a connection that only does the TLS
    // handshake: no request, no login. False if there is none to read.
    bool fetch_certificate(TrustedCert& identity) {
        CURL* handle = curl_easy_init();
        if (!handle) {
            return false;
        }
        const std::string url = session_.base + "/";
        curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
        curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, kConnectTimeoutSeconds);
        curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "https");
        curl_easy_setopt(handle, CURLOPT_CONNECT_ONLY, 1L);
        curl_easy_setopt(handle, CURLOPT_CERTINFO, 1L);
        curl_easy_setopt(handle, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(handle, CURLOPT_SSL_VERIFYHOST, 0L);
        bool found = false;
        if (curl_easy_perform(handle) == CURLE_OK) {
            curl_certinfo* info = nullptr;
            if (curl_easy_getinfo(handle, CURLINFO_CERTINFO, &info) == CURLE_OK && info && info->num_of_certs > 0) {
                for (curl_slist* field = info->certinfo[0]; field; field = field->next) {
                    if (std::strncmp(field->data, "Cert:", 5) == 0) {
                        found = cert_identity(field->data + 5, identity);
                    }
                }
            }
        }
        curl_easy_cleanup(handle);
        return found;
    }

    bool require_connection(std::string& error) const {
        if (!connected_) {
            error = "Not connected";
            return false;
        }
        return true;
    }

    // Sends a request without a body (MKCOL, MOVE, DELETE) and expects a 2xx
    // answer. On an HTTP error, `status` is set and `error` describes it.
    bool request(const char* method, const std::string& url, const std::vector<std::string>& extra_headers,
                 long& status, std::string& error) {
        std::string response;
        if (!perform(method, url, extra_headers, nullptr, response, status, error)) {
            return false;
        }
        if (status < 200 || status >= 300) {
            error = describe_http_status(status, session_.params.host);
            return false;
        }
        return true;
    }

    // Sends a PROPFIND and parses the 207 answer. On an HTTP error, `status`
    // is set and `error` describes it.
    bool propfind(const std::string& url, int depth, std::vector<DavResource>& resources, long& status,
                  std::string& error) {
        resources.clear();
        std::string response;
        const std::string body = propfind_body();
        if (!perform("PROPFIND", url,
                     {depth == 0 ? "Depth: 0" : "Depth: 1", "Content-Type: application/xml; charset=utf-8"},
                     &body, response, status, error)) {
            return false;
        }
        if (status != 207) {
            error = describe_http_status(status, session_.params.host);
            return false;
        }
        return parse_multistatus(response, resources, error);
    }

    // One request on the main handle. False only for connection errors.
    bool perform(const char* method, const std::string& url, const std::vector<std::string>& extra_headers,
                 const std::string* body, std::string& response, long& status, std::string& error) {
        status = 0;
        curl_easy_reset(main_);
        session_.configure(main_);
        session_.error_text[0] = '\0';
        curl_slist* headers = nullptr;
        for (const auto& header : extra_headers) {
            headers = curl_slist_append(headers, header.c_str());
        }
        curl_easy_setopt(main_, CURLOPT_URL, url.c_str());
        curl_easy_setopt(main_, CURLOPT_CUSTOMREQUEST, method);
        curl_easy_setopt(main_, CURLOPT_HTTPHEADER, headers);
        if (body) {
            curl_easy_setopt(main_, CURLOPT_POSTFIELDS, body->c_str());
            curl_easy_setopt(main_, CURLOPT_POSTFIELDSIZE, static_cast<long>(body->size()));
        }
        curl_easy_setopt(main_, CURLOPT_WRITEFUNCTION, append_to_string);
        curl_easy_setopt(main_, CURLOPT_WRITEDATA, &response);
        const CURLcode rc = curl_easy_perform(main_);
        last_result_ = rc;
        curl_slist_free_all(headers);
        if (rc != CURLE_OK) {
            error = session_.curl_error(rc);
            return false;
        }
        curl_easy_getinfo(main_, CURLINFO_RESPONSE_CODE, &status);
        return true;
    }

    WebDavOptions options_;
    Session session_;
    CURL* main_ = nullptr;  // for PROPFIND and the other one-shot requests
    bool connected_ = false;
    CURLcode last_result_ = CURLE_OK;  // of the last request on main_
    HostKeyProblem problem_;           // why the last connect() stopped at the certificate
};

} // namespace

std::unique_ptr<RemoteFs> make_webdav_fs(const WebDavOptions& options) {
    return std::make_unique<DavFs>(options);
}

} // namespace remote
