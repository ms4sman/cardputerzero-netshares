/*
 * SPDX-License-Identifier: MIT
 *
 * One RemoteFs over several backends. The worker owns a single RemoteFs;
 * this one picks the backend on connect() from ConnectParams::protocol and
 * sends every later call to it, so screens never need to know which
 * protocol a server uses. Connecting with one backend drops the others'
 * connection: the app has one connection at a time.
 */

#include "remote_fs.h"

namespace remote {
namespace {

class RoutingFs final : public RemoteFs {
public:
    RoutingFs(std::unique_ptr<RemoteFs> smb, std::unique_ptr<RemoteFs> sftp, std::unique_ptr<RemoteFs> webdav)
        : smb_(std::move(smb)), sftp_(std::move(sftp)), webdav_(std::move(webdav)) {}

    Protocol protocol() const override { return current_; }

    bool list_shares(const ConnectParams& params, std::vector<ShareInfo>& shares, std::string& error) override {
        return backend(params.protocol).list_shares(params, shares, error);
    }

    bool connect(const ConnectParams& params, std::string& error) override {
        // One connection at a time: drop the other backends'.
        for (RemoteFs* fs : {smb_.get(), sftp_.get(), webdav_.get()}) {
            if (fs && fs != &backend(params.protocol)) {
                fs->disconnect();
            }
        }
        current_ = params.protocol;
        return active().connect(params, error);
    }

    void disconnect() override {
        for (RemoteFs* fs : {smb_.get(), sftp_.get(), webdav_.get()}) {
            if (fs) {
                fs->disconnect();
            }
        }
    }

    HostKeyProblem host_key_problem() const override { return active().host_key_problem(); }

    bool connected() const override { return active().connected(); }
    bool connected_to(const ConnectParams& params) const override {
        return params.protocol == current_ && active().connected_to(params);
    }

    bool list_dir(const std::string& path, std::vector<Entry>& entries, std::string& error) override {
        return active().list_dir(path, entries, error);
    }
    std::unique_ptr<RemoteReader> open_read(const std::string& path, std::string& error) override {
        return active().open_read(path, error);
    }
    std::unique_ptr<RemoteWriter> open_write(const std::string& path, std::string& error) override {
        return active().open_write(path, error);
    }
    std::unique_ptr<RemoteWriter> open_write_sized(const std::string& path, uint64_t size,
                                                   std::string& error) override {
        return active().open_write_sized(path, size, error);
    }
    bool stat(const std::string& path, Entry& entry, bool& exists, std::string& error) override {
        return active().stat(path, entry, exists, error);
    }
    bool make_dir(const std::string& path, std::string& error) override { return active().make_dir(path, error); }
    bool rename(const std::string& from, const std::string& to, std::string& error) override {
        return active().rename(from, to, error);
    }
    bool remove_file(const std::string& path, std::string& error) override {
        return active().remove_file(path, error);
    }
    bool remove_dir(const std::string& path, std::string& error) override { return active().remove_dir(path, error); }
    uint64_t free_space(const std::string& path) override { return active().free_space(path); }

private:
    // Without a WebDAV backend (in tests), WebDAV calls go to SMB, which
    // fails them: it has no such connection.
    RemoteFs& backend(Protocol protocol) const {
        switch (protocol) {
            case Protocol::Sftp: return *sftp_;
            case Protocol::WebDav: return webdav_ ? *webdav_ : *smb_;
            case Protocol::Smb:
            default: return *smb_;
        }
    }
    RemoteFs& active() const { return backend(current_); }

    std::unique_ptr<RemoteFs> smb_;
    std::unique_ptr<RemoteFs> sftp_;
    std::unique_ptr<RemoteFs> webdav_;
    Protocol current_{Protocol::Smb};
};

} // namespace

std::unique_ptr<RemoteFs> make_routing_fs(std::unique_ptr<RemoteFs> smb, std::unique_ptr<RemoteFs> sftp,
                                          std::unique_ptr<RemoteFs> webdav) {
    return std::make_unique<RoutingFs>(std::move(smb), std::move(sftp), std::move(webdav));
}

std::unique_ptr<RemoteFs> make_remote_fs(const SftpOptions& sftp_options, const WebDavOptions& webdav_options) {
    return make_routing_fs(make_smb_fs(), make_sftp_fs(sftp_options), make_webdav_fs(webdav_options));
}

} // namespace remote
