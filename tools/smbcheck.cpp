/*
 * SPDX-License-Identifier: MIT
 *
 * Command-line check of the SMB backend against a real server, without the UI:
 *
 *   netshares-smbcheck <host[:port]> [share] [user] [password]
 *
 * Without a share it lists the server's shares; with one it lists the share's
 * top folder. No user means guest. The password can also come from the
 * NETSHARES_PASSWORD environment variable, to keep it out of shell history.
 */

#include "remote_fs.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <host[:port]> [share] [user] [password]\n", argv[0]);
        return 2;
    }

    remote::ConnectParams params;
    std::string host_text = argv[1];
    const auto colon = host_text.rfind(':');
    if (colon != std::string::npos && host_text.find(':') == colon) {
        params.port = static_cast<uint16_t>(std::atoi(host_text.c_str() + colon + 1));
        host_text.resize(colon);
    }
    params.host = host_text;
    params.share = argc > 2 ? argv[2] : "";
    params.username = argc > 3 ? argv[3] : "";
    params.guest = params.username.empty();
    if (argc > 4) {
        params.password = argv[4];
    } else if (const char* env = std::getenv("NETSHARES_PASSWORD")) {
        params.password = env;
    }

    auto fs = remote::make_smb_fs();
    std::string error;

    if (params.share.empty()) {
        std::vector<remote::ShareInfo> shares;
        if (!fs->list_shares(params, shares, error)) {
            std::fprintf(stderr, "error: %s\n", error.c_str());
            return 1;
        }
        for (const auto& share : shares) {
            std::printf("%-24s %s\n", share.name.c_str(), share.comment.c_str());
        }
        return 0;
    }

    if (!fs->connect(params, error)) {
        std::fprintf(stderr, "error: %s\n", error.c_str());
        return 1;
    }
    std::vector<remote::Entry> entries;
    if (!fs->list_dir("", entries, error)) {
        std::fprintf(stderr, "error: %s\n", error.c_str());
        return 1;
    }
    for (const auto& entry : entries) {
        std::printf("%s %12llu  %s\n", entry.is_dir ? "d" : "-",
                    static_cast<unsigned long long>(entry.size), entry.name.c_str());
    }
    return 0;
}
