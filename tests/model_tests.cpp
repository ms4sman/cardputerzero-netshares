/*
 * SPDX-License-Identifier: MIT
 *
 * Unit tests for the model layer (no LVGL). Run with: ctest --preset ...
 * or directly: ./build/<preset>/Debug/netshares_model_tests
 */

#include "known_hosts.h"
#include "server_config.h"
#include "server_store.h"
#include "settings.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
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

void test_sftp_servers() {
    // The type is saved; files from before SFTP (no type) load as SMB.
    model::ServerConfig sftp = valid_server();
    sftp.type = model::ServerType::Sftp;
    sftp.host = "pi:2222";
    sftp.share = "/srv/media files";
    sftp.accepted_host_key = "SHA256:never-saved";
    const std::string text = model::serialize_servers({sftp, valid_server()});
    CHECK(text.find("type=sftp") != std::string::npos && text.find("type=smb") != std::string::npos);
    CHECK(text.find("never-saved") == std::string::npos);
    const auto parsed = model::parse_servers(text);
    CHECK(parsed.size() == 2 && parsed[0].is_sftp() && !parsed[1].is_sftp());
    CHECK(parsed.size() == 2 && parsed[0].share == "/srv/media files" && parsed[0].accepted_host_key.empty());
    const auto old = model::parse_servers("[server]\nhost=tower\nusername=me\n");
    CHECK(old.size() == 1 && old[0].type == model::ServerType::Smb);

    // Default ports.
    std::string host;
    uint16_t port = 0;
    CHECK(model::default_port(model::ServerType::Sftp) == 22 && model::default_port(model::ServerType::Smb) == 445);
    CHECK(model::split_host_port("pi", host, port, 22) && host == "pi" && port == 22);
    CHECK(model::split_host_port("pi:2222", host, port, 22) && port == 2222);

    // Validation: a folder may be a path; a user name is required; no guest.
    CHECK(model::validate(sftp).empty());
    auto no_user = sftp;
    no_user.username = "";
    no_user.guest = true;
    CHECK(model::validate(no_user) == "Enter a username");
    auto smb_path = valid_server();
    smb_path.share = "media/Movies";
    CHECK(!model::validate(smb_path).empty());  // SMB shares stay plain names
}

void test_known_hosts() {
    CHECK(model::known_host_name("Tower", 22) == "tower");
    CHECK(model::known_host_name("10.0.0.5", 2222) == "[10.0.0.5]:2222");

    const std::string text =
        "# comment\n"
        "tower ssh-ed25519 AAAA1\n"
        "[tower]:2222 ssh-ed25519 AAAA2\n"
        "nas,10.0.0.9 ecdsa-sha2-nistp256 AAAA3\n"
        "|1|hashed=|salt= ssh-ed25519 AAAA4\n"
        "TOWER ssh-rsa AAAA5\n";
    CHECK(model::without_known_host(text, "tower", 22) ==
          "# comment\n[tower]:2222 ssh-ed25519 AAAA2\nnas,10.0.0.9 ecdsa-sha2-nistp256 AAAA3\n"
          "|1|hashed=|salt= ssh-ed25519 AAAA4\n");
    CHECK(model::without_known_host(text, "tower", 2222).find("AAAA2") == std::string::npos);
    CHECK(model::without_known_host(text, "10.0.0.9", 22).find("AAAA3") == std::string::npos);
    CHECK(model::without_known_host(text, "other", 22) == text);

    const auto dir = std::filesystem::temp_directory_path() / "netshares-known-hosts-model";
    std::filesystem::remove_all(dir);
    const auto path = (dir / "known_hosts").string();
    std::string error;
    CHECK(!model::has_known_host(path, "tower", 22));
    CHECK(model::forget_known_host(path, "tower", 22, error));  // no file: fine
    std::filesystem::create_directories(dir);
    std::ofstream(path) << text;
    CHECK(model::has_known_host(path, "tower", 22) && model::has_known_host(path, "Tower", 2222));
    CHECK(!model::has_known_host(path, "tower", 2200));
    CHECK(model::forget_known_host(path, "tower", 22, error));
    CHECK(!model::has_known_host(path, "tower", 22) && model::has_known_host(path, "tower", 2222));
    std::filesystem::remove_all(dir);
}

void test_settings_round_trip() {
    model::Settings settings;
    CHECK(model::parse_settings(model::serialize_settings(settings)).download_dir.empty());

    settings.download_dir = "/home/pi/Music";
    CHECK(model::parse_settings(model::serialize_settings(settings)).download_dir == "/home/pi/Music");

    // Junk, comments, CRLF and unknown keys are tolerated; a relative path is ignored.
    CHECK(model::parse_settings("# hi\r\nnonsense\r\nfuture_key=1\r\ndownload_dir=/media/usb\r\n").download_dir ==
          "/media/usb");
    CHECK(model::parse_settings("download_dir=Music\n").download_dir.empty());
}

void test_display_path() {
    CHECK(model::display_path("/home/pi/Downloads/NetShares", "/home/pi") == "~/Downloads/NetShares");
    CHECK(model::display_path("/home/pi", "/home/pi") == "~");
    CHECK(model::display_path("/home/pi2/Music", "/home/pi") == "/home/pi2/Music");
    CHECK(model::display_path("/media/usb", "/home/pi") == "/media/usb");
    CHECK(model::display_path("/media/usb", "/") == "/media/usb");
}

void test_resolve_download_dir() {
#ifndef _WIN32
    namespace fs = std::filesystem;
    const fs::path home = fs::temp_directory_path() / "netshares-settings-home";
    fs::remove_all(home);
    fs::create_directories(home / "Music");
    std::ofstream(home / "file.txt") << "x";
    const std::string h = home.string();
    std::string resolved;

    CHECK(model::resolve_download_dir("~/Music", h, resolved).empty() && resolved == h + "/Music");
    CHECK(model::resolve_download_dir("  ~/Music/  ", h, resolved).empty() && resolved == h + "/Music");
    CHECK(model::resolve_download_dir("~", h, resolved).empty() && resolved == h);
    CHECK(model::resolve_download_dir(h + "/Music/../Music", h, resolved).empty() && resolved == h + "/Music");
    // Not there yet: created on the first download.
    CHECK(model::resolve_download_dir("~/New/Deeper", h, resolved).empty() && resolved == h + "/New/Deeper");

    CHECK(!model::resolve_download_dir("", h, resolved).empty() && resolved.empty());
    CHECK(!model::resolve_download_dir("Music", h, resolved).empty());
    CHECK(!model::resolve_download_dir("~other/Music", h, resolved).empty());
    CHECK(!model::resolve_download_dir("~/file.txt", h, resolved).empty());
    CHECK(!model::resolve_download_dir("~/file.txt/sub", h, resolved).empty());
    CHECK(!model::resolve_download_dir("~/a\nb", h, resolved).empty());
    if (::geteuid() != 0) {  // root can write anywhere
        CHECK(!model::resolve_download_dir("/proc/netshares", h, resolved).empty());
    }

    fs::remove_all(home);
#endif
}

void test_settings_save_and_load() {
    const auto dir = std::filesystem::temp_directory_path() / "netshares-settings-tests";
    std::filesystem::remove_all(dir);
    const auto path = (dir / "settings.conf").string();

    model::Settings settings;
    settings.download_dir = "/somewhere";
    std::string error;
    CHECK(model::load_settings(path, settings, error));  // missing file: defaults
    CHECK(settings.download_dir.empty());

    settings.download_dir = "/media/usb/Downloads";
    CHECK(model::save_settings(path, settings, error));
    model::Settings loaded;
    CHECK(model::load_settings(path, loaded, error));
    CHECK(loaded.download_dir == "/media/usb/Downloads");

    std::filesystem::remove_all(dir);
}

} // namespace

int main() {
    test_split_host_port();
    test_validate();
    test_round_trip();
    test_parse_tolerates_junk();
    test_file_save_and_load();
    test_sftp_servers();
    test_known_hosts();
    test_settings_round_trip();
    test_display_path();
    test_resolve_download_dir();
    test_settings_save_and_load();

    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("all model tests passed\n");
    return 0;
}
