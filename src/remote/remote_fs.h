/*
 * SPDX-License-Identifier: MIT
 *
 * Protocol-independent access to a remote file server. The UI only talks to
 * this interface; SMB (libsmb2) is one backend, and SFTP/WebDAV/NFS/FTP can
 * be added as others.
 *
 * Every call blocks on the network, so only call these from the worker
 * thread (see worker.h), never from the LVGL thread.
 */

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace remote {

struct ConnectParams {
    std::string host;       // name or IP
    uint16_t port = 445;
    std::string share;      // empty: server only (e.g. to list shares)
    std::string username;
    std::string password;
    std::string domain;
    bool guest = false;

    bool operator==(const ConnectParams& other) const {
        return host == other.host && port == other.port && share == other.share && username == other.username &&
               password == other.password && domain == other.domain && guest == other.guest;
    }
    bool operator!=(const ConnectParams& other) const { return !(*this == other); }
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

class RemoteFs {
public:
    virtual ~RemoteFs() = default;

    // Lists the disk shares a user can see on a server. Opens and closes its
    // own connection; doesn't affect connect()/disconnect().
    virtual bool list_shares(const ConnectParams& params, std::vector<ShareInfo>& shares, std::string& error) = 0;

    // Connects to params.share. Replaces any existing connection.
    virtual bool connect(const ConnectParams& params, std::string& error) = 0;
    virtual void disconnect() = 0;
    virtual bool connected() const = 0;
    // True if connected with exactly these parameters (same server, share
    // and login), so the connection can be reused.
    virtual bool connected_to(const ConnectParams& params) const = 0;

    // Paths are relative to the share root, '/'-separated, "" for the root.
    virtual bool list_dir(const std::string& path, std::vector<Entry>& entries, std::string& error) = 0;
};

std::unique_ptr<RemoteFs> make_smb_fs();

} // namespace remote
