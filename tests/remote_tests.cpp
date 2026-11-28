/*
 * SPDX-License-Identifier: MIT
 *
 * Tests for the remote layer.
 *
 * Unit tests always run. SMB integration tests run only when
 * NETSHARES_TEST_SMB_HOST is set, against the test server from
 * scripts/test-samba-setup.sh (shares "nstest" and "nspublic", user
 * nstest / nstest-pass).
 */

#include "error_text.h"
#include "remote_fs.h"
#include "worker.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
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

// RemoteFs that records which thread it was called on.
class FakeFs final : public remote::RemoteFs {
public:
    std::thread::id last_thread;
    bool list_shares(const remote::ConnectParams&, std::vector<remote::ShareInfo>& shares, std::string&) override {
        last_thread = std::this_thread::get_id();
        shares = {{"media", ""}};
        return true;
    }
    bool connect(const remote::ConnectParams&, std::string&) override { return true; }
    void disconnect() override {}
    bool connected() const override { return true; }
    bool list_dir(const std::string&, std::vector<remote::Entry>&, std::string&) override { return true; }
};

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

    CHECK(fs->list_dir("Movies/Sci-Fi", entries, error));
    CHECK(entries.empty());

    CHECK(!fs->list_dir("does-not-exist", entries, error));
    CHECK(contains(error, "Not found"));
    fs->disconnect();
    CHECK(!fs->connected());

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

} // namespace

int main() {
    test_describe_error();
    test_nt_status_from_text();
    test_worker_runs_jobs_off_thread_in_order();
    test_worker_survives_throwing_job();
    test_worker_destructor_does_not_wait_for_a_stuck_job();

    if (const char* host = std::getenv("NETSHARES_TEST_SMB_HOST"); host && *host) {
        test_smb(host);
        std::printf("SMB integration tests ran against %s\n", host);
    } else {
        std::printf("SMB integration tests skipped (set NETSHARES_TEST_SMB_HOST)\n");
    }

    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("all remote tests passed\n");
    return 0;
}
