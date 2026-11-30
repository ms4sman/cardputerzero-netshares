/*
 * SPDX-License-Identifier: MIT
 *
 * Builds RemoteFs connection parameters from a saved server.
 */

#pragma once

#include "remote_fs.h"
#include "server_config.h"

#include <string>

namespace screen {

inline remote::ConnectParams connect_params(const model::ServerConfig& server, const std::string& share = {}) {
    remote::ConnectParams params;
    params.protocol = server.is_sftp() ? remote::Protocol::Sftp : remote::Protocol::Smb;
    model::split_host_port(server.host, params.host, params.port, model::default_port(server.type));
    params.share = share.empty() ? server.share : share;
    params.username = server.username;
    params.password = server.password;
    if (server.is_sftp()) {
        params.host_key = server.accepted_host_key;
        params.key_file = server.key_file;
    } else {
        params.domain = server.domain;
        params.guest = server.guest;
    }
    return params;
}

// Worker thread: makes sure `fs` is connected with `params`.
inline bool ensure_connected(remote::RemoteFs& fs, const remote::ConnectParams& params, std::string& error) {
    return fs.connected_to(params) || fs.connect(params, error);
}

} // namespace screen
