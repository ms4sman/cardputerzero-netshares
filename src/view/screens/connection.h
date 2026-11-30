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

inline remote::Protocol protocol_of(const model::ServerConfig& server) {
    switch (server.type) {
        case model::ServerType::Sftp: return remote::Protocol::Sftp;
        case model::ServerType::WebDav: return remote::Protocol::WebDav;
        case model::ServerType::Smb:
        default: return remote::Protocol::Smb;
    }
}

inline remote::ConnectParams connect_params(const model::ServerConfig& server, const std::string& share = {}) {
    remote::ConnectParams params;
    params.protocol = protocol_of(server);
    model::split_host_port(server.host, params.host, params.port, model::default_port(server));
    params.share = share.empty() ? server.share : share;
    params.username = server.username;
    params.password = server.password;
    switch (server.type) {
        case model::ServerType::Sftp:
            params.host_key = server.accepted_host_key;
            params.key_file = server.key_file;
            break;
        case model::ServerType::WebDav:
            params.host_key = server.accepted_host_key;  // a certificate's fingerprint
            params.tls = server.tls;
            break;
        case model::ServerType::Smb:
        default:
            params.domain = server.domain;
            params.guest = server.guest;
            break;
    }
    return params;
}

// Worker thread: makes sure `fs` is connected with `params`.
inline bool ensure_connected(remote::RemoteFs& fs, const remote::ConnectParams& params, std::string& error) {
    return fs.connected_to(params) || fs.connect(params, error);
}

} // namespace screen
