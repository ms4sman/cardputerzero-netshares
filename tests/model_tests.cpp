/*
 * SPDX-License-Identifier: MIT
 *
 * Unit tests for the model layer (no LVGL). Run with: ctest --preset ...
 * or directly: ./build/<preset>/Debug/netshares_model_tests
 */

#include "server_config.h"
#include "server_store.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace {

int failures = 0;

#define CHECK(condition)                                                         \
    do {                                                                         \
        if (!(condition)) {                                                      \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, \
                         #condition);                                            \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

model::ServerConfig valid_server() {
    model::ServerConfig server;
    server.host = "tower";
    server.username = "michael";
    return server;
}

void test_split_host_port() {
    std::string host;
    uint16_t port = 0;

    CHECK(model::split_host_port("tower", host, port) && host == "tower" && port == 445);
    CHECK(model::split_host_port("  tower  ", host, port) && host == "tower");
    CHECK(model::split_host_port("10.0.0.5:4455", host, port) && host == "10.0.0.5" && port == 4455);
    CHECK(!model::split_host_port("tower:", host, port));
    CHECK(!model::split_host_port("tower:0", host, port));
    CHECK(!model::split_host_port("tower:65536", host, port));
    CHECK(!model::split_host_port("tower:44a", host, port));
    // IPv6 literal without a port is kept whole.
    CHECK(model::split_host_port("fe80::1", host, port) && host == "fe80::1" && port == 445);
}

void test_validate() {
    CHECK(model::validate(valid_server()).empty());

    auto no_host = valid_server();
    no_host.host = "";
    CHECK(!model::validate(no_host).empty());

    auto spaced = valid_server();
    spaced.host = "my server";
    CHECK(!model::validate(spaced).empty());

    auto slashed_share = valid_server();
    slashed_share.share = "media/movies";
    CHECK(!model::validate(slashed_share).empty());

    auto no_user = valid_server();
    no_user.username = "";
    CHECK(!model::validate(no_user).empty());

    auto guest = valid_server();
    guest.username = "";
    guest.guest = true;
    CHECK(model::validate(guest).empty());

    auto bad_port = valid_server();
    bad_port.host = "tower:99999";
    CHECK(!model::validate(bad_port).empty());
}

void test_round_trip() {
    model::ServerConfig a = valid_server();
    a.name = "Tower";
    a.share = "media";
    a.password = "p=ss\\word\nwith newline";
    a.domain = "WORKGROUP";

    model::ServerConfig b;
    b.host = "nas.local";
    b.guest = true;

    model::ServerConfig c = valid_server();
    c.host = "backup";
    c.password = "should not be written";
    c.remember_password = false;

    const auto parsed = model::parse_servers(model::serialize_servers({a, b, c}));
    CHECK(parsed.size() == 3);
    if (parsed.size() == 3) {
        CHECK(parsed[0].name == "Tower");
        CHECK(parsed[0].host == "tower");
        CHECK(parsed[0].share == "media");
        CHECK(parsed[0].username == "michael");
        CHECK(parsed[0].password == a.password);
        CHECK(parsed[0].domain == "WORKGROUP");
        CHECK(!parsed[0].guest);
        CHECK(parsed[0].remember_password);

        CHECK(parsed[1].guest);
        CHECK(parsed[1].host == "nas.local");

        CHECK(!parsed[2].remember_password);
        CHECK(parsed[2].password.empty());
    }

    // The password must not appear in the file when it isn't remembered.
    CHECK(model::serialize_servers({c}).find("should not be written") == std::string::npos);
}

void test_parse_tolerates_junk() {
    const std::string text =
        "# comment\n"
        "stray=line before any section\n"
        "[server]\r\n"
        "host=tower\r\n"
        "future_key=ignored\n"
        "[server]\n"
        "name=no host, skipped\n";
    const auto parsed = model::parse_servers(text);
    CHECK(parsed.size() == 1);
    CHECK(!parsed.empty() && parsed[0].host == "tower");
}

void test_file_save_and_load() {
    const auto dir = std::filesystem::temp_directory_path() / "netshares-model-tests";
    std::filesystem::remove_all(dir);
    const auto path = (dir / "sub" / "servers.conf").string();

    std::vector<model::ServerConfig> loaded;
    std::string error;
    CHECK(model::load_servers(path, loaded, error));  // missing file is fine
    CHECK(loaded.empty());

    auto server = valid_server();
    server.password = "secret";
    CHECK(model::save_servers(path, {server}, error));
    CHECK(error.empty());
    CHECK(model::load_servers(path, loaded, error));
    CHECK(loaded.size() == 1 && loaded[0].password == "secret");
    CHECK(!std::filesystem::exists(path + ".tmp"));

#ifndef _WIN32
    struct stat info {};
    CHECK(::stat(path.c_str(), &info) == 0 && (info.st_mode & 0777) == 0600);
    CHECK(::stat((dir / "sub").c_str(), &info) == 0 && (info.st_mode & 0777) == 0700);
#endif

    std::filesystem::remove_all(dir);
}

} // namespace

int main() {
    test_split_host_port();
    test_validate();
    test_round_trip();
    test_parse_tolerates_junk();
    test_file_save_and_load();

    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("all model tests passed\n");
    return 0;
}
