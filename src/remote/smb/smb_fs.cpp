/*
 * SPDX-License-Identifier: MIT
 *
 * RemoteFs over SMB 2/3 using libsmb2 (LGPL-2.1, linked dynamically).
 */

#include "remote_fs.h"

#include "error_text.h"

#include <fcntl.h>
#include <poll.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <string>

extern "C" {
#include <smb2/smb2.h>
#include <smb2/libsmb2.h>
#include <smb2/libsmb2-raw.h>
#include <smb2/libsmb2-dcerpc-srvsvc.h>
}

namespace remote {
namespace {

// Per request. libsmb2 checks it while servicing the connection.
constexpr int kTimeoutSeconds = 15;

// libsmb2's `enum smb2_sec` is only in its private header; the public header
// documents the names. Value 1 is SMB2_SEC_NTLMSSP. Debian builds libsmb2
// with Kerberos and the default tries Kerberos first, which fails on home
// servers and NAS boxes (user/password logins), so ask for NTLM explicitly.
constexpr int kSecNtlmssp = 1;

constexpr uint32_t kShareTypeMask = 0x0FFFFFFF;  // strip the TEMPORARY / HIDDEN bits

std::string server_address(const ConnectParams& params) {
    if (params.port == 445) {
        return params.host;
    }
    return params.host + ":" + std::to_string(params.port);
}

void configure(smb2_context* ctx, const ConnectParams& params) {
    smb2_set_timeout(ctx, kTimeoutSeconds);
    smb2_set_security_mode(ctx, SMB2_NEGOTIATE_SIGNING_ENABLED);
    smb2_set_authentication(ctx, kSecNtlmssp);
    if (params.guest) {
        // Samba ("map to guest") and most NAS map an unknown user with no
        // password to the guest account.
        smb2_set_user(ctx, "guest");
        smb2_set_password(ctx, "");
        // libsmb2 6.2 signs the tree connect of a guest session on SMB 3.1.1
        // although a guest session has no signing key, so the server rejects
        // it (ACCESS_DENIED). Up to SMB 3.0.2 guest works; still SMB 3.
        smb2_set_version(ctx, SMB2_VERSION_0302);
    } else {
        smb2_set_user(ctx, params.username.c_str());
        smb2_set_password(ctx, params.password.c_str());
        if (!params.domain.empty()) {
            smb2_set_domain(ctx, params.domain.c_str());
        }
    }
}

std::string error_for(smb2_context* ctx, int rc, const ConnectParams& params) {
    const std::string detail = smb2_get_error(ctx) ? smb2_get_error(ctx) : "";
    return describe_error(nt_status_from_text(detail), rc, detail, params.host);
}

// Opens a context connected to `share`. Returns nullptr and sets `error` on failure.
smb2_context* open_context(const ConnectParams& params, const std::string& share, std::string& error) {
    smb2_context* ctx = smb2_init_context();
    if (!ctx) {
        error = "Out of memory";
        return nullptr;
    }
    configure(ctx, params);
    const char* user = params.guest ? "guest" : params.username.c_str();
    const int rc = smb2_connect_share(ctx, server_address(params).c_str(), share.c_str(), user);
    if (rc < 0) {
        error = error_for(ctx, rc, params);
        smb2_destroy_context(ctx);
        return nullptr;
    }
    return ctx;
}

struct ShareEnumState {
    bool done = false;
    int status = 0;
    std::vector<ShareInfo>* shares = nullptr;
};

void share_enum_cb(smb2_context* ctx, int status, void* command_data, void* private_data) {
    auto* state = static_cast<ShareEnumState*>(private_data);
    state->done = true;
    state->status = status;
    if (status < 0 || !command_data) {
        return;
    }
    auto* rep = static_cast<srvsvc_NetrShareEnum_rep*>(command_data);
    const auto& level1 = rep->ses.ShareInfo.Level1;
    if (level1.Buffer) {
        for (uint32_t i = 0; i < level1.EntriesRead; ++i) {
            const auto& info = level1.Buffer->share_info_1[i];
            const char* name = info.netname.utf8;
            if (!name || (info.type & kShareTypeMask) != SHARE_TYPE_DISKTREE) {
                continue;  // printers, IPC$, devices
            }
            // Names ending in '$' are hidden administrative shares (C$, ADMIN$).
            const std::string share_name = name;
            if (share_name.empty() || share_name.back() == '$') {
                continue;
            }
            state->shares->push_back({share_name, info.remark.utf8 ? info.remark.utf8 : ""});
        }
    }
    smb2_free_data(ctx, rep);
}

// Runs libsmb2's event loop until `done` is set. libsmb2 expects
// smb2_service() at least once a second so it can time requests out.
int run_until(smb2_context* ctx, const bool& done) {
    while (!done) {
        pollfd pfd{};
        pfd.fd = smb2_get_fd(ctx);
        pfd.events = static_cast<short>(smb2_which_events(ctx));
        const int ready = ::poll(&pfd, 1, 1000);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -errno;
        }
        if (smb2_service(ctx, ready == 0 ? 0 : pfd.revents) < 0) {
            return -EIO;
        }
    }
    return 0;
}

class SmbReader final : public RemoteReader {
public:
    SmbReader(smb2_context* ctx, smb2fh* fh, const ConnectParams& params) : ctx_(ctx), fh_(fh), params_(params) {}
    ~SmbReader() override {
        if (fh_) {
            smb2_close(ctx_, fh_);
        }
    }

    int64_t read(uint8_t* buffer, std::size_t size, uint64_t offset, std::string& error) override {
        const auto count = static_cast<uint32_t>(std::min<std::size_t>(size, preferred_chunk()));
        const int rc = smb2_pread(ctx_, fh_, buffer, count, offset);
        if (rc < 0) {
            error = error_for(ctx_, rc, params_);
            return -1;
        }
        return rc;
    }

    std::size_t preferred_chunk() const override {
        const uint32_t max = smb2_get_max_read_size(ctx_);
        // Servers usually allow 1-8 MB; cap it to keep memory use small.
        return std::clamp<std::size_t>(max, 64 * 1024, 1024 * 1024);
    }

private:
    smb2_context* ctx_;
    smb2fh* fh_;
    ConnectParams params_;
};

class SmbWriter final : public RemoteWriter {
public:
    SmbWriter(smb2_context* ctx, smb2fh* fh, const ConnectParams& params) : ctx_(ctx), fh_(fh), params_(params) {}
    ~SmbWriter() override {
        if (fh_) {
            smb2_close(ctx_, fh_);
        }
    }

    bool write(const uint8_t* data, std::size_t size, uint64_t offset, std::string& error) override {
        std::size_t done = 0;
        while (done < size) {
            const auto count = static_cast<uint32_t>(std::min<std::size_t>(size - done, preferred_chunk()));
            const int rc = smb2_pwrite(ctx_, fh_, data + done, count, offset + done);
            if (rc < 0) {
                error = error_for(ctx_, rc, params_);
                return false;
            }
            if (rc == 0) {
                error = "The server stopped accepting data";
                return false;
            }
            done += static_cast<std::size_t>(rc);
        }
        return true;
    }

    bool finish(std::string& error) override {
        const int rc = smb2_close(ctx_, fh_);
        fh_ = nullptr;
        if (rc < 0) {
            error = error_for(ctx_, rc, params_);
            return false;
        }
        return true;
    }

    std::size_t preferred_chunk() const override {
        return std::clamp<std::size_t>(smb2_get_max_write_size(ctx_), 64 * 1024, 1024 * 1024);
    }

private:
    smb2_context* ctx_;
    smb2fh* fh_;
    ConnectParams params_;
};

bool is_not_found(smb2_context* ctx, int rc) {
    if (rc == -ENOENT) {
        return true;
    }
    const char* detail = smb2_get_error(ctx);
    const uint32_t status = nt_status_from_text(detail ? detail : "");
    return status == 0xC0000034 /* OBJECT_NAME_NOT_FOUND */ || status == 0xC000003A /* OBJECT_PATH_NOT_FOUND */;
}

class SmbFs final : public RemoteFs {
public:
    ~SmbFs() override { disconnect(); }

    Protocol protocol() const override { return Protocol::Smb; }

    bool list_shares(const ConnectParams& params, std::vector<ShareInfo>& shares, std::string& error) override {
        shares.clear();
        smb2_context* ctx = open_context(params, "IPC$", error);
        if (!ctx) {
            return false;
        }

        ShareEnumState state;
        state.shares = &shares;
        int rc = smb2_share_enum_async(ctx, SHARE_INFO_1, share_enum_cb, &state);
        if (rc == 0) {
            rc = run_until(ctx, state.done);
        }
        if (rc == 0 && state.status < 0) {
            rc = state.status;
        }
        if (rc < 0) {
            error = error_for(ctx, rc, params);
        }
        smb2_disconnect_share(ctx);
        smb2_destroy_context(ctx);
        return rc == 0;
    }

    bool connect(const ConnectParams& params, std::string& error) override {
        disconnect();
        ctx_ = open_context(params, params.share, error);
        params_ = params;
        return ctx_ != nullptr;
    }

    void disconnect() override {
        if (ctx_) {
            smb2_disconnect_share(ctx_);
            smb2_destroy_context(ctx_);
            ctx_ = nullptr;
        }
    }

    bool connected() const override { return ctx_ != nullptr; }
    bool connected_to(const ConnectParams& params) const override { return ctx_ && params_ == params; }

    bool list_dir(const std::string& path, std::vector<Entry>& entries, std::string& error) override {
        entries.clear();
        if (!ctx_) {
            error = "Not connected";
            return false;
        }
        smb2dir* dir = smb2_opendir(ctx_, path.c_str());
        if (!dir) {
            error = error_for(ctx_, -ENOENT, params_);
            return false;
        }
        while (const smb2dirent* ent = smb2_readdir(ctx_, dir)) {
            if (!ent->name || std::strcmp(ent->name, ".") == 0 || std::strcmp(ent->name, "..") == 0) {
                continue;
            }
            Entry entry;
            entry.name = ent->name;
            entry.is_dir = ent->st.smb2_type == SMB2_TYPE_DIRECTORY;
            entry.size = ent->st.smb2_size;
            entry.modified = static_cast<int64_t>(ent->st.smb2_mtime);
            entries.push_back(std::move(entry));
        }
        smb2_closedir(ctx_, dir);
        return true;
    }

    std::unique_ptr<RemoteReader> open_read(const std::string& path, std::string& error) override {
        if (!ctx_) {
            error = "Not connected";
            return nullptr;
        }
        smb2fh* fh = smb2_open(ctx_, path.c_str(), O_RDONLY);
        if (!fh) {
            error = error_for(ctx_, -ENOENT, params_);
            return nullptr;
        }
        return std::make_unique<SmbReader>(ctx_, fh, params_);
    }

    std::unique_ptr<RemoteWriter> open_write(const std::string& path, std::string& error) override {
        if (!ctx_) {
            error = "Not connected";
            return nullptr;
        }
        // libsmb2 has no O_TRUNC: create or open, then truncate.
        smb2fh* fh = smb2_open(ctx_, path.c_str(), O_WRONLY | O_CREAT);
        if (!fh) {
            error = error_for(ctx_, -EACCES, params_);
            return nullptr;
        }
        const int rc = smb2_ftruncate(ctx_, fh, 0);
        if (rc < 0) {
            error = error_for(ctx_, rc, params_);
            smb2_close(ctx_, fh);
            return nullptr;
        }
        return std::make_unique<SmbWriter>(ctx_, fh, params_);
    }

    bool stat(const std::string& path, Entry& entry, bool& exists, std::string& error) override {
        exists = false;
        if (!ctx_) {
            error = "Not connected";
            return false;
        }
        smb2_stat_64 st{};
        const int rc = smb2_stat(ctx_, path.c_str(), &st);
        if (rc < 0) {
            if (is_not_found(ctx_, rc)) {
                return true;
            }
            error = error_for(ctx_, rc, params_);
            return false;
        }
        exists = true;
        const auto slash = path.rfind('/');
        entry.name = slash == std::string::npos ? path : path.substr(slash + 1);
        entry.is_dir = st.smb2_type == SMB2_TYPE_DIRECTORY;
        entry.size = st.smb2_size;
        entry.modified = static_cast<int64_t>(st.smb2_mtime);
        return true;
    }

    bool make_dir(const std::string& path, std::string& error) override {
        if (!ctx_) {
            error = "Not connected";
            return false;
        }
        const int rc = smb2_mkdir(ctx_, path.c_str());
        if (rc >= 0) {
            return true;
        }
        const std::string mkdir_error = error_for(ctx_, rc, params_);
        // Already there is fine, if it is a folder.
        Entry entry;
        bool exists = false;
        std::string stat_error;
        if (stat(path, entry, exists, stat_error) && exists && entry.is_dir) {
            return true;
        }
        error = mkdir_error;
        return false;
    }

    bool rename(const std::string& from, const std::string& to, std::string& error) override {
        return ctx_ ? result_of(smb2_rename(ctx_, from.c_str(), to.c_str()), error) : not_connected(error);
    }

    bool remove_file(const std::string& path, std::string& error) override {
        return ctx_ ? result_of(smb2_unlink(ctx_, path.c_str()), error) : not_connected(error);
    }

    bool remove_dir(const std::string& path, std::string& error) override {
        return ctx_ ? result_of(smb2_rmdir(ctx_, path.c_str()), error) : not_connected(error);
    }

    uint64_t free_space(const std::string& path) override {
        if (!ctx_) {
            return 0;
        }
        struct smb2_statvfs vfs {};
        if (smb2_statvfs(ctx_, path.c_str(), &vfs) < 0) {
            return 0;
        }
        const uint64_t block = vfs.f_frsize ? vfs.f_frsize : vfs.f_bsize;
        return vfs.f_bavail * block;
    }

private:
    static bool not_connected(std::string& error) {
        error = "Not connected";
        return false;
    }

    bool result_of(int rc, std::string& error) {
        if (rc < 0) {
            error = error_for(ctx_, rc, params_);
            return false;
        }
        return true;
    }

    smb2_context* ctx_ = nullptr;
    ConnectParams params_;
};

} // namespace

std::unique_ptr<RemoteFs> make_smb_fs() {
    return std::make_unique<SmbFs>();
}

} // namespace remote
