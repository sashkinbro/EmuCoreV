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

// Priority inheritance for waits on a condition variable, which the kernel cannot see (no emulator dependencies, unit tested
// on the host). A thread that is about to wait for a background worker lends it its own nice value; the worker drops back
// itself when it is done. If that worker waits for a third one, the loan goes on to that one, also when it comes after the
// worker blocked. Loans only ever raise a priority.

#include <cstdint>
#include <functional>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace renderer {

class PriorityLender {
public:
    using GetNice = std::function<bool(uint64_t thread, int &nice)>;
    using SetNice = std::function<void(uint64_t thread, int nice)>;

    PriorityLender(GetNice get, SetNice set)
        : get(std::move(get))
        , set(std::move(set)) {
    }

    // The caller makes sure that `worker` cannot finish what `waiter` needs during the call (it holds the lock the worker
    // finishes under), so the worker's own restore() always comes later. Thread 0 is nobody.
    void lend(uint64_t waiter, uint64_t worker) {
        const std::lock_guard<std::mutex> lock(mutex);
        lend_locked(waiter, worker);
    }

    // lend(), and what others lend to `waiter` until unblock() reaches `worker` too
    void block(uint64_t waiter, uint64_t worker) {
        const std::lock_guard<std::mutex> lock(mutex);
        if (worker)
            waits_for[waiter] = worker;
        else
            waits_for.erase(waiter);
        lend_locked(waiter, worker);
    }

    void unblock(uint64_t waiter) {
        const std::lock_guard<std::mutex> lock(mutex);
        waits_for.erase(waiter);
    }

    // the worker itself: back to its own priority
    void restore(uint64_t worker, int nice) {
        const std::lock_guard<std::mutex> lock(mutex);
        set(worker, nice);
    }

private:
    static constexpr int max_chain = 8;

    void lend_locked(uint64_t waiter, uint64_t worker) {
        int own;
        if (!worker || !get(waiter, own))
            return;
        for (int i = 0; i < max_chain && worker; i++) {
            int current;
            if (get(worker, current) && current > own)
                set(worker, own);
            const auto next = waits_for.find(worker);
            worker = next == waits_for.end() ? 0 : next->second;
        }
    }

    const GetNice get;
    const SetNice set;
    std::mutex mutex;
    std::unordered_map<uint64_t, uint64_t> waits_for;
};

} // namespace renderer
