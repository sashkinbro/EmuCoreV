// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#ifndef queue_h
#define queue_h

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <queue>
#include <vector>

template <typename T>
class Queue {
public:
    // default value: unlimited
    unsigned int maxPendingCount_ = -1;

    // us: how long to wait for an item, in microseconds; 0 waits until there is one
    std::unique_ptr<T> top(const int us = 0) {
        T item{ T() };
        {
            std::unique_lock<std::mutex> mlock(mutex_);
            if (us == 0) {
                while (!aborted && queue_.empty()) {
                    condempty_.wait(mlock);
                }
            } else {
                if (queue_.empty()) {
                    condempty_.wait_for(mlock, std::chrono::microseconds(us));
                }
            }
            if (aborted || queue_.empty()) {
                return {};
            }

            item = queue_.front();
        }
        return std::make_unique<T>(item);
    }

    std::unique_ptr<T> pop(const int us = 0) {
        T item{ T() };
        {
            std::unique_lock<std::mutex> mlock(mutex_);
            if (us == 0) {
                while (!aborted && queue_.empty()) {
                    condempty_.wait(mlock);
                }
            } else {
                if (queue_.empty()) {
                    condempty_.wait_for(mlock, std::chrono::microseconds(us));
                }
            }
            if (aborted || queue_.empty()) {
                return {};
            }

            item = queue_.front();
            queue_.pop();
        }
        cond_.notify_all();
        notify_changes();
        return std::make_unique<T>(item);
    }

    void push(const T &item) {
        {
            std::unique_lock<std::mutex> mlock(mutex_);
            while (!aborted && queue_.size() == maxPendingCount_) {
                cond_.wait(mlock);
            }
            if (aborted) {
                return;
            }
            queue_.push(item);
            pushed_.fetch_add(1, std::memory_order_release);
        }
        condempty_.notify_one();
    }

    // Guest waits use their kernel wait boundary instead of borrowing this
    // queue's host condition variable across a save-state capture.
    bool try_push(const T &item) {
        {
            const std::lock_guard lock(mutex_);
            if (aborted || queue_.size() >= maxPendingCount_)
                return false;
            queue_.push(item);
            pushed_.fetch_add(1, std::memory_order_release);
        }
        condempty_.notify_one();
        return true;
    }

    uint64_t subscribe_changes(std::function<void()> notify) {
        const std::lock_guard lock(mutex_);
        const uint64_t token = ++change_token_;
        change_wakers_.emplace(token, std::move(notify));
        return token;
    }

    void unsubscribe_changes(uint64_t token) {
        const std::lock_guard lock(mutex_);
        change_wakers_.erase(token);
    }

    size_t size() {
        const std::lock_guard<std::mutex> lock(mutex_);
        return queue_.size();
    }

    // How many items were ever put in
    uint64_t pushed() const {
        return pushed_.load(std::memory_order_acquire);
    }

    // Copy the pending items in order (used by save states).
    std::vector<T> snapshot_items() {
        std::unique_lock<std::mutex> mlock(mutex_);
        std::vector<T> items;
        std::queue<T> copy = queue_;
        items.reserve(copy.size());
        while (!copy.empty()) {
            items.push_back(copy.front());
            copy.pop();
        }
        return items;
    }

    void wake() {
        condempty_.notify_all();
    }

    void abort() {
        {
            // Serialize the predicate update with wait enrollment. An atomic
            // flag alone allows notification to precede condvar enrollment.
            const std::lock_guard lock(mutex_);
            aborted = true;
        }
        condempty_.notify_all();
        cond_.notify_all();
        notify_changes();
    }

    bool is_aborted() const {
        return aborted.load(std::memory_order_relaxed);
    }

    void reset() {
        std::queue<T> empty;
        std::swap(queue_, empty);
        aborted = false;
    }

    void wait_empty() {
        std::unique_lock<std::mutex> mlock(mutex_);
        cond_.wait(mlock, [&]() { return aborted || queue_.empty(); });
    }

    Queue() = default;
    Queue(const Queue &) = delete; // disable copying
    Queue &operator=(const Queue &) = delete; // disable assignment

    std::mutex &get_mutex() {
        return mutex_;
    }

    // tells the subscribers to look again (also for a condition of theirs outside the queue)
    void notify_changes() {
        std::vector<std::function<void()>> callbacks;
        {
            const std::lock_guard lock(mutex_);
            for (const auto &[_, callback] : change_wakers_)
                callbacks.push_back(callback);
        }
        // Never acquire a guest thread mutex while the queue mutex is held.
        for (const auto &callback : callbacks)
            callback();
    }

private:
    std::map<uint64_t, std::function<void()>> change_wakers_;
    uint64_t change_token_ = 0;
    std::condition_variable cond_;
    std::condition_variable condempty_;
    std::queue<T> queue_;
    std::mutex mutex_;
    std::atomic<uint64_t> pushed_{ 0 };
    std::atomic<bool> aborted{ false };
};

#endif /* queue_h */
