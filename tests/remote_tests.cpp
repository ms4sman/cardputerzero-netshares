/*
 * SPDX-License-Identifier: MIT
 *
 * Tests for the remote layer.
 *
 * Unit tests always run. SMB integration tests run only when
 * NETSHARES_TEST_SMB_HOST is set, against the test server from
 * scripts/test-samba-setup.sh (shares "nstest" and "nspublic", user
 * nstest / nstest-pass). SFTP integration tests run only when
 * NETSHARES_TEST_SFTP_HOST and NETSHARES_TEST_SFTP_HOST_KEY are set,
 * against the server from scripts/test-sftp-setup.sh (port 2222, or
 * NETSHARES_TEST_SFTP_PORT).
 */

#include "dav_cert.h"
#include "dav_protocol.h"
#include "download.h"
#include "file_ops.h"
#include "upload.h"
#include "error_text.h"
#include "listing.h"
#include "remote_fs.h"
#include "trusted_certs.h"
#include "worker.h"

#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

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

bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

void test_describe_error() {
    using remote::describe_error;
    CHECK(describe_error(0xC000006D, -EACCES, "", "tower") == "Wrong username or password");
    CHECK(describe_error(0xC0000022, -EACCES, "", "tower") == "Access denied");
    CHECK(contains(describe_error(0xC00000CC, -ENOENT, "", "tower"), "Share not found on tower"));
    CHECK(contains(describe_error(0, -ECONNREFUSED, "", "tower"), "tower refused"));
    CHECK(contains(describe_error(0, -ETIMEDOUT, "", "tower"), "didn't respond"));
    CHECK(contains(describe_error(0, -EHOSTUNREACH, "", "10.0.0.9"), "Can't reach 10.0.0.9"));
    CHECK(contains(describe_error(0, -EINVAL, "getaddrinfo failed", "nope"), "Couldn't find nope"));
    CHECK(contains(describe_error(0, -1, "smb2_service failed with : Socket connect failed with 111", "tower"),
                   "tower refused"));
    CHECK(contains(describe_error(0, -1, "Socket connect failed with 113", "tower"), "Can't reach tower"));
    CHECK(describe_error(0, -EIO, "some libsmb2 text", "tower") == "some libsmb2 text");
    CHECK(contains(describe_error(0, -EIO, "", "tower"), "Couldn't connect to tower"));
}

void test_nt_status_from_text() {
    using remote::nt_status_from_text;
    CHECK(nt_status_from_text("Session setup failed with (0xc000006d) STATUS_LOGON_FAILURE") == 0xC000006D);
    CHECK(nt_status_from_text("Tree Connect failed with (0xC00000CC) ...") == 0xC00000CC);
    CHECK(nt_status_from_text("failed: STATUS_ACCESS_DENIED") == 0xC0000022);
    CHECK(nt_status_from_text("fd 0x1f closed") == 0);  // not an NT error code
    CHECK(nt_status_from_text("") == 0);
}

remote::Entry file(const char* name, uint64_t size, int64_t modified) {
    return {name, false, size, modified};
}
remote::Entry folder(const char* name, int64_t modified = 0) {
    return {name, true, 0, modified};
}
std::vector<std::string> names(const std::vector<remote::Entry>& entries) {
    std::vector<std::string> out;
    for (const auto& e : entries) out.push_back(e.name);
    return out;
}

void test_sort_and_filter() {
    using remote::SortKey;
    const std::vector<remote::Entry> base = {
        file("b.txt", 10, 300), folder("Zeta", 100), file("A.txt", 5000, 100),
        folder("alpha", 500), file(".hidden", 1, 999), file("c.TXT", 10, 200),
    };

    auto entries = base;
    remote::sort_entries(entries, SortKey::Name);
    CHECK((names(entries) == std::vector<std::string>{"alpha", "Zeta", ".hidden", "A.txt", "b.txt", "c.TXT"}));

    entries = base;
    remote::sort_entries(entries, SortKey::Size);  // folders first (by name), then largest file first
    CHECK((names(entries) == std::vector<std::string>{"alpha", "Zeta", "A.txt", "b.txt", "c.TXT", ".hidden"}));

    entries = base;
    remote::sort_entries(entries, SortKey::Date);  // newest first within folders and files
    CHECK((names(entries) == std::vector<std::string>{"alpha", "Zeta", ".hidden", "b.txt", "c.TXT", "A.txt"}));

    entries = base;
    remote::filter_hidden(entries, false);
    CHECK(entries.size() == 5);
    entries = base;
    remote::filter_hidden(entries, true);
    CHECK(entries.size() == 6);
}

void test_formatting_and_paths() {
    CHECK(remote::format_size(0) == "0 B");
    CHECK(remote::format_size(1023) == "1023 B");
    CHECK(remote::format_size(1024) == "1.0 KB");
    CHECK(remote::format_size(3 * 1024 * 1024 + 512 * 1024) == "3.5 MB");
    CHECK(remote::format_size(512ULL * 1024 * 1024) == "512 MB");
    CHECK(remote::format_size(1288490189ULL) == "1.2 GB");
    CHECK(remote::format_time(0).empty());
    CHECK(remote::format_time(1700000000).size() == 16);  // "YYYY-MM-DD HH:MM", any time zone
    CHECK(remote::format_date(1700000000).size() == 10);  // "YYYY-MM-DD"
    CHECK(remote::format_date(0).empty());

    CHECK(remote::join_path({}).empty());
    CHECK(remote::join_path({"Movies"}) == "Movies");
    CHECK(remote::join_path({"Movies", "Sci-Fi"}) == "Movies/Sci-Fi");

    CHECK(remote::location_title("media", {}) == "media");
    CHECK(remote::location_title("media", {"Movies"}) == "media/Movies");
    CHECK(remote::location_title("media", {"Movies", "Sci-Fi"}) == "media/Movies/Sci-Fi");

    remote::ConnectParams a;
    a.host = "tower";
    a.share = "media";
    auto b = a;
    CHECK(a == b);
    b.share = "backup";
    CHECK(a != b);
}

// RemoteFs that records which thread it was called on.
class FakeFs final : public remote::RemoteFs {
public:
    std::thread::id last_thread;
    remote::Protocol protocol() const override { return remote::Protocol::Smb; }
    bool list_shares(const remote::ConnectParams&, std::vector<remote::ShareInfo>& shares, std::string&) override {
        last_thread = std::this_thread::get_id();
        shares = {{"media", ""}};
        return true;
    }
    bool connect(const remote::ConnectParams&, std::string&) override { return true; }
    void disconnect() override {}
    bool connected() const override { return true; }
    bool connected_to(const remote::ConnectParams&) const override { return true; }
    bool list_dir(const std::string&, std::vector<remote::Entry>&, std::string&) override { return true; }
    std::unique_ptr<remote::RemoteReader> open_read(const std::string&, std::string&) override { return nullptr; }
    std::unique_ptr<remote::RemoteWriter> open_write(const std::string&, std::string&) override { return nullptr; }
    bool stat(const std::string&, remote::Entry&, bool& exists, std::string&) override {
        exists = false;
        return true;
    }
    bool make_dir(const std::string&, std::string&) override { return true; }
    bool rename(const std::string&, const std::string&, std::string&) override { return true; }
    bool remove_file(const std::string&, std::string&) override { return true; }
    bool remove_dir(const std::string&, std::string&) override { return true; }
    uint64_t free_space(const std::string&) override { return 0; }
};

// In-memory share: files map path -> contents; folders are implied by file
// paths, plus any created with make_dir.
class MemoryFs final : public remote::RemoteFs {
public:
    std::map<std::string, std::string> files;
    std::set<std::string> dirs;
    std::string fail_reading;          // path whose reads fail halfway
    std::string fail_writing;          // path whose writes fail halfway
    bool fail_part_renames = false;    // renaming a .netshares-part file fails
    std::atomic<bool>* cancel_after_first_chunk = nullptr;
    std::map<std::string, int64_t> mtimes;  // per file; others are 1700000000

    bool is_dir(const std::string& path) const {
        if (path.empty() || dirs.count(path)) return true;
        const std::string prefix = path + "/";
        for (const auto& [file_path, contents] : files) {
            if (file_path.compare(0, prefix.size(), prefix) == 0) return true;
        }
        return false;
    }

    class Writer final : public remote::RemoteWriter {
    public:
        Writer(MemoryFs& fs, std::string path, bool fail, std::atomic<bool>* cancel)
            : fs_(fs), path_(std::move(path)), fail_(fail), cancel_(cancel) {
            fs_.files[path_] = "";  // created (and truncated) on open, like a real server
        }
        bool write(const uint8_t* data, std::size_t size, uint64_t offset, std::string& error) override {
            if (fail_ && offset > 0) {
                error = "The server's disk is full";
                return false;
            }
            auto& contents = fs_.files[path_];
            contents.resize(std::max<std::size_t>(contents.size(), offset + size));
            std::memcpy(&contents[offset], data, size);
            if (cancel_) *cancel_ = true;
            return true;
        }
        bool finish(std::string&) override { return true; }
        std::size_t preferred_chunk() const override { return 4; }
    private:
        MemoryFs& fs_;
        std::string path_;
        bool fail_;
        std::atomic<bool>* cancel_;
    };

    std::unique_ptr<remote::RemoteWriter> open_write(const std::string& path, std::string&) override {
        return std::make_unique<Writer>(*this, path, path.rfind(fail_writing, 0) == 0 && !fail_writing.empty(),
                                        cancel_after_first_chunk);
    }

    bool stat(const std::string& path, remote::Entry& entry, bool& exists, std::string&) override {
        exists = false;
        const auto slash = path.rfind('/');
        entry.name = slash == std::string::npos ? path : path.substr(slash + 1);
        if (const auto it = files.find(path); it != files.end()) {
            exists = true;
            entry.is_dir = false;
            entry.size = it->second.size();
        } else if (is_dir(path)) {
            exists = true;
            entry.is_dir = true;
        }
        return true;
    }

    bool make_dir(const std::string& path, std::string&) override {
        dirs.insert(path);
        return true;
    }

    bool rename(const std::string& from, const std::string& to, std::string& error) override {
        if (fail_part_renames && from.find(remote::kPartSuffix) != std::string::npos) {
            error = "Access denied";
            return false;
        }
        if (files.count(to)) {
            error = "Something with that name already exists";
            return false;
        }
        const auto it = files.find(from);
        if (it == files.end()) {
            if (rename_dirs_too(from, to)) return true;  // an (empty) folder
            error = "Not found";
            return false;
        }
        files[to] = it->second;
        files.erase(from);
        return true;
    }

    bool remove_file(const std::string& path, std::string& error) override {
        if (!files.erase(path)) {
            error = "Not found";
            return false;
        }
        return true;
    }

    bool remove_dir(const std::string& path, std::string& error) override {
        std::vector<remote::Entry> children;
        list_dir(path, children, error);
        if (!children.empty()) {
            error = "Folder isn't empty";
            return false;
        }
        dirs.erase(path);
        return true;
    }

    bool rename_dirs_too(const std::string& from, const std::string& to) {
        if (!dirs.count(from)) return false;
        dirs.erase(from);
        dirs.insert(to);
        return true;
    }

    uint64_t free_space(const std::string&) override { return 1ULL << 40; }

    remote::Protocol protocol_ = remote::Protocol::Smb;  // name rules the engines apply
    remote::Protocol protocol() const override { return protocol_; }

    bool list_shares(const remote::ConnectParams&, std::vector<remote::ShareInfo>&, std::string&) override {
        return true;
    }
    bool connect(const remote::ConnectParams&, std::string&) override { return true; }
    void disconnect() override {}
    bool connected() const override { return true; }
    bool connected_to(const remote::ConnectParams&) const override { return true; }

    bool list_dir(const std::string& path, std::vector<remote::Entry>& entries, std::string&) override {
        entries.clear();
        std::set<std::string> seen;
        const std::string prefix = path.empty() ? "" : path + "/";
        for (const auto& [file_path, contents] : files) {
            if (file_path.compare(0, prefix.size(), prefix) != 0) continue;
            const std::string rest = file_path.substr(prefix.size());
            const auto slash = rest.find('/');
            const std::string name = rest.substr(0, slash);
            if (!seen.insert(name).second) continue;
            if (slash == std::string::npos) {
                const auto mtime = mtimes.find(file_path);
                entries.push_back({name, false, contents.size(), mtime == mtimes.end() ? 1700000000 : mtime->second});
            } else {
                entries.push_back({name, true, 0, 0});
            }
        }
        for (const auto& dir : dirs) {  // folders made with make_dir, maybe empty
            if (dir.compare(0, prefix.size(), prefix) != 0) continue;
            const std::string rest = dir.substr(prefix.size());
            const std::string name = rest.substr(0, rest.find('/'));
            if (!name.empty() && seen.insert(name).second) entries.push_back({name, true, 0, 0});
        }
        return true;
    }

    class Reader final : public remote::RemoteReader {
    public:
        Reader(const std::string& data, bool fail, std::atomic<bool>* cancel) : data_(data), fail_(fail), cancel_(cancel) {}
        int64_t read(uint8_t* buffer, std::size_t size, uint64_t offset, std::string& error) override {
            if (fail_ && offset >= data_.size() / 2) {
                error = "The connection to tower was lost";
                return -1;
            }
            if (offset >= data_.size()) return 0;
            const std::size_t n = std::min<std::size_t>(size, data_.size() - offset);
            std::memcpy(buffer, data_.data() + offset, n);
            if (cancel_) *cancel_ = true;
            return static_cast<int64_t>(n);
        }
        std::size_t preferred_chunk() const override { return 4; }  // tiny, to exercise chunking
    private:
        std::string data_;
        bool fail_;
        std::atomic<bool>* cancel_;
    };

    std::unique_ptr<remote::RemoteReader> open_read(const std::string& path, std::string& error) override {
        const auto it = files.find(path);
        if (it == files.end()) {
            error = "Not found";
            return nullptr;
        }
        return std::make_unique<Reader>(it->second, path == fail_reading, cancel_after_first_chunk);
    }
};

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void write_file(const std::filesystem::path& path, const std::string& contents) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << contents;
}

bool has_part_files(const std::filesystem::path& dir) {
    for (const auto& entry : std::filesystem::recursive_directory_iterator(dir)) {
        if (entry.path().string().find(remote::kPartSuffix) != std::string::npos) return true;
    }
    return false;
}

bool remote_has_suffix(const MemoryFs& share, const char* suffix) {
    for (const auto& [path, contents] : share.files) {
        if (path.find(suffix) != std::string::npos) return true;
    }
    return false;
}

void test_upload_engine() {
    namespace fs = std::filesystem;
    const fs::path local = fs::temp_directory_path() / "netshares-upload-tests";
    fs::remove_all(local);
    write_file(local / "song.flac", "0123456789");
    write_file(local / "Album/01.flac", "first");
    write_file(local / "Album/Disc 2/02.flac", "second");
    fs::create_directories(local / "Album/Empty");

    std::vector<remote::Entry> picked;
    std::string error;
    CHECK(remote::list_local_dir(local.string(), picked, error));
    CHECK(picked.size() == 2);
    const auto pick = [&](const char* name) {
        for (const auto& e : picked) if (e.name == name) return e;
        return remote::Entry{};
    };
    CHECK(pick("song.flac").size == 10 && !pick("song.flac").is_dir && pick("Album").is_dir);

    MemoryFs share;
    share.files["Music/old.mp3"] = "x";

    remote::UploadPlan plan;
    CHECK(remote::plan_upload(share, local.string(), {pick("song.flac"), pick("Album")}, "Music", plan, error));
    CHECK(plan.files.size() == 3 && plan.total_bytes == 10 + 5 + 6 && plan.conflicts == 0);

    remote::TransferProgress progress;
    auto result = remote::run_upload(share, plan, "Music", remote::ConflictPolicy::Replace, progress);
    CHECK(result.ok && result.transferred == 3);
    CHECK(share.files["Music/song.flac"] == "0123456789");
    CHECK(share.files["Music/Album/01.flac"] == "first");
    CHECK(share.files["Music/Album/Disc 2/02.flac"] == "second");
    CHECK(share.is_dir("Music/Album/Empty"));
    CHECK(!remote_has_suffix(share, remote::kPartSuffix));
    CHECK(progress.bytes_done == plan.total_bytes);

    // Conflicts.
    write_file(local / "song.flac", "new version");
    CHECK(remote::plan_upload(share, local.string(), {pick("song.flac")}, "Music", plan, error));
    CHECK(plan.conflicts == 1);

    remote::TransferProgress p1;
    result = remote::run_upload(share, plan, "Music", remote::ConflictPolicy::Skip, p1);
    CHECK(result.ok && result.skipped == 1 && share.files["Music/song.flac"] == "0123456789");

    remote::TransferProgress p2;
    result = remote::run_upload(share, plan, "Music", remote::ConflictPolicy::KeepBoth, p2);
    CHECK(result.ok && share.files["Music/song (1).flac"] == "new version");
    CHECK(share.files["Music/song.flac"] == "0123456789");

    remote::TransferProgress p3;
    result = remote::run_upload(share, plan, "Music", remote::ConflictPolicy::Replace, p3);
    CHECK(result.ok && share.files["Music/song.flac"] == "new version");
    CHECK(!remote_has_suffix(share, remote::kOldSuffix));

    // Replace where moving the new file into place fails: the old file must
    // be put back, and nothing temporary left behind.
    share.files["Music/song.flac"] = "precious";
    share.fail_part_renames = true;  // old -> .netshares-old works; part -> name fails
    remote::TransferProgress p4;
    result = remote::run_upload(share, plan, "Music", remote::ConflictPolicy::Replace, p4);
    share.fail_part_renames = false;
    CHECK(!result.ok && !result.cancelled);
    CHECK(share.files["Music/song.flac"] == "precious");
    CHECK(!remote_has_suffix(share, remote::kPartSuffix));
    CHECK(!remote_has_suffix(share, remote::kOldSuffix));

    // A write failure removes the part file and leaves the old file alone.
    share.fail_writing = "Music/song.flac";
    remote::TransferProgress p5;
    result = remote::run_upload(share, plan, "Music", remote::ConflictPolicy::Replace, p5);
    CHECK(!result.ok && result.error == "The server's disk is full" && result.failed_item == "song.flac");
    CHECK(share.files["Music/song.flac"] == "precious");
    CHECK(!remote_has_suffix(share, remote::kPartSuffix));
    share.fail_writing.clear();

    // Cancelling mid-file removes the part file.
    share.files.erase("Music/song.flac");
    remote::TransferProgress p6;
    share.cancel_after_first_chunk = &p6.cancel;
    result = remote::run_upload(share, plan, "Music", remote::ConflictPolicy::Replace, p6);
    share.cancel_after_first_chunk = nullptr;
    CHECK(result.cancelled && !share.files.count("Music/song.flac"));
    CHECK(!remote_has_suffix(share, remote::kPartSuffix));

    // A file on the server where a folder needs to go is reported, not overwritten.
    MemoryFs blocked;
    blocked.files["Music/Album"] = "a file";
    CHECK(!remote::plan_upload(blocked, local.string(), {pick("Album")}, "Music", plan, error));
    CHECK(error.find("in the way") != std::string::npos);

    CHECK(remote::numbered_name("photo.jpg", 2) == "photo (2).jpg");
    CHECK(remote::numbered_name(".bashrc", 1) == ".bashrc (1)");
    fs::remove_all(local);
}

void test_file_ops() {
    using remote::validate_name;
    CHECK(validate_name("Holiday 2025").empty());
    CHECK(validate_name("photo.jpg").empty());
    CHECK(!validate_name("").empty());
    CHECK(!validate_name("..").empty());
    CHECK(validate_name("a/b") == "Names can't contain /");
    CHECK(validate_name("what?") == "Names can't contain ?");
    CHECK(!validate_name("trailing.").empty());
    CHECK(!validate_name("trailing ").empty());
    CHECK(!validate_name(std::string(256, 'x')).empty());

    MemoryFs share;
    share.files["Music/song.mp3"] = "abc";
    share.files["Music/Album/01.mp3"] = "1";
    share.files["Music/Album/Disc 2/02.mp3"] = "2";
    std::string error;

    // New folder
    CHECK(remote::create_folder(share, "Music", "Playlists", error));
    CHECK(share.is_dir("Music/Playlists"));
    CHECK(!remote::create_folder(share, "Music", "Playlists", error) && error.find("already exists") != std::string::npos);
    CHECK(!remote::create_folder(share, "Music", "song.mp3", error) && error.find("A file") != std::string::npos);
    CHECK(!remote::create_folder(share, "Music", "bad:name", error));

    // Rename
    CHECK(remote::rename_item(share, "Music", "song.mp3", "tune.mp3", error));
    CHECK(share.files.count("Music/tune.mp3") && !share.files.count("Music/song.mp3"));
    CHECK(!remote::rename_item(share, "Music", "tune.mp3", "Album", error));  // name taken
    CHECK(share.files.count("Music/tune.mp3"));
    CHECK(remote::rename_item(share, "Music", "tune.mp3", "TUNE.mp3", error));  // case-only change
    CHECK(remote::rename_item(share, "Music", "TUNE.mp3", "TUNE.mp3", error));  // no change
    CHECK(!remote::rename_item(share, "Music", "TUNE.mp3", "a|b", error));

    // Delete a folder tree, counting as it goes.
    std::atomic<uint32_t> deleted{0};
    auto result = remote::delete_tree(share, "Music/Album", true, nullptr, &deleted);
    CHECK(result.ok && result.files_deleted == 2 && result.folders_deleted == 2 && deleted == 4);
    CHECK(!share.is_dir("Music/Album") && share.files.count("Music/TUNE.mp3"));

    // Delete a file.
    result = remote::delete_tree(share, "Music/TUNE.mp3", false);
    CHECK(result.ok && result.files_deleted == 1 && !share.files.count("Music/TUNE.mp3"));

    // Cancel before starting deletes nothing.
    share.files["Music/keep.mp3"] = "k";
    std::atomic<bool> cancel{true};
    result = remote::delete_tree(share, "Music", true, &cancel);
    CHECK(!result.ok && result.cancelled && share.files.count("Music/keep.mp3"));

    // Several items (marked in the browser): files and a folder, one result.
    share.files["Pics/a.jpg"] = "a";
    share.files["Pics/b.jpg"] = "b";
    share.files["Pics/c.jpg"] = "c";
    share.files["Pics/Trip/d.jpg"] = "d";
    share.files["Pics/Trip/e.jpg"] = "e";
    std::atomic<uint32_t> counted{0};
    result = remote::delete_items(share, "Pics",
                                  {remote::Entry{"a.jpg", false, 1, 0}, remote::Entry{"Trip", true, 0, 0}}, nullptr,
                                  &counted);
    CHECK(result.ok && result.files_deleted == 3 && result.folders_deleted == 1 && counted == 4);
    CHECK(!share.files.count("Pics/a.jpg") && !share.is_dir("Pics/Trip") && share.files.count("Pics/b.jpg"));

    // It stops at the first failure: what came before is gone, what follows stays.
    result = remote::delete_items(share, "Pics",
                                  {remote::Entry{"b.jpg", false, 1, 0}, remote::Entry{"missing.jpg", false, 1, 0},
                                   remote::Entry{"c.jpg", false, 1, 0}});
    CHECK(!result.ok && !result.cancelled && result.failed_item == "Pics/missing.jpg");
    CHECK(!share.files.count("Pics/b.jpg") && share.files.count("Pics/c.jpg"));

    // Items at the top of the share, and a cancel before starting.
    share.files["top.txt"] = "t";
    std::atomic<bool> stop{true};
    result = remote::delete_items(share, "", {remote::Entry{"top.txt", false, 1, 0}}, &stop);
    CHECK(!result.ok && result.cancelled && share.files.count("top.txt"));
    result = remote::delete_items(share, "", {remote::Entry{"top.txt", false, 1, 0}});
    CHECK(result.ok && !share.files.count("top.txt"));
}

void test_leftover_cleanup() {
    // A folder after uploads were interrupted (the app killed) at different points.
    MemoryFs share;
    const int64_t now = 1700000000 + 7200;  // two hours after the default file time
    share.files["Up/song.mp3"] = "new song";
    share.files["Up/song.mp3.netshares-old"] = "old song";      // replace finished, backup not deleted
    share.files["Up/photo.jpg.netshares-old"] = "the original";  // killed between moving aside and renaming
    share.files["Up/photo.jpg.netshares-part"] = "the new one";
    share.files["Up/big.bin.netshares-part"] = "half";          // killed mid-upload
    share.files["Up/busy.bin.netshares-part"] = "in progress";  // another device, right now
    share.mtimes["Up/busy.bin.netshares-part"] = now - 60;
    share.files["Up/fresh.txt.netshares-old"] = "moved aside a minute ago";
    share.mtimes["Up/fresh.txt.netshares-old"] = now - 60;
    share.files["Up/unknown.netshares-part"] = "no time";
    share.mtimes["Up/unknown.netshares-part"] = 0;
    share.files["Up/notes.netshares-part.txt"] = "not ours";    // only the suffix counts
    share.dirs.insert("Up/Folder.netshares-part");              // folders are never touched

    std::vector<remote::Entry> entries;
    std::string error;
    CHECK(share.list_dir("Up", entries, error));
    const auto result = remote::clean_up_leftovers(share, "Up", entries, now);
    CHECK(result.removed == 3);  // song's backup, photo's part, big's part
    CHECK(result.restored.size() == 1 && result.restored[0] == "photo.jpg");
    CHECK(share.files.count("Up/song.mp3") && !share.files.count("Up/song.mp3.netshares-old"));
    CHECK(share.files.count("Up/photo.jpg") && share.files["Up/photo.jpg"] == "the original");
    CHECK(!share.files.count("Up/photo.jpg.netshares-old") && !share.files.count("Up/photo.jpg.netshares-part"));
    CHECK(!share.files.count("Up/big.bin.netshares-part"));
    CHECK(share.files.count("Up/busy.bin.netshares-part") && share.files.count("Up/fresh.txt.netshares-old"));
    CHECK(share.files.count("Up/unknown.netshares-part") && share.files.count("Up/notes.netshares-part.txt"));
    CHECK(share.is_dir("Up/Folder.netshares-part"));

    // The listing matches what's there now.
    std::set<std::string> listed;
    for (const auto& entry : entries) listed.insert(entry.name);
    CHECK(listed.count("photo.jpg") && listed.count("song.mp3") && listed.count("busy.bin.netshares-part"));
    CHECK(!listed.count("photo.jpg.netshares-old") && !listed.count("big.bin.netshares-part"));
    CHECK(entries.size() == 7);

    // Nothing left to do: a second pass changes nothing.
    const auto again = remote::clean_up_leftovers(share, "Up", entries, now);
    CHECK(again.removed == 0 && again.restored.empty() && entries.size() == 7);

    // The share's top folder.
    share.files["top.bin.netshares-part"] = "x";
    CHECK(share.list_dir("", entries, error));
    CHECK(remote::clean_up_leftovers(share, "", entries, now).removed == 1 && !share.files.count("top.bin.netshares-part"));
}

void test_download_engine() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "netshares-download-tests";
    fs::remove_all(dir);

    MemoryFs share;
    share.files = {
        {"readme.txt", "hello world"},
        {"Movies/a.mkv", "0123456789abcdef"},
        {"Movies/Sci-Fi/b.mkv", "xyz"},
        {"Movies/Empty/.keep", ""},
        {"Other/c.txt", "not selected"},
    };
    std::vector<remote::Entry> root;
    std::string error;
    share.list_dir("", root, error);
    const auto pick = [&](const char* name) {
        for (const auto& e : root) if (e.name == name) return e;
        return remote::Entry{};
    };

    // Planning walks folders and totals sizes.
    remote::DownloadPlan plan;
    CHECK(remote::plan_download(share, "", {pick("readme.txt"), pick("Movies")}, dir.string(), plan, error));
    CHECK(plan.files.size() == 4);
    CHECK(plan.total_bytes == 11 + 16 + 3 + 0);
    CHECK(plan.conflicts == 0);
    CHECK(std::find(plan.folders.begin(), plan.folders.end(), "Movies/Sci-Fi") != plan.folders.end());

    // Download writes everything, in chunks, with no part files left.
    remote::TransferProgress progress;
    auto result = remote::run_download(share, plan, dir.string(), remote::ConflictPolicy::Replace, progress);
    CHECK(result.ok && result.transferred == 4);
    CHECK(read_file(dir / "readme.txt") == "hello world");
    CHECK(read_file(dir / "Movies/a.mkv") == "0123456789abcdef");
    CHECK(read_file(dir / "Movies/Sci-Fi/b.mkv") == "xyz");
    CHECK(fs::exists(dir / "Movies/Empty"));
    CHECK(progress.bytes_done == plan.total_bytes && progress.files_done == 4);
    CHECK(!has_part_files(dir));
#ifndef _WIN32
    CHECK(fs::last_write_time(dir / "readme.txt") != fs::file_time_type{});
#endif

    // Conflicts: now everything exists.
    write_file(dir / "readme.txt", "local edit");
    CHECK(remote::plan_download(share, "", {pick("readme.txt")}, dir.string(), plan, error));
    CHECK(plan.conflicts == 1);

    remote::TransferProgress skip_progress;
    result = remote::run_download(share, plan, dir.string(), remote::ConflictPolicy::Skip, skip_progress);
    CHECK(result.ok && result.skipped == 1 && result.transferred == 0);
    CHECK(read_file(dir / "readme.txt") == "local edit");

    remote::TransferProgress keep_progress;
    result = remote::run_download(share, plan, dir.string(), remote::ConflictPolicy::KeepBoth, keep_progress);
    CHECK(result.ok && result.transferred == 1);
    CHECK(read_file(dir / "readme.txt") == "local edit");
    CHECK(read_file(dir / "readme (1).txt") == "hello world");

    remote::TransferProgress replace_progress;
    result = remote::run_download(share, plan, dir.string(), remote::ConflictPolicy::Replace, replace_progress);
    CHECK(result.ok && read_file(dir / "readme.txt") == "hello world");

    // A failure halfway removes the part file and keeps the old file intact.
    write_file(dir / "readme.txt", "keep me");
    share.fail_reading = "readme.txt";
    remote::TransferProgress fail_progress;
    result = remote::run_download(share, plan, dir.string(), remote::ConflictPolicy::Replace, fail_progress);
    CHECK(!result.ok && !result.cancelled && result.error == "The connection to tower was lost");
    CHECK(result.failed_item == "readme.txt");
    CHECK(read_file(dir / "readme.txt") == "keep me");
    CHECK(!has_part_files(dir));
    share.fail_reading.clear();

    // Cancelling mid-file removes the part file too.
    fs::remove(dir / "readme.txt");
    remote::TransferProgress cancel_progress;
    share.cancel_after_first_chunk = &cancel_progress.cancel;
    result = remote::run_download(share, plan, dir.string(), remote::ConflictPolicy::Replace, cancel_progress);
    CHECK(result.cancelled && !result.ok);
    CHECK(!fs::exists(dir / "readme.txt"));
    CHECK(!has_part_files(dir));
    share.cancel_after_first_chunk = nullptr;

    // unique_name
    write_file(dir / "x" / "photo.jpg", "");
    write_file(dir / "x" / "photo (1).jpg", "");
    CHECK(remote::unique_name((dir / "x").string(), "photo.jpg") == "photo (2).jpg");
    CHECK(remote::unique_name((dir / "x").string(), "notes") == "notes (1)");

    CHECK(remote::free_space((dir / "does/not/exist/yet").string()) > 0);
    fs::remove_all(dir);
}

template <typename Predicate>
bool pump_until(remote::Worker& worker, Predicate done) {
    for (int i = 0; i < 200 && !done(); ++i) {
        worker.pump();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return done();
}

void test_worker_runs_jobs_off_thread_in_order() {
    auto fs = std::make_unique<FakeFs>();
    auto* fake = fs.get();
    remote::Worker worker(std::move(fs));

    std::vector<int> order;
    std::thread::id completion_thread;
    for (int i = 0; i < 5; ++i) {
        worker.post([i, &order, &completion_thread](remote::RemoteFs& remote_fs) -> remote::Worker::Completion {
            std::vector<remote::ShareInfo> shares;
            std::string error;
            remote_fs.list_shares({}, shares, error);
            return [i, &order, &completion_thread]() {
                order.push_back(i);
                completion_thread = std::this_thread::get_id();
            };
        });
    }
    CHECK(pump_until(worker, [&] { return order.size() == 5; }));
    CHECK((order == std::vector<int>{0, 1, 2, 3, 4}));
    CHECK(fake->last_thread != std::this_thread::get_id());      // job ran on the worker
    CHECK(completion_thread == std::this_thread::get_id());      // completion ran in pump()
}

void test_worker_survives_throwing_job() {
    remote::Worker worker(std::make_unique<FakeFs>());
    worker.post([](remote::RemoteFs&) -> remote::Worker::Completion { throw std::runtime_error("boom"); });
    bool ran = false;
    worker.post([&ran](remote::RemoteFs&) -> remote::Worker::Completion { return [&ran] { ran = true; }; });
    CHECK(pump_until(worker, [&] { return ran; }));
}

void test_worker_destructor_does_not_wait_for_a_stuck_job() {
    std::atomic<bool> release{false};
    const auto start = std::chrono::steady_clock::now();
    {
        remote::Worker worker(std::make_unique<FakeFs>());
        std::atomic<bool> started{false};
        worker.post([&release, &started](remote::RemoteFs&) -> remote::Worker::Completion {
            started = true;
            while (!release) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            return nullptr;
        });
        while (!started) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }  // destructor must return promptly while the job is still blocked
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(1));
    release = true;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

// --- Integration tests against a real SMB server ---------------------------

void test_smb(const std::string& host) {
    auto fs = remote::make_smb_fs();
    std::string error;

    remote::ConnectParams login;
    login.host = host;
    login.username = "nstest";
    login.password = "nstest-pass";

    std::vector<remote::ShareInfo> shares;
    CHECK(fs->list_shares(login, shares, error));
    const auto has_share = [&](const char* name) {
        return std::any_of(shares.begin(), shares.end(), [&](const auto& s) { return s.name == name; });
    };
    CHECK(has_share("nstest"));
    CHECK(has_share("nspublic"));
    CHECK(!has_share("IPC$"));
    CHECK(!has_share("print$"));

    auto wrong = login;
    wrong.password = "not-the-password";
    CHECK(!fs->list_shares(wrong, shares, error));
    CHECK(error == "Wrong username or password");

    login.share = "nstest";
    CHECK(fs->connect(login, error));
    std::vector<remote::Entry> entries;
    CHECK(fs->list_dir("", entries, error));
    const auto find = [&](const char* name) -> const remote::Entry* {
        for (const auto& e : entries) {
            if (e.name == name) return &e;
        }
        return nullptr;
    };
    CHECK(find("readme.txt") && !find("readme.txt")->is_dir && find("readme.txt")->size == 32);
    CHECK(find("Movies") && find("Movies")->is_dir);
    CHECK(!find(".") && !find(".."));

    CHECK(fs->list_dir("Documents", entries, error));
    CHECK(entries.size() == 150);

    CHECK(fs->list_dir("Movies/Sci-Fi", entries, error));  // nested path
    CHECK(entries.size() == 1 && entries[0].name == "trailer.mkv" && entries[0].size == 2400000);

    CHECK(!fs->list_dir("does-not-exist", entries, error));
    CHECK(contains(error, "Not found"));
    fs->disconnect();
    CHECK(!fs->connected());

    // Download a 3 MB file and a folder tree, then compare with the server's
    // files when they're on this machine (the local test server).
    {
        namespace fsys = std::filesystem;
        CHECK(fs->connect(login, error));
        const fsys::path dest = fsys::temp_directory_path() / "netshares-smb-download";
        fsys::remove_all(dest);
        CHECK(fs->list_dir("", entries, error));
        std::vector<remote::Entry> movies;
        for (const auto& e : entries) {
            if (e.name == "Movies") movies.push_back(e);
        }
        remote::DownloadPlan plan;
        CHECK(remote::plan_download(*fs, "", movies, dest.string(), plan, error));
        CHECK(plan.files.size() == 2 && plan.total_bytes == 3145728 + 2400000);
        remote::TransferProgress progress;
        const auto result = remote::run_download(*fs, plan, dest.string(), remote::ConflictPolicy::Replace, progress);
        CHECK(result.ok && result.transferred == 2);
        CHECK(progress.bytes_done == plan.total_bytes);
        const fsys::path server_root = "/srv/netshares-test/files";
        if (fsys::exists(server_root)) {
            CHECK(read_file(dest / "Movies/sample-3MB.bin") == read_file(server_root / "Movies/sample-3MB.bin"));
            CHECK(read_file(dest / "Movies/Sci-Fi/trailer.mkv") ==
                  read_file(server_root / "Movies/Sci-Fi/trailer.mkv"));
        }
        CHECK(!has_part_files(dest));
        fsys::remove_all(dest);
        fs->disconnect();
    }

    // Upload a file and a folder, replace one, compare on the server, clean up.
    {
        namespace fsys = std::filesystem;
        CHECK(fs->connect(login, error));
        const fsys::path local = fsys::temp_directory_path() / "netshares-smb-upload";
        fsys::remove_all(local);
        std::string big(1500000, '\0');
        for (std::size_t i = 0; i < big.size(); ++i) big[i] = static_cast<char>(i * 7 + 3);
        write_file(local / "big.bin", big);
        write_file(local / "Folder/inner/note.txt", "inner note");

        std::vector<remote::Entry> picked;
        CHECK(remote::list_local_dir(local.string(), picked, error));
        CHECK(fs->make_dir("upload-test", error));
        CHECK(fs->make_dir("upload-test", error));  // existing folder is fine

        remote::UploadPlan plan;
        CHECK(remote::plan_upload(*fs, local.string(), picked, "upload-test", plan, error));
        CHECK(plan.files.size() == 2 && plan.conflicts == 0);
        remote::TransferProgress progress;
        auto result = remote::run_upload(*fs, plan, "upload-test", remote::ConflictPolicy::Replace, progress);
        CHECK(result.ok && result.transferred == 2);

        // Upload again with Replace: exercises the real server's rename rules.
        write_file(local / "Folder/inner/note.txt", "replaced note");
        CHECK(remote::plan_upload(*fs, local.string(), picked, "upload-test", plan, error));
        CHECK(plan.conflicts == 2);
        remote::TransferProgress progress2;
        result = remote::run_upload(*fs, plan, "upload-test", remote::ConflictPolicy::Replace, progress2);
        CHECK(result.ok && result.transferred == 2);

        remote::Entry entry;
        bool exists = false;
        CHECK(fs->stat("upload-test/big.bin", entry, exists, error) && exists && entry.size == big.size());
        CHECK(fs->stat("upload-test/big.bin.netshares-part", entry, exists, error) && !exists);
        CHECK(fs->stat("upload-test/Folder/inner/note.txt.netshares-old", entry, exists, error) && !exists);
        CHECK(fs->free_space("") > 0);

        const fsys::path server_root = "/srv/netshares-test/files/upload-test";
        if (fsys::exists("/srv/netshares-test/files")) {
            CHECK(read_file(server_root / "big.bin") == big);
            CHECK(read_file(server_root / "Folder/inner/note.txt") == "replaced note");
        }

        CHECK(fs->remove_file("upload-test/big.bin", error));
        CHECK(fs->remove_file("upload-test/Folder/inner/note.txt", error));
        CHECK(fs->remove_dir("upload-test/Folder/inner", error));
        CHECK(fs->remove_dir("upload-test/Folder", error));
        CHECK(fs->remove_dir("upload-test", error));
        CHECK(fs->stat("upload-test", entry, exists, error) && !exists);
        fsys::remove_all(local);
        fs->disconnect();
    }

    // New folder, rename, delete a tree.
    {
        CHECK(fs->connect(login, error));
        CHECK(remote::create_folder(*fs, "", "ops-test", error));
        CHECK(!remote::create_folder(*fs, "", "ops-test", error));
        CHECK(remote::create_folder(*fs, "ops-test", "inner", error));
        auto writer = fs->open_write("ops-test/inner/file.txt", error);
        CHECK(writer && writer->write(reinterpret_cast<const uint8_t*>("hi"), 2, 0, error) && writer->finish(error));
        writer.reset();
        CHECK(remote::rename_item(*fs, "", "ops-test", "ops-renamed", error));
        CHECK(remote::rename_item(*fs, "ops-renamed", "inner", "INNER", error));  // case-only
        remote::Entry entry;
        bool exists = false;
        CHECK(fs->stat("ops-renamed/INNER/file.txt", entry, exists, error) && exists && entry.size == 2);
        const auto result = remote::delete_tree(*fs, "ops-renamed", true);
        CHECK(result.ok && result.files_deleted == 1 && result.folders_deleted == 2);
        CHECK(fs->stat("ops-renamed", entry, exists, error) && !exists);
        fs->disconnect();
    }

    // A share that requires SMB 3 encryption: the server refuses anything
    // unencrypted, so listing and reading prove the connection is encrypted.
    {
        auto encrypted = login;
        encrypted.share = "nsencrypted";
        CHECK(fs->connect(encrypted, error));
        CHECK(fs->list_dir("", entries, error) && !entries.empty());
        auto reader = fs->open_read("readme.txt", error);
        uint8_t buffer[64] = {};
        CHECK(reader && reader->read(buffer, sizeof(buffer), 0, error) == 32);
        reader.reset();
        fs->disconnect();
    }

    auto missing_share = login;
    missing_share.share = "no-such-share";
    CHECK(!fs->connect(missing_share, error));
    CHECK(contains(error, "Share not found"));

    remote::ConnectParams guest;
    guest.host = host;
    guest.guest = true;
    guest.share = "nspublic";
    CHECK(fs->connect(guest, error));
    CHECK(fs->list_dir("", entries, error));
    CHECK(entries.size() == 1 && entries[0].name == "welcome.txt");
    fs->disconnect();

    remote::ConnectParams refused = login;
    refused.host = "127.0.0.1";
    refused.port = 1;  // nothing listens here
    CHECK(!fs->connect(refused, error));
    CHECK(contains(error, "refused"));
}

// Against the server from scripts/test-sftp-setup.sh, through the router the
// app uses.
void test_sftp(const std::string& host, uint16_t port, const std::string& host_key) {
    namespace fsys = std::filesystem;
    auto fs = remote::make_remote_fs();
    std::string error;
    const fsys::path server_root = "/srv/netshares-test/files";
    const bool server_here = fsys::exists(server_root);

    remote::ConnectParams login;
    login.protocol = remote::Protocol::Sftp;
    login.host = host;
    login.port = port;
    login.username = "nstest";
    login.password = "nstest-pass";
    login.share = server_root.string();  // the start folder
    login.host_key = host_key;

    // Without known_hosts files: an unapproved key (none, or another one)
    // stops at the key, reporting the server's real fingerprint.
    {
        auto no_key = login;
        no_key.host_key.clear();
        CHECK(!fs->connect(no_key, error));
        CHECK(error.rfind("Unknown host key SHA256:", 0) == 0);
        auto problem = fs->host_key_problem();
        CHECK(problem.kind == remote::HostKeyProblem::Kind::Unknown);
        CHECK(problem.fingerprint == host_key && problem.key_type == "ssh-ed25519");
        auto wrong_key = login;
        wrong_key.host_key = "SHA256:AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA";
        CHECK(!fs->connect(wrong_key, error));
        CHECK(fs->host_key_problem().kind == remote::HostKeyProblem::Kind::Unknown);
    }

    // With known_hosts files, as the app uses them.
    {
        const fsys::path dir = fsys::temp_directory_path() / "netshares-known-hosts";
        fsys::remove_all(dir);
        fsys::create_directories(dir);
        remote::SftpOptions options;
        options.known_hosts = (dir / "known_hosts").string();
        options.user_known_hosts = (dir / "user_known_hosts").string();
        auto app_fs = remote::make_remote_fs(options);
        auto plain = login;
        plain.host_key.clear();
        const std::string name = port == 22 ? host : "[" + host + "]:" + std::to_string(port);

        // Unknown: refused, nothing saved.
        CHECK(!app_fs->connect(plain, error));
        CHECK(app_fs->host_key_problem().kind == remote::HostKeyProblem::Kind::Unknown);
        CHECK(!fsys::exists(options.known_hosts));

        // Approved: connects, and the key is saved under host:port.
        CHECK(app_fs->connect(login, error));
        CHECK(app_fs->host_key_problem().kind == remote::HostKeyProblem::Kind::None);
        const std::string saved = read_file(options.known_hosts);
        CHECK(saved.rfind(name + " ssh-ed25519 ", 0) == 0);

        // Known now: no approval needed.
        CHECK(app_fs->connect(plain, error));

        // Changed: a different saved key refuses, even with the right approval.
        const std::string other_key = "AAAAC3NzaC1lZDI1NTE5AAAAIAAA" + std::string(40, 'A');
        write_file(options.known_hosts, name + " ssh-ed25519 " + other_key + "\n");
        CHECK(!app_fs->connect(login, error));
        auto problem = app_fs->host_key_problem();
        CHECK(problem.kind == remote::HostKeyProblem::Kind::Changed && problem.fingerprint == host_key);
        CHECK(error == "The server's key has changed");
        CHECK(read_file(options.known_hosts) == name + " ssh-ed25519 " + other_key + "\n");  // untouched

        // Trusted in the user's own file only: connects, and nothing is
        // written to either file.
        fsys::remove(options.known_hosts);
        write_file(options.user_known_hosts, saved);
        CHECK(app_fs->connect(plain, error));
        CHECK(!fsys::exists(options.known_hosts));
        CHECK(read_file(options.user_known_hosts) == saved);

        app_fs->disconnect();
        fsys::remove_all(dir);
    }

    auto wrong = login;
    wrong.password = "not-the-password";
    CHECK(!fs->connect(wrong, error));
    CHECK(error == "Wrong username or password");

    auto missing_folder = login;
    missing_folder.share = "/srv/netshares-test/no-such-folder";
    CHECK(!fs->connect(missing_folder, error));
    CHECK(contains(error, "Folder not found"));

    auto refused = login;
    refused.host = "127.0.0.1";
    refused.port = 1;  // nothing listens here
    CHECK(!fs->connect(refused, error));
    CHECK(contains(error, "refused"));

    // Listing.
    CHECK(fs->connect(login, error));
    CHECK(fs->protocol() == remote::Protocol::Sftp && fs->connected_to(login));
    std::vector<remote::Entry> entries;
    CHECK(fs->list_dir("", entries, error));
    const auto find = [&](const char* name) -> const remote::Entry* {
        for (const auto& e : entries) {
            if (e.name == name) return &e;
        }
        return nullptr;
    };
    CHECK(find("readme.txt") && !find("readme.txt")->is_dir && find("readme.txt")->size == 32);
    CHECK(find("Movies") && find("Movies")->is_dir);
    CHECK(find("movies-link") && find("movies-link")->is_dir);  // a symlink, followed
    CHECK(find(".hidden-config"));
    CHECK(!find(".") && !find(".."));
    CHECK(fs->list_dir("Documents", entries, error) && entries.size() == 150);
    CHECK(fs->list_dir("movies-link/Sci-Fi", entries, error));
    CHECK(entries.size() == 1 && entries[0].name == "trailer.mkv" && entries[0].size == 2400000);
    CHECK(!fs->list_dir("does-not-exist", entries, error));
    CHECK(contains(error, "Not found"));

    // Reading: small reads (smaller than one answer), and jumping around.
    {
        const std::string expected = server_here ? read_file(server_root / "Movies/sample-3MB.bin") : "";
        auto reader = fs->open_read("Movies/sample-3MB.bin", error);
        CHECK(reader != nullptr);
        std::string got;
        uint8_t buffer[1000];
        for (;;) {
            const int64_t n = reader ? reader->read(buffer, sizeof(buffer), got.size(), error) : -1;
            if (n <= 0) {
                CHECK(n == 0);
                break;
            }
            got.append(reinterpret_cast<const char*>(buffer), static_cast<std::size_t>(n));
        }
        CHECK(got.size() == 3145728);
        if (server_here) {
            CHECK(got == expected);
            uint8_t chunk[4096];
            CHECK(reader->read(chunk, sizeof(chunk), 2000000, error) == 4096);
            CHECK(std::memcmp(chunk, expected.data() + 2000000, 4096) == 0);
            CHECK(reader->read(chunk, sizeof(chunk), 10, error) == 4096);
            CHECK(std::memcmp(chunk, expected.data() + 10, 4096) == 0);
        }
        CHECK(reader->read(buffer, sizeof(buffer), 3145728, error) == 0);
    }

    // Download a folder tree with the engine.
    {
        const fsys::path dest = fsys::temp_directory_path() / "netshares-sftp-download";
        fsys::remove_all(dest);
        CHECK(fs->list_dir("", entries, error));
        std::vector<remote::Entry> movies;
        for (const auto& e : entries) {
            if (e.name == "Movies") movies.push_back(e);
        }
        remote::DownloadPlan plan;
        CHECK(remote::plan_download(*fs, "", movies, dest.string(), plan, error));
        CHECK(plan.files.size() == 2 && plan.total_bytes == 3145728 + 2400000);
        remote::TransferProgress progress;
        const auto result = remote::run_download(*fs, plan, dest.string(), remote::ConflictPolicy::Replace, progress);
        CHECK(result.ok && result.transferred == 2);
        if (server_here) {
            CHECK(read_file(dest / "Movies/sample-3MB.bin") == read_file(server_root / "Movies/sample-3MB.bin"));
            CHECK(read_file(dest / "Movies/Sci-Fi/trailer.mkv") ==
                  read_file(server_root / "Movies/Sci-Fi/trailer.mkv"));
        }
        CHECK(!has_part_files(dest));
        fsys::remove_all(dest);
    }

    // Upload a file and a folder, then again with Replace; check, clean up.
    {
        const fsys::path local = fsys::temp_directory_path() / "netshares-sftp-upload";
        fsys::remove_all(local);
        std::string big(1500000, '\0');
        for (std::size_t i = 0; i < big.size(); ++i) big[i] = static_cast<char>(i * 7 + 3);
        write_file(local / "big.bin", big);
        write_file(local / "Folder/inner/note.txt", "inner note");

        std::vector<remote::Entry> picked;
        CHECK(remote::list_local_dir(local.string(), picked, error));
        CHECK(fs->make_dir("sftp-upload-test", error));
        CHECK(fs->make_dir("sftp-upload-test", error));  // existing folder is fine

        remote::UploadPlan plan;
        CHECK(remote::plan_upload(*fs, local.string(), picked, "sftp-upload-test", plan, error));
        CHECK(plan.files.size() == 2 && plan.conflicts == 0);
        remote::TransferProgress progress;
        auto result = remote::run_upload(*fs, plan, "sftp-upload-test", remote::ConflictPolicy::Replace, progress);
        CHECK(result.ok && result.transferred == 2);

        write_file(local / "Folder/inner/note.txt", "replaced note");
        CHECK(remote::plan_upload(*fs, local.string(), picked, "sftp-upload-test", plan, error));
        CHECK(plan.conflicts == 2);
        remote::TransferProgress progress2;
        result = remote::run_upload(*fs, plan, "sftp-upload-test", remote::ConflictPolicy::Replace, progress2);
        CHECK(result.ok && result.transferred == 2);

        remote::Entry entry;
        bool exists = false;
        CHECK(fs->stat("sftp-upload-test/big.bin", entry, exists, error) && exists && entry.size == big.size());
        CHECK(fs->stat("sftp-upload-test/big.bin.netshares-part", entry, exists, error) && !exists);
        CHECK(fs->stat("sftp-upload-test/Folder/inner/note.txt.netshares-old", entry, exists, error) && !exists);
        CHECK(fs->free_space("") > 0);
        if (server_here) {
            CHECK(read_file(server_root / "sftp-upload-test/big.bin") == big);
            CHECK(read_file(server_root / "sftp-upload-test/Folder/inner/note.txt") == "replaced note");
        }
        const auto removed = remote::delete_tree(*fs, "sftp-upload-test", true);
        CHECK(removed.ok && removed.files_deleted == 2 && removed.folders_deleted == 3);
        CHECK(fs->stat("sftp-upload-test", entry, exists, error) && !exists);
        fsys::remove_all(local);
    }

    // New folder (with a name Windows wouldn't allow), rename, delete.
    {
        CHECK(remote::create_folder(*fs, "", "sftp ops: test?", error));
        CHECK(!remote::create_folder(*fs, "", "sftp ops: test?", error));
        CHECK(remote::create_folder(*fs, "sftp ops: test?", "inner", error));
        auto writer = fs->open_write("sftp ops: test?/inner/file.txt", error);
        CHECK(writer && writer->write(reinterpret_cast<const uint8_t*>("hi"), 2, 0, error) && writer->finish(error));
        writer.reset();
        CHECK(!fs->remove_dir("sftp ops: test?/inner", error));
        CHECK(error == "Folder isn't empty");
        CHECK(remote::rename_item(*fs, "", "sftp ops: test?", "sftp-renamed", error));
        CHECK(remote::rename_item(*fs, "sftp-renamed", "inner", "INNER", error));  // case-only
        CHECK(fs->make_dir("sftp-renamed/other", error));
        CHECK(!fs->rename("sftp-renamed/other", "sftp-renamed/INNER", error));  // target exists
        CHECK(contains(error, "already exists"));
        remote::Entry entry;
        bool exists = false;
        CHECK(fs->stat("sftp-renamed/INNER/file.txt", entry, exists, error) && exists && entry.size == 2);
        const auto result = remote::delete_tree(*fs, "sftp-renamed", true);
        CHECK(result.ok && result.files_deleted == 1 && result.folders_deleted == 3);
        CHECK(fs->stat("sftp-renamed", entry, exists, error) && !exists);
    }

    // The home folder as the start (the test user has none: sshd starts in /).
    {
        auto home = login;
        home.share.clear();
        CHECK(fs->connect(home, error));
        CHECK(fs->list_dir("", entries, error) && !entries.empty());
    }

    fs->disconnect();
    CHECK(!fs->connected());
}

// Key-file logins, with the throwaway keys scripts/test-sftp-setup.sh makes.
void test_sftp_keys(const std::string& host, uint16_t port, const std::string& host_key) {
    const std::string keys = "/srv/netshares-test/keys";
    if (!std::filesystem::exists(keys + "/id_ed25519")) {
        std::printf("SFTP key tests skipped (run scripts/test-sftp-setup.sh again to make the test keys)\n");
        return;
    }
    auto fs = remote::make_remote_fs();
    std::string error;
    remote::ConnectParams login;
    login.protocol = remote::Protocol::Sftp;
    login.host = host;
    login.port = port;
    login.username = "nstest";
    login.share = "/srv/netshares-test/files";
    login.host_key = host_key;
    std::vector<remote::Entry> entries;

    // Without a passphrase, in OpenSSH's format and the older PEM one.
    login.key_file = keys + "/id_ed25519";
    CHECK(fs->connect(login, error));
    CHECK(fs->list_dir("", entries, error) && !entries.empty());
    login.key_file = keys + "/id_rsa_pem";
    CHECK(fs->connect(login, error));

    // With a passphrase: needed, checked, then accepted.
    login.key_file = keys + "/id_ed25519_pass";
    CHECK(!fs->connect(login, error));
    CHECK(error == "The key id_ed25519_pass needs its passphrase (or isn't a private key)");
    login.password = "not-the-passphrase";
    CHECK(!fs->connect(login, error));
    CHECK(error == "Wrong passphrase for the key id_ed25519_pass");
    CHECK(!contains(error, "not-the-passphrase"));
    login.password = "nstest-key-pass";
    CHECK(fs->connect(login, error));
    CHECK(fs->connected_to(login));
    auto by_password = login;
    by_password.key_file.clear();
    CHECK(!fs->connected_to(by_password));  // the key is part of the login

    // A key the server doesn't know. The account's password in the
    // passphrase field doesn't log in either: no fallback to passwords.
    login.key_file = keys + "/id_other";
    login.password = "nstest-pass";
    CHECK(!fs->connect(login, error));
    CHECK(error == "The server didn't accept this key for nstest");

    // Not a key at all, or no file.
    login.password.clear();
    login.key_file = keys + "/id_ed25519.pub";
    CHECK(!fs->connect(login, error));
    CHECK(contains(error, "isn't a private key"));
    login.key_file = keys + "/no-such-key";
    CHECK(!fs->connect(login, error));
    CHECK(error == "Key file not found: no-such-key");
    CHECK(!fs->connected());
}

} // namespace

void test_sftp_error_text() {
    using remote::describe_ssh_error;
    using remote::describe_sftp_status;
    CHECK(describe_ssh_error("Failed to connect: Connection refused", "pi") ==
          "pi refused the connection. Is SSH turned on?");
    CHECK(describe_ssh_error("Timeout connecting to 10.0.0.9", "10.0.0.9") == "10.0.0.9 didn't respond in time");
    CHECK(describe_ssh_error("Failed to resolve hostname nas (Name or service not known)", "nas") ==
          "Couldn't find nas. Try its IP address");
    CHECK(describe_ssh_error("Failed to connect: No route to host", "pi") ==
          "Can't reach pi. Check Wi-Fi and the address");
    CHECK(describe_ssh_error("Socket error: disconnected", "pi") == "The connection to pi was lost");
    CHECK(describe_ssh_error("kex error : no match for method encryption client->server", "pi") ==
          "pi and NetShares have no encryption method in common");
    CHECK(describe_ssh_error("", "pi") == "Couldn't connect to pi");
    CHECK(describe_ssh_error("Something new", "pi") == "Something new");

    CHECK(describe_sftp_status(2, true, "pi") == "Not found (it may have been moved or deleted)");
    CHECK(describe_sftp_status(3, true, "pi") == "Access denied");
    CHECK(describe_sftp_status(11, true, "pi") == "Something with that name already exists");
    CHECK(describe_sftp_status(4, true, "pi") == "The server refused (no reason given)");
    CHECK(describe_sftp_status(2, false, "pi") == "The connection to pi was lost");
}

void test_sftp_name_rules() {
    using remote::Protocol;
    using remote::validate_name;
    // Allowed on Linux servers, not on Windows ones.
    for (const char* name : {"a:b", "what?", "star*", "quote\"", "pipe|", "back\\slash", "<tag>", "trailing.",
                             "trailing "}) {
        CHECK(validate_name(name, Protocol::Sftp).empty());
        CHECK(!validate_name(name, Protocol::Smb).empty());
    }
    CHECK(validate_name("a/b", Protocol::Sftp) == "Names can't contain /");
    CHECK(!validate_name("", Protocol::Sftp).empty());
    CHECK(!validate_name("..", Protocol::Sftp).empty());
    CHECK(!validate_name("tab\there", Protocol::Sftp).empty());
    CHECK(!validate_name(std::string(256, 'x'), Protocol::Sftp).empty());
    CHECK(validate_name("photo.jpg").empty());  // SMB by default
}

// Records calls, for checking which backend the router uses.
class RecordingFs final : public remote::RemoteFs {
public:
    explicit RecordingFs(remote::Protocol protocol) : protocol_(protocol) {}
    remote::Protocol protocol_;
    bool is_connected = false;
    std::vector<std::string> calls;

    remote::Protocol protocol() const override { return protocol_; }
    bool list_shares(const remote::ConnectParams&, std::vector<remote::ShareInfo>&, std::string&) override {
        calls.push_back("list_shares");
        return true;
    }
    bool connect(const remote::ConnectParams&, std::string&) override {
        calls.push_back("connect");
        is_connected = true;
        return true;
    }
    void disconnect() override {
        calls.push_back("disconnect");
        is_connected = false;
    }
    bool connected() const override { return is_connected; }
    bool connected_to(const remote::ConnectParams&) const override { return is_connected; }
    bool list_dir(const std::string&, std::vector<remote::Entry>&, std::string&) override {
        calls.push_back("list_dir");
        return true;
    }
    std::unique_ptr<remote::RemoteReader> open_read(const std::string&, std::string&) override { return nullptr; }
    std::unique_ptr<remote::RemoteWriter> open_write(const std::string&, std::string&) override { return nullptr; }
    bool stat(const std::string&, remote::Entry&, bool& exists, std::string&) override {
        exists = false;
        return true;
    }
    bool make_dir(const std::string&, std::string&) override { return true; }
    bool rename(const std::string&, const std::string&, std::string&) override { return true; }
    bool remove_file(const std::string&, std::string&) override { return true; }
    bool remove_dir(const std::string&, std::string&) override { return true; }
    uint64_t free_space(const std::string&) override { return 0; }
};

void test_routing_fs() {
    auto smb_owned = std::make_unique<RecordingFs>(remote::Protocol::Smb);
    auto sftp_owned = std::make_unique<RecordingFs>(remote::Protocol::Sftp);
    RecordingFs& smb = *smb_owned;
    RecordingFs& sftp = *sftp_owned;
    auto router = remote::make_routing_fs(std::move(smb_owned), std::move(sftp_owned));
    std::string error;
    std::vector<remote::Entry> entries;

    remote::ConnectParams smb_params;
    smb_params.host = "tower";
    remote::ConnectParams sftp_params = smb_params;
    sftp_params.protocol = remote::Protocol::Sftp;

    // SMB: share list and connection go to the SMB backend.
    std::vector<remote::ShareInfo> shares;
    CHECK(router->list_shares(smb_params, shares, error));
    CHECK(router->connect(smb_params, error) && router->list_dir("", entries, error));
    CHECK(router->protocol() == remote::Protocol::Smb);
    CHECK(smb.calls == (std::vector<std::string>{"list_shares", "connect", "list_dir"}));
    CHECK(router->connected_to(smb_params) && !router->connected_to(sftp_params));

    // Switching to SFTP drops the SMB connection; later calls go to SFTP.
    CHECK(router->connect(sftp_params, error) && router->list_dir("", entries, error));
    CHECK(router->protocol() == remote::Protocol::Sftp);
    CHECK(!smb.is_connected && sftp.is_connected);
    CHECK(sftp.calls.back() == "list_dir" && smb.calls.back() == "disconnect");
    CHECK(router->connected_to(sftp_params) && !router->connected_to(smb_params));

    router->disconnect();
    CHECK(!router->connected() && !smb.is_connected && !sftp.is_connected);
}

void test_remove_partial_files() {
#ifndef _WIN32
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "netshares-partial-tests";
    const fs::path outside = fs::temp_directory_path() / "netshares-partial-outside";
    fs::remove_all(dir);
    fs::remove_all(outside);
    fs::create_directories(dir / "Movies" / "Sci-Fi");
    fs::create_directories(outside);
    const auto touch = [](const fs::path& path) { std::ofstream(path) << "x"; };

    touch(dir / "song.mp3.netshares-part");
    touch(dir / "Movies" / "Sci-Fi" / "b.mkv.netshares-part");
    touch(dir / "keep.txt");
    touch(dir / ".netshares-part");             // just the suffix: not ours
    touch(dir / "notes.netshares-part.txt");    // suffix in the middle
    fs::create_directory(dir / "folder.netshares-part");  // a folder, not a file
    touch(outside / "other.netshares-part");
    fs::create_directory_symlink(outside, dir / "link");  // never followed

    CHECK(remote::remove_partial_files(dir.string()) == 2);
    CHECK(!fs::exists(dir / "song.mp3.netshares-part"));
    CHECK(!fs::exists(dir / "Movies" / "Sci-Fi" / "b.mkv.netshares-part"));
    CHECK(fs::exists(dir / "keep.txt"));
    CHECK(fs::exists(dir / ".netshares-part"));
    CHECK(fs::exists(dir / "notes.netshares-part.txt"));
    CHECK(fs::is_directory(dir / "folder.netshares-part"));
    CHECK(fs::exists(outside / "other.netshares-part"));

    // Nothing left to do; a missing folder is fine.
    CHECK(remote::remove_partial_files(dir.string()) == 0);
    CHECK(remote::remove_partial_files((dir / "missing").string()) == 0);

    // The entry limit stops the walk early.
    touch(dir / "late.netshares-part");
    CHECK(remote::remove_partial_files(dir.string(), 0) == 0);

    fs::remove_all(dir);
    fs::remove_all(outside);
#endif
}

void test_trusted_certs() {
    // A throwaway self-signed certificate (no private key kept), with its
    // fingerprint and pin as the openssl command line computes them.
    const std::string pem =
        "-----BEGIN CERTIFICATE-----\n"
        "MIIBlDCCATmgAwIBAgIUY8cgZog34OIQ7x5NyvD+COsFxlUwCgYIKoZIzj0EAwIw\n"
        "HjEcMBoGA1UEAwwTbmV0c2hhcmVzLXVuaXQtdGVzdDAgFw0yNjExMzAxNjU1MTZa\n"
        "GA8yMTI2MTEwNjE2NTUxNlowHjEcMBoGA1UEAwwTbmV0c2hhcmVzLXVuaXQtdGVz\n"
        "dDBZMBMGByqGSM49AgEGCCqGSM49AwEHA0IABPwOjdiGzrFpZfM8f4WhxAW7KPpy\n"
        "4hBFxz+Q/Gr5ApHrjjZNPhssatXxzVKc/vTPwC2jk1EfdMr5cbo1j16CFYGjUzBR\n"
        "MB0GA1UdDgQWBBQrOmGCkCujuIWePAWpzXhzBxx+9zAfBgNVHSMEGDAWgBQrOmGC\n"
        "kCujuIWePAWpzXhzBxx+9zAPBgNVHRMBAf8EBTADAQH/MAoGCCqGSM49BAMCA0kA\n"
        "MEYCIQC3Bh4wo7nHcgMPi1k+MzoN9mQnix3nfANnpEzDYsX7MgIhAOthzqhh5Wpe\n"
        "LMbMroAe6jRab7pMU3XATfdA6x3vIMSu\n"
        "-----END CERTIFICATE-----\n";
    remote::TrustedCert identity;
    CHECK(remote::cert_identity(pem, identity));
    CHECK(identity.fingerprint == "15B0AC395624F8DA24F4403E30DD7DAD71951FE2CD9F379E823B7017780085F7");
    CHECK(identity.pin == "sha256//rSIn1IG6ACPExGDShUPqGQL2nkv2ZaPL3GXa9tgIn74=");
    CHECK(!remote::cert_identity("not a certificate", identity));

    // The file: add, find, replace, forget, count.
    namespace fsys = std::filesystem;
    const fsys::path dir = fsys::temp_directory_path() / "netshares-trusted-certs";
    fsys::remove_all(dir);
    const std::string path = (dir / "config" / "trusted_certs").string();
    std::string error;
    remote::TrustedCert found;
    CHECK(remote::trusted_cert_name("NAS.local", 5006) == "nas.local:5006");
    CHECK(remote::trusted_cert_name("fe80::1", 443) == "[fe80::1]:443");
    CHECK(!remote::find_trusted_cert(path, "nas", 443, found));
    CHECK(remote::count_trusted_certs(path) == 0);
    CHECK(remote::add_trusted_cert(path, "NAS", 443, identity, error));
    struct stat info {};
    CHECK(::stat(path.c_str(), &info) == 0 && (info.st_mode & 0777) == 0600);
    CHECK(remote::find_trusted_cert(path, "nas", 443, found) && found.pin == identity.pin &&
          found.fingerprint == identity.fingerprint);
    CHECK(!remote::find_trusted_cert(path, "nas", 5006, found));  // another port is another server
    remote::TrustedCert other{"sha256//other=", "AB"};
    CHECK(remote::add_trusted_cert(path, "pi", 8443, other, error));
    CHECK(remote::add_trusted_cert(path, "nas", 443, other, error));  // replaces
    CHECK(remote::count_trusted_certs(path) == 2);
    CHECK(remote::find_trusted_cert(path, "nas", 443, found) && found.pin == "sha256//other=");
    CHECK(!remote::add_trusted_cert(path, "x", 1, remote::TrustedCert{"sha256//a b", "c"}, error));
    CHECK(remote::forget_trusted_cert(path, "NAS", 443, error));
    CHECK(!remote::find_trusted_cert(path, "nas", 443, found) && remote::find_trusted_cert(path, "pi", 8443, found));
    CHECK(remote::forget_trusted_cert(path, "nas", 443, error));  // already gone: fine
    CHECK(remote::forget_all_trusted_certs(path, error) && !fsys::exists(path));
    CHECK(remote::forget_all_trusted_certs(path, error));
    fsys::remove_all(dir);
}

void test_dav_protocol() {
    using remote::DavResource;
    std::vector<DavResource> found;
    std::string error;

    // Nextcloud style: "d:" prefix, extra namespaces, encoded hrefs, quota -3.
    const std::string nextcloud =
        "<?xml version=\"1.0\"?>\n"
        "<d:multistatus xmlns:d=\"DAV:\" xmlns:s=\"http://sabredav.org/ns\" xmlns:oc=\"http://owncloud.org/ns\">"
        "<d:response><d:href>/remote.php/dav/files/me/</d:href><d:propstat><d:prop>"
        "<d:getlastmodified>Mon, 30 Nov 2026 16:10:10 GMT</d:getlastmodified>"
        "<d:resourcetype><d:collection/></d:resourcetype><d:quota-available-bytes>-3</d:quota-available-bytes>"
        "</d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>"
        "<d:response><d:href>/remote.php/dav/files/me/Nextcloud%20Manual.pdf</d:href><d:propstat><d:prop>"
        "<d:getlastmodified>Mon, 30 Nov 2026 16:12:09 GMT</d:getlastmodified>"
        "<d:getcontentlength>30411600</d:getcontentlength><d:resourcetype/>"
        "</d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat>"
        "<d:propstat><d:prop><d:quota-available-bytes/></d:prop>"
        "<d:status>HTTP/1.1 404 Not Found</d:status></d:propstat></d:response>"
        "<d:response><d:href>/remote.php/dav/files/me/Photos/</d:href><d:propstat><d:prop>"
        "<d:resourcetype><d:collection/></d:resourcetype><d:quota-available-bytes>1048576</d:quota-available-bytes>"
        "</d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>"
        "</d:multistatus>";
    CHECK(remote::parse_multistatus(nextcloud, found, error));
    CHECK(found.size() == 3);
    if (found.size() == 3) {
        CHECK(found[0].path == "/remote.php/dav/files/me" && found[0].is_dir && found[0].quota_available == -3);
        CHECK(found[0].modified == 1796055010);  // 2026-11-30 16:10:10 UTC
        CHECK(found[1].path == "/remote.php/dav/files/me/Nextcloud Manual.pdf" && !found[1].is_dir);
        CHECK(found[1].size == 30411600 && found[1].quota_available == -1);  // the 404 propstat doesn't count
        CHECK(found[2].is_dir && found[2].quota_available == 1048576);
    }

    // Apache style: other prefixes, an absolute href, non-ASCII names, a
    // property only in a 404 propstat.
    const std::string apache =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
        "<D:multistatus xmlns:D=\"DAV:\" xmlns:ns0=\"DAV:\">"
        "<D:response xmlns:lp1=\"DAV:\"><D:href>http://nas:8080/dav/M%C3%BCsik%20%26%20more/</D:href>"
        "<D:propstat><D:prop><lp1:resourcetype><D:collection/></lp1:resourcetype></D:prop>"
        "<D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>"
        "<D:response><D:href>/dav/M%C3%BCsik%20%26%20more/a%2Bb.txt</D:href>"
        "<D:propstat><D:prop><lp1:getcontentlength xmlns:lp1=\"DAV:\">5</lp1:getcontentlength>"
        "<D:resourcetype/></D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat>"
        "<D:propstat><D:prop><D:getcontentlength>999</D:getcontentlength></D:prop>"
        "<D:status>HTTP/1.1 404 Not Found</D:status></D:propstat></D:response>"
        "</D:multistatus>";
    CHECK(remote::parse_multistatus(apache, found, error));
    CHECK(found.size() == 2);
    if (found.size() == 2) {
        CHECK(found[0].path == "/dav/M\xC3\xBCsik & more" && found[0].is_dir);
        CHECK(found[1].path == "/dav/M\xC3\xBCsik & more/a+b.txt" && found[1].size == 5);
    }

    CHECK(!remote::parse_multistatus("<html>nope", found, error) && found.empty());
    CHECK(!remote::parse_multistatus("<html><body>Login</body></html>", found, error));
    CHECK(error == "The server's answer isn't a WebDAV listing");

    // Paths.
    CHECK(remote::encode_path("/a b/M\xC3\xBCsik/x+y&z.txt") == "/a%20b/M%C3%BCsik/x%2By%26z.txt");
    CHECK(remote::encode_path("/keep-this_.~/") == "/keep-this_.~/");
    CHECK(remote::decode_path("a%20b%2") == "a b%2" && remote::decode_path("%zz") == "%zz");
    CHECK(remote::href_path("https://h/dav//x/") == "/dav/x");
    CHECK(remote::href_path("/") == "/" && remote::href_path("") == "/");
    CHECK(remote::normalize_root("remote.php/dav/files/me/") == "/remote.php/dav/files/me");
    CHECK(remote::normalize_root("") == "/" && remote::normalize_root(" / ") == "/");
    CHECK(remote::decode_path(remote::encode_path("100% sure?#")) == "100% sure?#");

    // Dates.
    CHECK(remote::parse_http_date("Thu, 01 Jan 1970 00:00:00 GMT") == 0);
    CHECK(remote::parse_http_date("Sat, 29 Feb 2020 12:00:00 GMT") == 1582977600);
    CHECK(remote::parse_http_date("Mon, 30 Nov 2026 16:10:10 GMT") == 1796055010);
    CHECK(remote::parse_http_date("yesterday") == 0 && remote::parse_http_date("") == 0);

    // A pasted URL.
    bool tls = false;
    std::string host;
    std::string path;
    CHECK(remote::split_dav_url("https://cloud.example.com/remote.php/dav/files/me/", tls, host, path));
    CHECK(tls && host == "cloud.example.com" && path == "/remote.php/dav/files/me");
    CHECK(remote::split_dav_url("http://nas:5005", tls, host, path) && !tls && host == "nas:5005" && path == "/");
    CHECK(remote::split_dav_url(" https://me@cloud/dav ", tls, host, path) && host == "cloud" && path == "/dav");
    CHECK(!remote::split_dav_url("cloud.example.com", tls, host, path));
    CHECK(!remote::split_dav_url("ftp://x/", tls, host, path));
    CHECK(!remote::split_dav_url("https:///path", tls, host, path));

    // Error text.
    CHECK(remote::describe_http_status(401, "cloud") == "Wrong username or password");
    CHECK(remote::describe_http_status(413, "cloud") == "Too big for this server (or a proxy in front of it)");
    CHECK(remote::describe_http_status(301, "cloud") == "cloud redirected elsewhere: check the path");
    CHECK(remote::describe_http_status(418, "cloud") == "The server answered 418");
    CHECK(remote::describe_curl_error(6, "", "cloud") == "Couldn't find cloud. Try its IP address");
    CHECK(remote::describe_curl_error(60, "", "cloud") == "cloud's certificate isn't trusted");
    CHECK(remote::describe_curl_error(99, "odd", "cloud") == "odd");
}

// WebDAV, against any server: everything it checks happens in its own
// folder ("netshares-dav-test"), so it also runs against a real Nextcloud.
void test_webdav_operations(const remote::ConnectParams& login, const char* label) {
    namespace fsys = std::filesystem;
    auto fs = remote::make_remote_fs();
    std::string error;
    remote::Entry entry;
    bool exists = false;
    const std::string dir = "netshares-dav-test";

    auto wrong = login;
    wrong.password = "not-the-password";
    CHECK(!fs->connect(wrong, error));
    CHECK(error == "Wrong username or password");
    auto missing = login;
    missing.share = login.share + "/no-such-folder";
    CHECK(!fs->connect(missing, error));
    CHECK(contains(error, "Folder not found"));

    CHECK(fs->connect(login, error));
    CHECK(fs->protocol() == remote::Protocol::WebDav && fs->connected_to(login));
    if (fs->stat(dir, entry, exists, error) && exists) {
        remote::delete_tree(*fs, dir, entry.is_dir);  // left over from a failed run
    }
    CHECK(fs->stat(dir, entry, exists, error) && !exists);
    CHECK(fs->make_dir(dir, error));
    CHECK(fs->make_dir(dir, error));  // an existing folder is fine
    CHECK(fs->stat(dir, entry, exists, error) && exists && entry.is_dir);

    // Upload a file and a folder with the engine, then again with Replace.
    const fsys::path local = fsys::temp_directory_path() / "netshares-dav-upload";
    fsys::remove_all(local);
    std::string big(1500000, '\0');
    for (std::size_t i = 0; i < big.size(); ++i) big[i] = static_cast<char>(i * 7 + 3);
    write_file(local / "big.bin", big);
    write_file(local / "Folder/inner/note.txt", "inner note");
    write_file(local / "Folder/empty.txt", "");
    std::vector<remote::Entry> picked;
    CHECK(remote::list_local_dir(local.string(), picked, error));
    remote::UploadPlan plan;
    CHECK(remote::plan_upload(*fs, local.string(), picked, dir, plan, error));
    CHECK(plan.files.size() == 3 && plan.conflicts == 0);
    remote::TransferProgress progress;
    auto result = remote::run_upload(*fs, plan, dir, remote::ConflictPolicy::Replace, progress);
    CHECK(result.ok && result.transferred == 3);
    if (!result.ok) {
        std::fprintf(stderr, "  %s upload: %s (%s)\n", label, result.error.c_str(), result.failed_item.c_str());
    }
    write_file(local / "Folder/inner/note.txt", "replaced note");
    CHECK(remote::plan_upload(*fs, local.string(), picked, dir, plan, error));
    CHECK(plan.conflicts == 3);
    remote::TransferProgress progress2;
    result = remote::run_upload(*fs, plan, dir, remote::ConflictPolicy::Replace, progress2);
    CHECK(result.ok && result.transferred == 3);
    CHECK(fs->stat(dir + "/big.bin", entry, exists, error) && exists && entry.size == big.size() && !entry.is_dir);
    CHECK(fs->stat(dir + "/big.bin.netshares-part", entry, exists, error) && !exists);
    CHECK(fs->stat(dir + "/Folder/inner/note.txt.netshares-old", entry, exists, error) && !exists);
    std::vector<remote::Entry> entries;
    CHECK(fs->list_dir(dir, entries, error) && entries.size() == 2);

    // Download it back with the engine and compare.
    {
        const fsys::path dest = fsys::temp_directory_path() / "netshares-dav-download";
        fsys::remove_all(dest);
        remote::DownloadPlan down;
        CHECK(remote::plan_download(*fs, "", {remote::Entry{dir, true, 0, 0}}, dest.string(), down, error));
        CHECK(down.files.size() == 3 && down.total_bytes == big.size() + 13);
        remote::TransferProgress progress3;
        const auto got = remote::run_download(*fs, down, dest.string(), remote::ConflictPolicy::Replace, progress3);
        CHECK(got.ok && got.transferred == 3);
        CHECK(read_file(dest / dir / "big.bin") == big);
        CHECK(read_file(dest / dir / "Folder/inner/note.txt") == "replaced note");
        CHECK(fsys::exists(dest / dir / "Folder/empty.txt") && read_file(dest / dir / "Folder/empty.txt").empty());
        CHECK(!has_part_files(dest));
        fsys::remove_all(dest);
    }

    // Reads out of order restart the download at that offset.
    {
        auto reader = fs->open_read(dir + "/big.bin", error);
        CHECK(reader != nullptr);
        uint8_t chunk[4096];
        if (reader) {
            CHECK(reader->read(chunk, sizeof(chunk), 1000000, error) == 4096);
            CHECK(std::memcmp(chunk, big.data() + 1000000, 4096) == 0);
            CHECK(reader->read(chunk, sizeof(chunk), 10, error) == 4096);
            CHECK(std::memcmp(chunk, big.data() + 10, 4096) == 0);
        }
        auto absent = fs->open_read(dir + "/no-such-file", error);
        CHECK(!absent || absent->read(chunk, sizeof(chunk), 0, error) < 0);
        CHECK(contains(error, "Not found"));
    }

    // An upload without a known size (chunked), and one that gets the size wrong.
    {
        error.clear();
        auto writer = fs->open_write(dir + "/chunked.txt", error);
        CHECK(writer && writer->write(reinterpret_cast<const uint8_t*>("hello "), 6, 0, error) &&
              writer->write(reinterpret_cast<const uint8_t*>("there"), 5, 6, error) && writer->finish(error));
        if (!error.empty()) std::fprintf(stderr, "  %s chunked upload: %s\n", label, error.c_str());
        writer.reset();
        CHECK(fs->stat(dir + "/chunked.txt", entry, exists, error) && exists && entry.size == 11);
        auto sized = fs->open_write_sized(dir + "/short.txt", 10, error);
        CHECK(sized && sized->write(reinterpret_cast<const uint8_t*>("abc"), 3, 0, error) && !sized->finish(error));
        CHECK(error == "The file changed while uploading");
    }

    // Folder and file names with characters that need encoding.
    const std::string odd = "Ops #1 & 100% \xC3\xBC+(x)";
    error.clear();
    CHECK(remote::create_folder(*fs, dir, odd, error));
    if (!error.empty()) std::fprintf(stderr, "  %s create_folder: %s\n", label, error.c_str());
    CHECK(!remote::create_folder(*fs, dir, odd, error));
    {
        auto writer = fs->open_write_sized(dir + "/" + odd + "/a file.txt", 2, error);
        CHECK(writer && writer->write(reinterpret_cast<const uint8_t*>("hi"), 2, 0, error) && writer->finish(error));
    }
    CHECK(fs->list_dir(dir + "/" + odd, entries, error) && entries.size() == 1 && entries[0].name == "a file.txt");
    CHECK(!fs->remove_dir(dir + "/" + odd, error));
    CHECK(error == "Folder isn't empty");

    // Rename: plain, case-only, onto an existing name (refused).
    CHECK(remote::rename_item(*fs, dir, odd, "renamed", error));
    CHECK(remote::rename_item(*fs, dir + "/renamed", "a file.txt", "A File.txt", error));
    CHECK(fs->stat(dir + "/renamed/A File.txt", entry, exists, error) && exists && entry.size == 2);
    CHECK(fs->stat(dir + "/renamed/a file.txt.netshares-rename", entry, exists, error) && !exists);
    CHECK(!fs->rename(dir + "/chunked.txt", dir + "/big.bin", error));
    CHECK(contains(error, "already exists"));
    CHECK(fs->stat(dir + "/big.bin", entry, exists, error) && exists && entry.size == big.size());  // untouched

    // Delete everything.
    CHECK(fs->remove_file(dir + "/chunked.txt", error));
    const auto removed = remote::delete_tree(*fs, dir, true);
    CHECK(removed.ok);
    if (!removed.ok) {
        std::fprintf(stderr, "  %s delete: %s (%s)\n", label, removed.error.c_str(), removed.failed_item.c_str());
    }
    CHECK(fs->stat(dir, entry, exists, error) && !exists);
    fs->free_space("");  // any answer, but it mustn't fail or hang
    fs->disconnect();
    fsys::remove_all(local);
}

// Against the Apache server from scripts/test-webdav-setup.sh.
void test_webdav_apache(const std::string& host) {
    remote::ConnectParams login;
    login.protocol = remote::Protocol::WebDav;
    login.host = host;
    login.port = 8081;
    login.tls = false;
    login.share = "/dav";
    login.username = "nstest";
    login.password = "nstest-pass";

    // The test files are there, with the right names and sizes.
    auto fs = remote::make_remote_fs();
    std::string error;
    CHECK(fs->connect(login, error));
    std::vector<remote::Entry> entries;
    CHECK(fs->list_dir("", entries, error));
    const auto find = [&](const char* name) -> const remote::Entry* {
        for (const auto& e : entries) {
            if (e.name == name) return &e;
        }
        return nullptr;
    };
    CHECK(find("readme.txt") && !find("readme.txt")->is_dir && find("readme.txt")->size == 32);
    CHECK(find("readme.txt") && find("readme.txt")->modified > 1700000000);
    CHECK(find("Movies") && find("Movies")->is_dir);
    CHECK(find(".hidden-config"));
    CHECK(fs->list_dir("Documents", entries, error) && entries.size() == 150);
    CHECK(fs->list_dir("Movies/Sci-Fi", entries, error));
    CHECK(entries.size() == 1 && entries[0].name == "trailer.mkv" && entries[0].size == 2400000);
    fs->disconnect();

    test_webdav_operations(login, "apache");
}

// HTTPS with the Apache server's self-signed certificate: asked about,
// trusted, pinned; a different saved key refuses. Like test_sftp's host keys.
void test_webdav_certificates(const std::string& host) {
    namespace fsys = std::filesystem;
    std::string error;
    remote::TrustedCert expected;
    const std::string cert_file = "/srv/netshares-test/dav/tls/cert.pem";
    const bool cert_here = fsys::exists(cert_file);
    if (cert_here) {
        CHECK(remote::cert_identity(read_file(cert_file), expected));
    }

    remote::ConnectParams login;
    login.protocol = remote::Protocol::WebDav;
    login.host = host;
    login.port = 8443;
    login.tls = true;
    login.share = "/dav";
    login.username = "nstest";
    login.password = "nstest-pass";

    // Without a trusted list: stops at the certificate, reporting it.
    {
        auto fs = remote::make_remote_fs();
        CHECK(!fs->connect(login, error));
        CHECK(contains(error, "isn't from a known authority"));
        const auto problem = fs->host_key_problem();
        CHECK(problem.kind == remote::HostKeyProblem::Kind::Unknown && problem.key_type == "certificate");
        CHECK(problem.fingerprint.size() == 64);
        if (cert_here) {
            CHECK(problem.fingerprint == expected.fingerprint);
        }
        auto wrong = login;
        wrong.host_key = std::string(64, 'A');
        CHECK(!fs->connect(wrong, error));
        CHECK(fs->host_key_problem().kind == remote::HostKeyProblem::Kind::Unknown);
        // Approved for this session only: connects, nothing saved anywhere.
        auto approved = login;
        approved.host_key = problem.fingerprint;
        CHECK(fs->connect(approved, error));
        CHECK(fs->host_key_problem().kind == remote::HostKeyProblem::Kind::None);
    }

    // With the trusted list, as the app uses it.
    const fsys::path dir = fsys::temp_directory_path() / "netshares-dav-certs";
    fsys::remove_all(dir);
    remote::WebDavOptions options;
    options.trusted_certs = (dir / "trusted_certs").string();
    auto fs = remote::make_remote_fs({}, options);
    CHECK(!fs->connect(login, error));
    const std::string fingerprint = fs->host_key_problem().fingerprint;
    CHECK(!fsys::exists(options.trusted_certs));  // nothing saved without approval
    auto approved = login;
    approved.host_key = fingerprint;
    CHECK(fs->connect(approved, error));
    remote::TrustedCert saved;
    CHECK(remote::find_trusted_cert(options.trusted_certs, host, 8443, saved) && saved.fingerprint == fingerprint);

    // Pinned now: no approval needed, and transfers use the pin too.
    CHECK(fs->connect(login, error));
    std::vector<remote::Entry> entries;
    CHECK(fs->list_dir("", entries, error) && !entries.empty());
    {
        auto reader = fs->open_read("readme.txt", error);
        uint8_t buffer[64];
        CHECK(reader && reader->read(buffer, sizeof(buffer), 0, error) == 32);
    }
    auto wrong_password = login;
    wrong_password.password = "not-the-password";
    CHECK(!fs->connect(wrong_password, error));
    CHECK(error == "Wrong username or password");

    // Changed: a different saved key refuses, even with an approval.
    remote::TrustedCert other{"sha256//AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=", std::string(64, 'B')};
    CHECK(remote::add_trusted_cert(options.trusted_certs, host, 8443, other, error));
    CHECK(!fs->connect(approved, error));
    CHECK(error == "The server's certificate has changed");
    const auto problem = fs->host_key_problem();
    CHECK(problem.kind == remote::HostKeyProblem::Kind::Changed && problem.fingerprint == fingerprint);
    CHECK(remote::find_trusted_cert(options.trusted_certs, host, 8443, saved) && saved.pin == other.pin);  // untouched

    // Forgotten: asked about again.
    CHECK(remote::forget_trusted_cert(options.trusted_certs, host, 8443, error));
    CHECK(!fs->connect(login, error));
    CHECK(fs->host_key_problem().kind == remote::HostKeyProblem::Kind::Unknown);
    fs->disconnect();
    fsys::remove_all(dir);
}

int main() {
    test_describe_error();
    test_nt_status_from_text();
    test_sort_and_filter();
    test_formatting_and_paths();
    test_leftover_cleanup();
    test_download_engine();
    test_remove_partial_files();
    test_sftp_error_text();
    test_sftp_name_rules();
    test_trusted_certs();
    test_dav_protocol();
    test_routing_fs();
    test_upload_engine();
    test_file_ops();
    test_worker_runs_jobs_off_thread_in_order();
    test_worker_survives_throwing_job();
    test_worker_destructor_does_not_wait_for_a_stuck_job();

    if (const char* host = std::getenv("NETSHARES_TEST_SMB_HOST"); host && *host) {
        test_smb(host);
        std::printf("SMB integration tests ran against %s\n", host);
    } else {
        std::printf("SMB integration tests skipped (set NETSHARES_TEST_SMB_HOST)\n");
    }

    if (const char* host = std::getenv("NETSHARES_TEST_SFTP_HOST"); host && *host) {
        const char* key = std::getenv("NETSHARES_TEST_SFTP_HOST_KEY");
        const char* port = std::getenv("NETSHARES_TEST_SFTP_PORT");
        if (!key || !*key) {
            std::fprintf(stderr, "NETSHARES_TEST_SFTP_HOST_KEY is required (scripts/test-sftp-setup.sh prints it)\n");
            ++failures;
        } else {
            test_sftp(host, port && *port ? static_cast<uint16_t>(std::atoi(port)) : 2222, key);
            test_sftp_keys(host, port && *port ? static_cast<uint16_t>(std::atoi(port)) : 2222, key);
            std::printf("SFTP integration tests ran against %s\n", host);
        }
    } else {
        std::printf("SFTP integration tests skipped (set NETSHARES_TEST_SFTP_HOST)\n");
    }

    if (const char* host = std::getenv("NETSHARES_TEST_WEBDAV_HOST"); host && *host) {
        test_webdav_apache(host);
        test_webdav_certificates(host);
        std::printf("WebDAV integration tests ran against %s\n", host);
    } else {
        std::printf("WebDAV integration tests skipped (set NETSHARES_TEST_WEBDAV_HOST)\n");
    }

    // A real server, e.g. a Nextcloud (the test makes and removes its own folder):
    //   NETSHARES_TEST_WEBDAV_URL=https://cloud/remote.php/dav/files/test/ NETSHARES_TEST_WEBDAV_USER=test
    // with the password in ~/.config/netshares-test/webdav-password.
    if (const char* url = std::getenv("NETSHARES_TEST_WEBDAV_URL"); url && *url) {
        remote::ConnectParams login;
        login.protocol = remote::Protocol::WebDav;
        std::string host_port;
        if (!remote::split_dav_url(url, login.tls, host_port, login.share)) {
            std::fprintf(stderr, "NETSHARES_TEST_WEBDAV_URL isn't an http(s) URL\n");
            ++failures;
        } else {
            login.port = login.tls ? 443 : 80;
            if (const auto colon = host_port.rfind(':'); colon != std::string::npos) {
                login.port = static_cast<uint16_t>(std::atoi(host_port.c_str() + colon + 1));
                host_port.resize(colon);
            }
            login.host = host_port;
            const char* user = std::getenv("NETSHARES_TEST_WEBDAV_USER");
            login.username = user ? user : "";
            const char* home = std::getenv("HOME");
            login.password = read_file(std::string(home ? home : ".") + "/.config/netshares-test/webdav-password");
            while (!login.password.empty() && (login.password.back() == '\n' || login.password.back() == '\r')) {
                login.password.pop_back();
            }
            test_webdav_operations(login, "url");
            std::printf("WebDAV integration tests ran against %s\n", url);
        }
    }

    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("all remote tests passed\n");
    return 0;
}
