// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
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

#pragma once

// A condition of a mutex for waits that happen thousands of times a second (games sleep in steps of 200 us). The kernel gets the
// deadline as it is and says itself when it has passed, so a wait reads no clock; std::condition_variable reads it four times.
// Whoever changes what the predicate looks at does it with the mutex held; notify_all() may come with or without the mutex.

#include <chrono>
#include <mutex>

#ifdef __linux__
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <ctime>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>
#else
#include <condition_variable>
#endif

class HostCondition {
public:
    using Deadline = std::chrono::steady_clock::time_point;

#ifdef __linux__
    void notify_all() {
        changes.fetch_add(1, std::memory_order_release);
        // a waiter counted itself in with the mutex held, before the change this call is about
        if (waiters.load(std::memory_order_seq_cst) != 0)
            syscall(SYS_futex, word(), FUTEX_WAKE_PRIVATE, INT_MAX, nullptr, nullptr, 0);
    }

    template <typename Ready>
    void wait(std::unique_lock<std::mutex> &lock, Ready ready) {
        while (!ready())
            sleep(lock, nullptr);
    }

    // What ready() says at the end: false, the deadline has passed first.
    template <typename Ready>
    bool wait_until(std::unique_lock<std::mutex> &lock, const Deadline deadline, Ready ready) {
        // steady_clock is CLOCK_MONOTONIC, the clock of FUTEX_WAIT_BITSET
        const auto since_start = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline.time_since_epoch()).count();
        if (since_start <= 0)
            return ready();
        const timespec until{ static_cast<time_t>(since_start / 1000000000), static_cast<long>(since_start % 1000000000) };
        while (!ready()) {
            if (!sleep(lock, &until))
                return ready();
        }
        return true;
    }

private:
    uint32_t *word() { return reinterpret_cast<uint32_t *>(&changes); }

    // false: the time has come
    bool sleep(std::unique_lock<std::mutex> &lock, const timespec *until) {
        const uint32_t seen = changes.load(std::memory_order_relaxed);
        waiters.fetch_add(1, std::memory_order_seq_cst);
        lock.unlock();
        const bool passed = syscall(SYS_futex, word(), FUTEX_WAIT_BITSET_PRIVATE, seen, until, nullptr, FUTEX_BITSET_MATCH_ANY) != 0 && errno == ETIMEDOUT;
        waiters.fetch_sub(1, std::memory_order_relaxed);
        lock.lock();
        return !passed;
    }

    std::atomic<uint32_t> changes{ 0 };
    std::atomic<uint32_t> waiters{ 0 };
    static_assert(sizeof(std::atomic<uint32_t>) == sizeof(uint32_t));
#else
    void notify_all() { condition.notify_all(); }

    template <typename Ready>
    void wait(std::unique_lock<std::mutex> &lock, Ready ready) { condition.wait(lock, ready); }

    template <typename Ready>
    bool wait_until(std::unique_lock<std::mutex> &lock, const Deadline deadline, Ready ready) { return condition.wait_until(lock, deadline, ready); }

private:
    std::condition_variable condition;
#endif
};
