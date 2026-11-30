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
 * Downloads stream: one GET per file, driven step by step through libcurl's
 * multi interface from read(), so no extra thread is needed. The download
 * engine reads in order, which is all a stream can do.
 *
 * Phase 1 (docs/WEBDAV.md): connect, list, stat, free space and downloads.
 * Uploads and file management come in phase 2.
 */

#include "dav_protocol.h"
#include "error_text.h"
#include "remote_fs.h"

#include <curl/curl.h>

#include <algorithm>
#include <cstring>
#include <mutex>

namespace remote {
namespace {

constexpr long kConnectTimeoutSeconds = 10;
constexpr long kStallSeconds = 30;  // give up when nothing arrives for this long
constexpr std::size_t kChunk = 256 * 1024;
constexpr std::size_t kMaxBuffered = 4 * 1024 * 1024;  // per download, before pausing the stream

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

// What every request of a session shares.
struct Session {
    ConnectParams params;
    std::string base;  // "https://cloud.example.com:8443"
    std::string root;  // decoded, normalized: "/remote.php/dav/files/me"
    CURLSH* share = nullptr;
    WebDavOptions options;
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

    std::string full_path(const std::string& path) const {
        return href_path(root + "/" + path);
    }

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

// --- Downloads ------------------------------------------------------------------

class DavReader final : public RemoteReader {
public:
    DavReader(Session& session, const std::string& url) : session_(session) {
        easy_ = curl_easy_init();
        multi_ = curl_multi_init();
        session_.configure(easy_);
        curl_easy_setopt(easy_, CURLOPT_URL, url.c_str());
        curl_easy_setopt(easy_, CURLOPT_HTTPGET, 1L);
        curl_easy_setopt(easy_, CURLOPT_WRITEFUNCTION, write_cb);
        curl_easy_setopt(easy_, CURLOPT_WRITEDATA, this);
        curl_multi_add_handle(multi_, easy_);
    }

    ~DavReader() override {
        curl_multi_remove_handle(multi_, easy_);
        curl_easy_cleanup(easy_);
        curl_multi_cleanup(multi_);
    }

    bool ok() const { return easy_ && multi_; }

    int64_t read(uint8_t* buffer, std::size_t size, uint64_t offset, std::string& error) override {
        if (offset != position_) {
            error = "Internal error: WebDAV downloads must be read in order";
            return -1;
        }
        while (available() < size && !done_ && http_status_ == 0) {
            if (paused_) {
                paused_ = false;
                curl_easy_pause(easy_, CURLPAUSE_CONT);
            }
            pump();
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
    std::size_t available() const { return buffered_.size() - read_at_; }

    static std::size_t write_cb(char* data, std::size_t size, std::size_t count, void* user) {
        return static_cast<DavReader*>(user)->on_data(data, size * count);
    }

    std::size_t on_data(const char* data, std::size_t length) {
        if (!checked_status_) {
            long status = 0;
            curl_easy_getinfo(easy_, CURLINFO_RESPONSE_CODE, &status);
            checked_status_ = true;
            if (status != 200) {
                http_status_ = status;  // the body is an error page: not the file
            }
        }
        if (http_status_ != 0) {
            return length;
        }
        if (available() + length > kMaxBuffered) {
            paused_ = true;
            return CURL_WRITEFUNC_PAUSE;  // curl hands the same data over again after unpausing
        }
        buffered_.append(data, length);
        return length;
    }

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
        if (done_ && result_ == CURLE_OK && !checked_status_) {
            // An empty file never calls write_cb: check the status here.
            long status = 0;
            curl_easy_getinfo(easy_, CURLINFO_RESPONSE_CODE, &status);
            checked_status_ = true;
            if (status != 200) {
                http_status_ = status;
            }
        }
        if (!done_ && running > 0) {
            curl_multi_poll(multi_, nullptr, 0, 1000, nullptr);
        }
    }

    Session& session_;
    CURL* easy_ = nullptr;
    CURLM* multi_ = nullptr;
    std::string buffered_;
    std::size_t read_at_ = 0;
    uint64_t position_ = 0;
    bool paused_ = false;
    bool done_ = false;
    bool checked_status_ = false;
    long http_status_ = 0;  // non-zero: the server refused (e.g. 404)
    CURLcode result_ = CURLE_OK;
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

        // One PROPFIND on the folder checks the address, the login and the
        // certificate together.
        std::vector<DavResource> resources;
        long status = 0;
        if (!propfind(session_.url("", true), 0, resources, status, error)) {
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

    void disconnect() override {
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
        if (!reader->ok()) {
            error = "Out of memory";
            return nullptr;
        }
        return reader;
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

    bool make_dir(const std::string&, std::string& error) override { return not_yet(error); }
    bool rename(const std::string&, const std::string&, std::string& error) override { return not_yet(error); }
    bool remove_file(const std::string&, std::string& error) override { return not_yet(error); }
    bool remove_dir(const std::string&, std::string& error) override { return not_yet(error); }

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
    static constexpr const char* kNotYet = "Not supported for WebDAV servers yet";

    static bool not_yet(std::string& error) {
        error = kNotYet;
        return false;
    }

    bool require_connection(std::string& error) const {
        if (!connected_) {
            error = "Not connected";
            return false;
        }
        return true;
    }

    // Sends a PROPFIND and parses the 207 answer. On an HTTP error, `status`
    // is set and `error` describes it.
    bool propfind(const std::string& url, int depth, std::vector<DavResource>& resources, long& status,
                  std::string& error) {
        resources.clear();
        status = 0;
        std::string response;
        const std::string body = propfind_body();
        curl_easy_reset(main_);
        session_.configure(main_);
        session_.error_text[0] = '\0';
        curl_slist* headers = nullptr;
        headers = curl_slist_append(headers, depth == 0 ? "Depth: 0" : "Depth: 1");
        headers = curl_slist_append(headers, "Content-Type: application/xml; charset=utf-8");
        curl_easy_setopt(main_, CURLOPT_URL, url.c_str());
        curl_easy_setopt(main_, CURLOPT_CUSTOMREQUEST, "PROPFIND");
        curl_easy_setopt(main_, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(main_, CURLOPT_POSTFIELDS, body.c_str());
        curl_easy_setopt(main_, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
        curl_easy_setopt(main_, CURLOPT_WRITEFUNCTION, append_to_string);
        curl_easy_setopt(main_, CURLOPT_WRITEDATA, &response);
        const CURLcode rc = curl_easy_perform(main_);
        curl_slist_free_all(headers);
        if (rc != CURLE_OK) {
            error = session_.curl_error(rc);
            return false;
        }
        curl_easy_getinfo(main_, CURLINFO_RESPONSE_CODE, &status);
        if (status != 207) {
            error = describe_http_status(status, session_.params.host);
            return false;
        }
        return parse_multistatus(response, resources, error);
    }

    WebDavOptions options_;
    Session session_;
    CURL* main_ = nullptr;  // for PROPFIND and the other one-shot requests
    bool connected_ = false;
};

} // namespace

std::unique_ptr<RemoteFs> make_webdav_fs(const WebDavOptions& options) {
    return std::make_unique<DavFs>(options);
}

} // namespace remote
