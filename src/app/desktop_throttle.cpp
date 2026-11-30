/*
 * SPDX-License-Identifier: MIT
 */

#include "desktop_throttle.h"

#if USE_DESKTOP

#include "logger.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <thread>
#include <utility>

namespace app {
namespace {

using Clock = std::chrono::steady_clock;

// Sleeps so that `bytes` take at least bytes / rate seconds.
void pace(std::size_t bytes, uint64_t bytes_per_second, Clock::time_point started) {
    const auto wanted = std::chrono::microseconds(bytes * 1000000ULL / bytes_per_second);
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - started);
    if (wanted > elapsed) {
        std::this_thread::sleep_for(wanted - elapsed);
    }
}

class ThrottledReader final : public remote::RemoteReader {
public:
    ThrottledReader(std::unique_ptr<remote::RemoteReader> inner, uint64_t rate) : inner_(std::move(inner)), rate_(rate) {}
    int64_t read(uint8_t* buffer, std::size_t size, uint64_t offset, std::string& error) override {
        const auto started = Clock::now();
        const int64_t n = inner_->read(buffer, std::min<std::size_t>(size, preferred_chunk()), offset, error);
        if (n > 0) pace(static_cast<std::size_t>(n), rate_, started);
        return n;
    }
    // Small chunks so progress moves smoothly at low rates.
    std::size_t preferred_chunk() const override { return 64 * 1024; }

private:
    std::unique_ptr<remote::RemoteReader> inner_;
    uint64_t rate_;
};

class ThrottledWriter final : public remote::RemoteWriter {
public:
    ThrottledWriter(std::unique_ptr<remote::RemoteWriter> inner, uint64_t rate) : inner_(std::move(inner)), rate_(rate) {}
    bool write(const uint8_t* data, std::size_t size, uint64_t offset, std::string& error) override {
        const auto started = Clock::now();
        const bool ok = inner_->write(data, size, offset, error);
        if (ok) pace(size, rate_, started);
        return ok;
    }
    bool finish(std::string& error) override { return inner_->finish(error); }
    std::size_t preferred_chunk() const override { return 64 * 1024; }

private:
    std::unique_ptr<remote::RemoteWriter> inner_;
    uint64_t rate_;
};

class ThrottledFs final : public remote::RemoteFs {
public:
    ThrottledFs(std::unique_ptr<remote::RemoteFs> inner, uint64_t rate) : inner_(std::move(inner)), rate_(rate) {}

    remote::Protocol protocol() const override { return inner_->protocol(); }
    bool list_shares(const remote::ConnectParams& p, std::vector<remote::ShareInfo>& s, std::string& e) override {
        return inner_->list_shares(p, s, e);
    }
    bool connect(const remote::ConnectParams& p, std::string& e) override { return inner_->connect(p, e); }
    remote::HostKeyProblem host_key_problem() const override { return inner_->host_key_problem(); }
    void disconnect() override { inner_->disconnect(); }
    bool connected() const override { return inner_->connected(); }
    bool connected_to(const remote::ConnectParams& p) const override { return inner_->connected_to(p); }
    bool list_dir(const std::string& p, std::vector<remote::Entry>& en, std::string& e) override {
        return inner_->list_dir(p, en, e);
    }
    std::unique_ptr<remote::RemoteReader> open_read(const std::string& p, std::string& e) override {
        auto reader = inner_->open_read(p, e);
        return reader ? std::make_unique<ThrottledReader>(std::move(reader), rate_) : nullptr;
    }
    std::unique_ptr<remote::RemoteWriter> open_write(const std::string& p, std::string& e) override {
        auto writer = inner_->open_write(p, e);
        return writer ? std::make_unique<ThrottledWriter>(std::move(writer), rate_) : nullptr;
    }
    std::unique_ptr<remote::RemoteWriter> open_write_sized(const std::string& p, uint64_t size,
                                                           std::string& e) override {
        auto writer = inner_->open_write_sized(p, size, e);
        return writer ? std::make_unique<ThrottledWriter>(std::move(writer), rate_) : nullptr;
    }
    bool stat(const std::string& p, remote::Entry& en, bool& x, std::string& e) override {
        return inner_->stat(p, en, x, e);
    }
    bool make_dir(const std::string& p, std::string& e) override { return inner_->make_dir(p, e); }
    bool rename(const std::string& f, const std::string& t, std::string& e) override { return inner_->rename(f, t, e); }
    bool remove_file(const std::string& p, std::string& e) override { return inner_->remove_file(p, e); }
    bool remove_dir(const std::string& p, std::string& e) override { return inner_->remove_dir(p, e); }
    uint64_t free_space(const std::string& p) override { return inner_->free_space(p); }

private:
    std::unique_ptr<remote::RemoteFs> inner_;
    uint64_t rate_;
};

} // namespace

std::unique_ptr<remote::RemoteFs> maybe_throttle(std::unique_ptr<remote::RemoteFs> fs) {
    const char* value = std::getenv("NETSHARES_TEST_THROTTLE_KBPS");
    const long kbps = value ? std::atol(value) : 0;
    if (kbps <= 0) {
        return fs;
    }
    LOG_INFO("test throttle: {} KB/s", kbps);
    return std::make_unique<ThrottledFs>(std::move(fs), static_cast<uint64_t>(kbps) * 1024);
}

} // namespace app

#endif
