// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// One thread that runs the jobs given to it in order. For slow host calls whose result the guest does not wait for
// on the console either. The thread starts with the first job; the destructor runs what is left and joins.

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

class SerialWorker {
public:
    SerialWorker() = default;
    SerialWorker(const SerialWorker &) = delete;
    SerialWorker &operator=(const SerialWorker &) = delete;
    ~SerialWorker() { finish(); }

    // After finish() the job runs on the calling thread.
    void post(std::function<void()> job) {
        {
            const std::lock_guard lock(mutex);
            if (!finished) {
                jobs.push_back(std::move(job));
                if (!thread.joinable())
                    thread = std::thread([this] { run(); });
                changed.notify_one();
                return;
            }
        }
        job();
    }

    // Runs everything posted so far, then ends the thread. Not to be called from a job.
    void finish() {
        {
            const std::lock_guard lock(mutex);
            finished = true;
            changed.notify_one();
        }
        if (thread.joinable())
            thread.join();
    }

private:
    void run() {
        std::unique_lock lock(mutex);
        while (true) {
            changed.wait(lock, [this] { return finished || !jobs.empty(); });
            if (jobs.empty())
                return;
            {
                const std::function<void()> job = std::move(jobs.front());
                jobs.pop_front();
                lock.unlock();
                job();
            } // whatever the job held is released without the lock
            lock.lock();
        }
    }

    std::mutex mutex;
    std::condition_variable changed;
    std::deque<std::function<void()>> jobs;
    std::thread thread;
    bool finished = false;
};
