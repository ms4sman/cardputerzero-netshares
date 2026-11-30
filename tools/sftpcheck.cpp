/*
 * SPDX-License-Identifier: MIT
 *
 * Command-line check of the SFTP backend against a real server, without the
 * UI. Lists a folder, or downloads a file (into memory, discarded) and
 * reports the speed, optionally for several ciphers and read-ahead depths:
 *
 *   netshares-sftpcheck [options] <host[:port]> <user> [path]
 *
 *   --host-key SHA256:...   the server's expected key (or NETSHARES_SFTP_HOST_KEY);
 *                           without it the tool prints the key and stops
 *   --ciphers a,b;c         cipher lists to try, separated by ';' (default: libssh's)
 *   --windows 1,4,16        read-ahead depths to try (default: 16)
 *   --runs N                downloads per combination (default: 1)
 *   --mib N                 stop each download after N MiB (default: the whole file)
 *   --key PATH              log in with this private key; the password is then
 *                           its passphrase (empty for a key without one)
 *
 * The password comes from NETSHARES_PASSWORD, or from the file named by
 * NETSHARES_PASSWORD_FILE (default ~/.config/netshares-test/sftp-password),
 * so it never appears on the command line.
 */

#include "remote_fs.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::vector<std::string> split(const std::string& text, char separator) {
    std::vector<std::string> parts;
    std::stringstream stream(text);
    for (std::string part; std::getline(stream, part, separator);) {
        if (!part.empty()) {
            parts.push_back(part);
        }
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
        path = std::string(home) + "/.config/netshares-test/sftp-password";
    }
    std::ifstream in(path);
    std::string password;
    std::getline(in, password);
    return password;
}

int usage(const char* program) {
    std::fprintf(stderr,
                 "usage: %s [--host-key SHA256:...] [--ciphers a,b;c] [--windows 1,4,16] [--runs N]\n"
                 "          [--key PATH] <host[:port]> <user> [path]\n",
                 program);
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    std::string host_key;
    if (const char* env = std::getenv("NETSHARES_SFTP_HOST_KEY")) {
        host_key = env;
    }
    std::vector<std::string> cipher_lists{""};
    std::vector<std::size_t> windows{16};
    int runs = 1;
    uint64_t limit = 0;  // bytes; 0 = whole file
    std::string key_file;
    std::vector<std::string> positional;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "--host-key" && has_value) {
            host_key = argv[++i];
        } else if (arg == "--ciphers" && has_value) {
            cipher_lists = split(argv[++i], ';');
        } else if (arg == "--windows" && has_value) {
            windows.clear();
            for (const auto& w : split(argv[++i], ',')) {
                windows.push_back(static_cast<std::size_t>(std::atoi(w.c_str())));
            }
        } else if (arg == "--key" && has_value) {
            key_file = argv[++i];
        } else if (arg == "--mib" && has_value) {
            limit = static_cast<uint64_t>(std::atoll(argv[++i])) * 1024 * 1024;
        } else if (arg == "--runs" && has_value) {
            runs = std::max(1, std::atoi(argv[++i]));
        } else if (arg.rfind("--", 0) == 0) {
            return usage(argv[0]);
        } else {
            positional.push_back(arg);
        }
    }
    if (positional.size() < 2 || cipher_lists.empty() || windows.empty()) {
        return usage(argv[0]);
    }

    remote::ConnectParams params;
    params.protocol = remote::Protocol::Sftp;
    params.port = 22;
    std::string host_text = positional[0];
    if (const auto colon = host_text.rfind(':'); colon != std::string::npos && host_text.find(':') == colon) {
        params.port = static_cast<uint16_t>(std::atoi(host_text.c_str() + colon + 1));
        host_text.resize(colon);
    }
    params.host = host_text;
    params.username = positional[1];
    params.password = read_password();
    params.host_key = host_key;
    params.key_file = key_file;
    const std::string path = positional.size() > 2 ? positional[2] : "";

    std::string error;
    {
        auto fs = remote::make_sftp_fs();
        if (!fs->connect(params, error)) {
            std::fprintf(stderr, "error: %s\n", error.c_str());
            return 1;
        }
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
            if (!fs->list_dir(path, entries, error)) {
                std::fprintf(stderr, "error: %s\n", error.c_str());
                return 1;
            }
            for (const auto& e : entries) {
                std::printf("%s %12llu  %s\n", e.is_dir ? "d" : "-", static_cast<unsigned long long>(e.size),
                            e.name.c_str());
            }
            return 0;
        }
    }

    // A file: time downloads.
    std::printf("%-44s %6s %10s %9s\n", "ciphers", "window", "MiB", "MiB/s");
    for (const auto& ciphers : cipher_lists) {
        for (const std::size_t window : windows) {
            for (int run = 0; run < runs; ++run) {
                remote::SftpOptions options;
                options.ciphers = ciphers;
                options.read_ahead = window;
                auto fs = remote::make_sftp_fs(options);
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
                uint64_t offset = 0;
                const auto start = std::chrono::steady_clock::now();
                for (;;) {
                    const int64_t n = reader->read(buffer.data(), buffer.size(), offset, error);
                    if (n < 0) {
                        std::fprintf(stderr, "error after %llu bytes: %s\n",
                                     static_cast<unsigned long long>(offset), error.c_str());
                        return 1;
                    }
                    if (n == 0) {
                        break;
                    }
                    offset += static_cast<uint64_t>(n);
                    if (limit > 0 && offset >= limit) {
                        break;
                    }
                }
                const double seconds =
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                const double mib = static_cast<double>(offset) / (1024.0 * 1024.0);
                std::printf("%-44s %6zu %10.1f %9.2f\n", ciphers.empty() ? "(default)" : ciphers.c_str(), window, mib,
                            seconds > 0 ? mib / seconds : 0.0);
                std::fflush(stdout);
            }
        }
    }
    return 0;
}
