// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

// Things that take long to clean, and that a thread in a hurry wants to use again. It gives the used one away and gets a clean one at once;
// the cleaning is done by a thread of its own. With one more of them than there are in use nobody ever waits: if none is clean yet, the
// caller cleans the one it has brought, as it would have done anyway.
template <typename T>
class Recycler {
public:
    using Clean = std::function<void(T &)>;

    ~Recycler() {
        stop();
    }

    // on_start: runs in the new thread first (its name, its priority)
    void start(Clean clean_one, std::vector<T> spares, std::function<void()> on_start = {}) {
        stop();
        clean = std::move(clean_one);
        ready.assign(std::make_move_iterator(spares.begin()), std::make_move_iterator(spares.end()));
        stopping = false;
        worker = std::thread([this, on_start = std::move(on_start)] {
            if (on_start)
                on_start();
            run();
        });
    }

    bool running() const {
        return worker.joinable();
    }

    T exchange(T used) {
        std::unique_lock<std::mutex> lock(mutex);
        if (!worker.joinable() || ready.empty()) {
            lock.unlock();
            clean(used);
            return used;
        }
        T result = std::move(ready.front());
        ready.pop_front();
        waiting.push_back(std::move(used));
        lock.unlock();
        work.notify_one();
        return result;
    }

    // Everything that was given away and not taken back, clean or not
    std::vector<T> stop() {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
        }
        work.notify_one();
        if (worker.joinable())
            worker.join();
        std::vector<T> all(std::make_move_iterator(ready.begin()), std::make_move_iterator(ready.end()));
        all.insert(all.end(), std::make_move_iterator(waiting.begin()), std::make_move_iterator(waiting.end()));
        ready.clear();
        waiting.clear();
        return all;
    }

private:
    void run() {
        std::unique_lock<std::mutex> lock(mutex);
        while (true) {
            work.wait(lock, [&] { return stopping || !waiting.empty(); });
            if (stopping)
                return;
            T one = std::move(waiting.front());
            waiting.pop_front();
            lock.unlock();
            clean(one);
            lock.lock();
            ready.push_back(std::move(one));
        }
    }

    Clean clean;
    std::mutex mutex;
    std::condition_variable work;
    std::deque<T> ready;
    std::deque<T> waiting;
    bool stopping = false;
    std::thread worker;
};
