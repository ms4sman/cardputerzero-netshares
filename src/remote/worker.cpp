/*
 * SPDX-License-Identifier: MIT
 */

#include "worker.h"

#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <utility>

namespace remote {

struct Worker::State {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<Job> jobs;
    std::deque<Completion> completions;
    bool stop = false;
    bool running = false;
    std::unique_ptr<RemoteFs> fs;
};

Worker::Worker(std::unique_ptr<RemoteFs> fs) : state_(std::make_shared<State>()) {
    state_->fs = std::move(fs);
    thread_ = std::thread(run, state_);
}

Worker::~Worker() {
    bool running = false;
    {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->stop = true;
        state_->jobs.clear();
        state_->completions.clear();
        running = state_->running;
    }
    state_->wake.notify_all();
    if (running) {
        // The thread owns a reference to the state, so it can finish safely.
        thread_.detach();
    } else {
        thread_.join();
    }
}

void Worker::post(Job job) {
    {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->jobs.push_back(std::move(job));
    }
    state_->wake.notify_one();
}

std::size_t Worker::pump() {
    std::deque<Completion> ready;
    {
        std::lock_guard<std::mutex> lock(state_->mutex);
        ready.swap(state_->completions);
    }
    for (auto& completion : ready) {
        completion();
    }
    return ready.size();
}

void Worker::run(std::shared_ptr<State> state) {
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(state->mutex);
            state->wake.wait(lock, [&] { return state->stop || !state->jobs.empty(); });
            if (state->stop) {
                return;
            }
            job = std::move(state->jobs.front());
            state->jobs.pop_front();
            state->running = true;
        }

        Completion completion;
        try {
            completion = job(*state->fs);
        } catch (const std::exception&) {
            completion = nullptr;  // a failing job must not take the thread down
        }

        std::lock_guard<std::mutex> lock(state->mutex);
        state->running = false;
        if (!state->stop && completion) {
            state->completions.push_back(std::move(completion));
        }
    }
}

} // namespace remote
