/*
 * SPDX-License-Identifier: MIT
 *
 * Command-line check of the WebDAV backend against a real server, without
 * the UI. Lists a folder, or downloads a file (into memory, discarded) and
 * reports the speed, optionally for several TLS cipher choices:
 *
 *   netshares-davcheck [options] <host[:port]> <user> <webdav path> [path]
 *   netshares-davcheck [options] <https://host/webdav/path/> <user> [path]
 *
 *   --http                  plain HTTP instead of HTTPS
 *   --tls13 a:b;c           TLS 1.3 cipher lists to try, separated by ';'
 *                           (default: NetShares' own, ChaCha20 first)
 *   --runs N                downloads per cipher list (default: 1)
 *   --mib N                 stop each download after N MiB (default: the whole file)
 *   --save FILE             also write the (last) download to FILE, to compare it
 *
 * The password comes from NETSHARES_PASSWORD, or from the file named by
 * NETSHARES_PASSWORD_FILE (default ~/.config/netshares-test/webdav-password),
 * so it never appears on the command line.
 */

#include "dav_protocol.h"
#include "remote_fs.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::vector<std::string> split(const std::string& text, char separator) {
    std::vector<std::string> parts;
    std::stringstream stream(text);
    for (std::string part; std::getline(stream, part, separator);) {
        parts.push_back(part);  // empty = the built-in list
    }
    return parts;
}

std::string read_password() {
    if (const char* env = std::getenv("NETSHARES_PASSWORD"); env && *env) {
        return env;
    }
    std::string path;
    if (const char* file = std::getenv("NETSHARES_PASSWORD_FILE"); file && *file) {
        path = file;
    } else if (const char* home = std::getenv("HOME")) {
        path = std::string(home) + "/.config/netshares-test/webdav-password";
    }
    std::ifstream in(path);
    std::string password;
    std::getline(in, password);
    return password;
}

int usage(const char* program) {
    std::fprintf(stderr,
                 "usage: %s [--http] [--tls13 a:b;c] [--runs N] [--mib N] [--save FILE]\n"
                 "          <host[:port]> <user> <webdav path> [path]\n"
                 "       %s [options] <https://host/webdav/path/> <user> [path]\n",
                 program, program);
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    bool tls = true;
    std::vector<std::string> tls13_lists{""};
    int runs = 1;
    uint64_t limit = 0;  // bytes; 0 = whole file
    std::string save_path;
    std::vector<std::string> positional;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "--http") {
            tls = false;
        } else if (arg == "--tls13" && has_value) {
            tls13_lists = split(argv[++i], ';');
        } else if (arg == "--mib" && has_value) {
            limit = static_cast<uint64_t>(std::atoll(argv[++i])) * 1024 * 1024;
        } else if (arg == "--save" && has_value) {
            save_path = argv[++i];
        } else if (arg == "--runs" && has_value) {
            runs = std::max(1, std::atoi(argv[++i]));
        } else if (arg.rfind("--", 0) == 0) {
            return usage(argv[0]);
        } else {
            positional.push_back(arg);
        }
    }
    if (positional.size() < 2 || tls13_lists.empty()) {
        return usage(argv[0]);
    }

    remote::ConnectParams params;
    params.protocol = remote::Protocol::WebDav;
    std::string host_port;
    std::string path;
    std::size_t next = 2;
    if (remote::split_dav_url(positional[0], params.tls, host_port, params.share)) {
        // A URL: host, scheme and WebDAV path in one.
    } else {
        if (positional.size() < 3) {
            return usage(argv[0]);
        }
        params.tls = tls;
        host_port = positional[0];
        params.share = positional[2];
        next = 3;
    }
    params.port = params.tls ? 443 : 80;
    if (const auto colon = host_port.rfind(':'); colon != std::string::npos && host_port.find(':') == colon) {
        params.port = static_cast<uint16_t>(std::atoi(host_port.c_str() + colon + 1));
        host_port.resize(colon);
    }
    params.host = host_port;
    params.username = positional[1];
    params.password = read_password();
    path = positional.size() > next ? positional[next] : "";

    std::string error;
    {
        auto fs = remote::make_webdav_fs();
        const auto start = std::chrono::steady_clock::now();
        if (!fs->connect(params, error)) {
            std::fprintf(stderr, "error: %s\n", error.c_str());
            return 1;
        }
        const double connect_seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::fprintf(stderr, "connected in %.2f s\n", connect_seconds);
        remote::Entry entry;
        bool exists = true;
        if (!path.empty() && !fs->stat(path, entry, exists, error)) {
            std::fprintf(stderr, "error: %s\n", error.c_str());
            return 1;
        }
        if (!exists) {
            std::fprintf(stderr, "error: not found: %s\n", path.c_str());
            return 1;
        }
        if (path.empty() || entry.is_dir) {
            std::vector<remote::Entry> entries;
            const auto list_start = std::chrono::steady_clock::now();
            if (!fs->list_dir(path, entries, error)) {
                std::fprintf(stderr, "error: %s\n", error.c_str());
                return 1;
            }
            const double list_seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - list_start).count();
            for (const auto& e : entries) {
                std::printf("%s %12llu %11lld  %s\n", e.is_dir ? "d" : "-", static_cast<unsigned long long>(e.size),
                            static_cast<long long>(e.modified), e.name.c_str());
            }
            const uint64_t free = fs->free_space(path);
            std::fprintf(stderr, "%zu entries, listed in %.2f s; free space: %s\n", entries.size(), list_seconds,
                         free > 0 ? (std::to_string(free / (1024 * 1024)) + " MiB").c_str() : "unknown");
            return 0;
        }
    }

    // A file: time downloads.
    std::printf("%-44s %10s %9s\n", "TLS 1.3 ciphers", "MiB", "MiB/s");
    for (const auto& ciphers : tls13_lists) {
        for (int run = 0; run < runs; ++run) {
            remote::WebDavOptions options;
            options.tls13_ciphers = ciphers;
            auto fs = remote::make_webdav_fs(options);
            if (!fs->connect(params, error)) {
                std::fprintf(stderr, "error (%s): %s\n", ciphers.c_str(), error.c_str());
                break;
            }
            auto reader = fs->open_read(path, error);
            if (!reader) {
                std::fprintf(stderr, "error: %s\n", error.c_str());
                return 1;
            }
            std::vector<uint8_t> buffer(reader->preferred_chunk());
            std::ofstream save;
            if (!save_path.empty()) {
                save.open(save_path, std::ios::binary | std::ios::trunc);
            }
            uint64_t offset = 0;
            const auto start = std::chrono::steady_clock::now();
            for (;;) {
                const int64_t n = reader->read(buffer.data(), buffer.size(), offset, error);
                if (n < 0) {
                    std::fprintf(stderr, "error after %llu bytes: %s\n", static_cast<unsigned long long>(offset),
                                 error.c_str());
                    return 1;
                }
                if (n == 0) {
                    break;
                }
                if (save.is_open()) {
                    save.write(reinterpret_cast<const char*>(buffer.data()), n);
                }
                offset += static_cast<uint64_t>(n);
                if (limit > 0 && offset >= limit) {
                    break;
                }
            }
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            const double mib = static_cast<double>(offset) / (1024.0 * 1024.0);
            std::printf("%-44s %10.1f %9.2f\n", ciphers.empty() ? "(default: ChaCha20 first)" : ciphers.c_str(), mib,
                        seconds > 0 ? mib / seconds : 0.0);
            std::fflush(stdout);
        }
    }
    return 0;
}
