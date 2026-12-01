/*
 * SPDX-License-Identifier: MIT
 *
 * Unit tests for the model layer (no LVGL). Run with: ctest --preset ...
 * or directly: ./build/<preset>/Debug/netshares_model_tests
 */

#include "gh0st_config.h"
#include "known_hosts.h"
#include "server_config.h"
#include "server_store.h"
#include "settings.h"
#include "ssh_keys.h"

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

// An OpenSSH-format private key with this cipher ("none": no passphrase).
// Only the start matters to inspect_key_file(); the rest is filler.
std::string openssh_key_text(const std::string& cipher) {
    std::string data("openssh-key-v1\0", 15);
    const auto add_string = [&data](const std::string& value) {
        const auto size = static_cast<uint32_t>(value.size());
        for (int shift = 24; shift >= 0; shift -= 8) {
            data += static_cast<char>((size >> shift) & 0xFF);
        }
        data += value;
    };
    add_string(cipher);
    add_string(cipher == "none" ? "none" : "bcrypt");
    data += std::string(40, 'x');
    static const char* digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string base64;
    for (std::size_t i = 0; i < data.size(); i += 3) {
        uint32_t chunk = static_cast<unsigned char>(data[i]) << 16;
        if (i + 1 < data.size()) chunk |= static_cast<unsigned char>(data[i + 1]) << 8;
        if (i + 2 < data.size()) chunk |= static_cast<unsigned char>(data[i + 2]);
        base64 += digits[(chunk >> 18) & 63];
        base64 += digits[(chunk >> 12) & 63];
        base64 += i + 1 < data.size() ? digits[(chunk >> 6) & 63] : '=';
        base64 += i + 2 < data.size() ? digits[chunk & 63] : '=';
    }
    std::string text = "-----BEGIN OPENSSH PRIVATE KEY-----\n";
    for (std::size_t i = 0; i < base64.size(); i += 70) {
        text += base64.substr(i, 70) + "\n";  // wrapped, as ssh-keygen does
    }
    return text + "-----END OPENSSH PRIVATE KEY-----\n";
}

void test_ssh_keys() {
    using model::KeyFileKind;
    using model::key_kind_from_text;
    CHECK(key_kind_from_text(openssh_key_text("none")) == KeyFileKind::Plain);
    CHECK(key_kind_from_text(openssh_key_text("aes256-ctr")) == KeyFileKind::Encrypted);
    CHECK(key_kind_from_text("-----BEGIN OPENSSH PRIVATE KEY-----\nAAAA\n-----END OPENSSH PRIVATE KEY-----\n") ==
          KeyFileKind::NotAKey);
    CHECK(key_kind_from_text("-----BEGIN RSA PRIVATE KEY-----\nMIIEow\n") == KeyFileKind::Plain);
    CHECK(key_kind_from_text("-----BEGIN RSA PRIVATE KEY-----\nProc-Type: 4,ENCRYPTED\nDEK-Info: AES-128-CBC,00\n") ==
          KeyFileKind::Encrypted);
    CHECK(key_kind_from_text("-----BEGIN EC PRIVATE KEY-----\n") == KeyFileKind::Plain);
    CHECK(key_kind_from_text("-----BEGIN PRIVATE KEY-----\n") == KeyFileKind::Plain);
    CHECK(key_kind_from_text("-----BEGIN ENCRYPTED PRIVATE KEY-----\n") == KeyFileKind::Encrypted);
    CHECK(key_kind_from_text("ssh-ed25519 AAAAC3NzaC1lZDI1NTE5 me@pc\n") == KeyFileKind::NotAKey);
    CHECK(key_kind_from_text("-----BEGIN PUBLIC KEY-----\n") == KeyFileKind::NotAKey);
    CHECK(key_kind_from_text("Host *\n  User me\n") == KeyFileKind::NotAKey);

    // The picker's list: private keys only, sorted, with or without a .pub.
    const auto dir = std::filesystem::temp_directory_path() / "netshares-ssh-keys-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / "subdir");
    const auto write = [&dir](const char* name, const std::string& text) {
        std::ofstream(dir / name, std::ios::binary) << text;
    };
    write("id_ed25519", openssh_key_text("none"));
    write("id_ed25519.pub", "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5 me@pc\n");
    write("backup_key", openssh_key_text("aes256-ctr"));
    write("known_hosts", "tower ssh-ed25519 AAAA\n");
    write("config", "Host *\n");
    write("authorized_keys", "ssh-ed25519 AAAA me@pc\n");
    const auto keys = model::find_private_keys(dir.string());
    CHECK(keys.size() == 2);
    CHECK(keys.size() == 2 && model::key_file_name(keys[0]) == "backup_key" &&
          model::key_file_name(keys[1]) == "id_ed25519");
    CHECK(keys.size() == 2 && keys[1] == (dir / "id_ed25519").string());
    CHECK(model::inspect_key_file((dir / "id_ed25519").string()) == KeyFileKind::Plain);
    CHECK(model::inspect_key_file((dir / "backup_key").string()) == KeyFileKind::Encrypted);
    CHECK(model::inspect_key_file((dir / "id_ed25519.pub").string()) == KeyFileKind::NotAKey);
    CHECK(model::inspect_key_file((dir / "subdir").string()) == KeyFileKind::NotAKey);
    CHECK(model::inspect_key_file((dir / "missing").string()) == KeyFileKind::Missing);
    CHECK(model::inspect_key_file("") == KeyFileKind::Missing);
    CHECK(model::find_private_keys((dir / "missing").string()).empty());
    std::filesystem::remove_all(dir);

    CHECK(model::key_file_name("/home/pi/.ssh/id_rsa") == "id_rsa");
    CHECK(model::expand_home("~/.ssh/id_rsa", "/home/pi") == "/home/pi/.ssh/id_rsa");
    CHECK(model::expand_home("~", "/home/pi") == "/home/pi");
    CHECK(model::expand_home("/etc/key", "/home/pi") == "/etc/key");
    CHECK(model::expand_home("~other/key", "/home/pi") == "~other/key");

    // Saved with the server (SFTP only); no line when there's no key.
    model::ServerConfig server = valid_server();
    server.type = model::ServerType::Sftp;
    server.key_file = "/home/pi/.ssh/id_ed25519";
    CHECK(server.uses_key());
    const auto text = model::serialize_servers({server, valid_server()});
    CHECK(text.find("key_file=/home/pi/.ssh/id_ed25519\n") != std::string::npos);
    CHECK(model::serialize_servers({valid_server()}).find("key_file") == std::string::npos);
    const auto parsed = model::parse_servers(text);
    CHECK(parsed.size() == 2 && parsed[0].key_file == server.key_file && parsed[1].key_file.empty());
    CHECK(model::validate(server).empty());
    auto broken = server;
    broken.key_file = "/home/pi/key\nhost=evil";
    CHECK(!model::validate(broken).empty());
    auto smb = server;
    smb.type = model::ServerType::Smb;
    CHECK(!smb.uses_key());
}

void test_webdav_servers() {
    model::ServerConfig dav = valid_server();
    dav.type = model::ServerType::WebDav;
    dav.host = "cloud.example.com";
    dav.share = "remote.php/dav/files/me";
    CHECK(dav.is_webdav() && !dav.has_share_list() && dav.tls);
    CHECK(model::validate(dav).empty());
    auto guest = dav;
    guest.username.clear();
    CHECK(model::validate(guest).empty());  // anonymous WebDAV is allowed
    auto broken = dav;
    broken.share = "a\nb";
    CHECK(!model::validate(broken).empty());

    // Saved with its type and HTTPS choice; other types don't get an https line.
    auto plain = dav;
    plain.tls = false;
    plain.host = "nas:5005";
    const std::string text = model::serialize_servers({dav, plain, valid_server()});
    CHECK(text.find("type=webdav\nhttps=yes\n") != std::string::npos);
    CHECK(text.find("type=webdav\nhttps=no\n") != std::string::npos);
    CHECK(text.find("type=smb\nhttps") == std::string::npos);
    const auto parsed = model::parse_servers(text);
    CHECK(parsed.size() == 3);
    if (parsed.size() == 3) {
        CHECK(parsed[0].is_webdav() && parsed[0].tls && parsed[0].share == "remote.php/dav/files/me");
        CHECK(parsed[1].is_webdav() && !parsed[1].tls && parsed[1].host == "nas:5005");
        CHECK(!parsed[2].is_webdav() && parsed[2].tls);
    }

    // Default ports follow HTTPS.
    CHECK(model::default_port(model::ServerType::WebDav) == 443);
    CHECK(model::default_port(dav) == 443 && model::default_port(plain) == 80);
    CHECK(model::default_port(valid_server()) == 445);
    std::string host;
    uint16_t port = 0;
    CHECK(model::split_host_port(plain.host, host, port, model::default_port(plain)) && host == "nas" && port == 5005);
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

void test_more_settings() {
    // Defaults, and every value round trips.
    model::Settings defaults = model::parse_settings("");
    CHECK(defaults.upload_dir.empty() && defaults.existing_files == model::ExistingFiles::Ask);
    CHECK(defaults.sort_order == model::SortOrder::Name && !defaults.show_hidden);
    model::Settings settings;
    settings.upload_dir = "/home/pi/Pictures";
    settings.existing_files = model::ExistingFiles::KeepBoth;
    settings.sort_order = model::SortOrder::Date;
    settings.show_hidden = true;
    const auto parsed = model::parse_settings(model::serialize_settings(settings));
    CHECK(parsed.upload_dir == "/home/pi/Pictures");
    CHECK(parsed.existing_files == model::ExistingFiles::KeepBoth);
    CHECK(parsed.sort_order == model::SortOrder::Date && parsed.show_hidden);
    for (const auto choice : {model::ExistingFiles::Ask, model::ExistingFiles::KeepBoth,
                              model::ExistingFiles::Replace, model::ExistingFiles::Skip}) {
        settings.existing_files = choice;
        CHECK(model::parse_settings(model::serialize_settings(settings)).existing_files == choice);
    }
    for (const auto order : {model::SortOrder::Name, model::SortOrder::Size, model::SortOrder::Date}) {
        settings.sort_order = order;
        CHECK(model::parse_settings(model::serialize_settings(settings)).sort_order == order);
    }
    // Unknown values and relative paths fall back to the defaults.
    const auto junk = model::parse_settings("upload_dir=Pictures\nexisting_files=maybe\nsort=colour\nshow_hidden=1\n");
    CHECK(junk.upload_dir.empty() && junk.existing_files == model::ExistingFiles::Ask);
    CHECK(junk.sort_order == model::SortOrder::Name && !junk.show_hidden);
    CHECK(std::string(model::existing_files_label(model::ExistingFiles::KeepBoth)) == "Keep both");

    // The upload folder: must exist and be a folder; gone later = home.
    const auto dir = std::filesystem::temp_directory_path() / "netshares-upload-dir-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / "Pictures");
    std::ofstream(dir / "file.txt") << "x";
    const std::string home = dir.string();
    std::string resolved;
    CHECK(model::resolve_upload_dir("~/Pictures/", home, resolved).empty() && resolved == home + "/Pictures");
    CHECK(model::resolve_upload_dir("~", home, resolved).empty() && resolved == home);
    CHECK(model::resolve_upload_dir("~/Missing", home, resolved) == "There's no folder there" && resolved.empty());
    CHECK(model::resolve_upload_dir("~/file.txt", home, resolved) == "That's a file, not a folder");
    CHECK(model::resolve_upload_dir("Pictures", home, resolved) == "Use a full path, like ~/Downloads");
    CHECK(!model::resolve_upload_dir("", home, resolved).empty());
    model::Settings with_upload;
    with_upload.upload_dir = home + "/Pictures";
    CHECK(model::upload_dir(with_upload) == home + "/Pictures");
    with_upload.upload_dir = home + "/Missing";
    CHECK(model::upload_dir(with_upload) == model::home_dir());
    CHECK(model::upload_dir(model::Settings{}) == model::home_dir());

    // Counting and forgetting every saved server key.
    const std::string known = (dir / "known_hosts").string();
    CHECK(model::count_known_hosts(known) == 0);
    std::ofstream(known) << "# comment\ntower ssh-ed25519 AAAA1\n\n[pi]:2222 ssh-ed25519 AAAA2\n";
    CHECK(model::count_known_hosts(known) == 2);
    std::string error;
    CHECK(model::forget_all_known_hosts(known, error) && !std::filesystem::exists(known));
    CHECK(model::forget_all_known_hosts(known, error));  // nothing there: fine
    std::filesystem::remove_all(dir);
}

void test_gh0st_sounds() {
    using model::gh0st_sounds_on;
    // Gh0st's default: on.
    CHECK(gh0st_sounds_on(""));
    CHECK(gh0st_sounds_on("{}"));
    CHECK(gh0st_sounds_on("not json at all"));
    // Nested, as Gh0st writes it, among the stock apps' keys.
    CHECK(!gh0st_sounds_on(R"({"brightness": 80, "camera": {"resolution": {"width": 1280}},
                              "gh0st": {"palette": "dusk", "sounds": false}, "name": "café \"zero\""})"));
    CHECK(gh0st_sounds_on(R"({"gh0st": {"sounds": true}})"));
    // Flat dotted keys, and the other spellings Gh0st accepts.
    CHECK(!gh0st_sounds_on(R"({"gh0st.sounds": false})"));
    CHECK(!gh0st_sounds_on(R"({"gh0st": {"sounds": 0}})"));
    CHECK(!gh0st_sounds_on(R"({"gh0st": {"sounds": "off"}})"));
    CHECK(gh0st_sounds_on(R"({"gh0st": {"sounds": "on"}})"));
    // Arrays and a byte order mark don't throw it off; other apps' "sounds" don't count.
    CHECK(!gh0st_sounds_on("\xEF\xBB\xBF{\"list\": [1, {\"a\": [true]}, \"x\"], \"gh0st\": {\"sounds\": false}}"));
    CHECK(gh0st_sounds_on(R"({"prefs": {"sounds": false}})"));
    // A broken file counts as empty (on), as Gh0st reads it.
    CHECK(gh0st_sounds_on(R"({"gh0st": {"sounds": false})"));
}

int main() {
    test_split_host_port();
    test_validate();
    test_round_trip();
    test_parse_tolerates_junk();
    test_file_save_and_load();
    test_sftp_servers();
    test_webdav_servers();
    test_ssh_keys();
    test_known_hosts();
    test_settings_round_trip();
    test_display_path();
    test_resolve_download_dir();
    test_settings_save_and_load();
    test_more_settings();
    test_gh0st_sounds();

    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("all model tests passed\n");
    return 0;
}
