/*
 * SPDX-License-Identifier: MIT
 *
 * Runs RemoteFs calls on a background thread so the UI never blocks on the
 * network.
 *
 *   worker.post([](remote::RemoteFs& fs) {
 *       ... blocking calls, on the worker thread ...
 *       return [result]() { ... update the UI, on the UI thread ... };
 *   });
 *
 * Jobs run one at a time, in order. The UI thread calls pump() regularly
 * (an LVGL timer) to run the completions of finished jobs. Completions must
 * not touch objects that may have gone away meanwhile: capture a weak
 * reference (see screen::BaseScreen::alive_token()).
 */

#pragma once

#include "remote_fs.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <thread>

namespace remote {

class Worker {
public:
    using Completion = std::function<void()>;
    using Job = std::function<Completion(RemoteFs& fs)>;

    explicit Worker(std::unique_ptr<RemoteFs> fs);
    // Drops queued jobs. If a job is still running (a server not answering),
    // the thread is left to finish in the background rather than blocking.
    ~Worker();

    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    void post(Job job);
    // UI thread: runs completions of finished jobs. Returns how many ran.
    std::size_t pump();

private:
    struct State;
    static void run(std::shared_ptr<State> state);

    std::shared_ptr<State> state_;
    std::thread thread_;
};

} // namespace remote
