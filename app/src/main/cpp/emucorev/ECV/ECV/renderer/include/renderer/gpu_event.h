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

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace renderer {

// The GPU driver event that libgxm 3.74 sceGxmWaitEvent waits on (up to 100 ms, a timeout counts as success).
// Our renderer raises it where the hardware driver would: a scene or transfer finished (a sync object advanced) and
// a notification value was written. Every event is a generation; a waiter that has not seen the newest generation
// returns at once (the event is pending), otherwise it blocks until the next one, the timeout or an abort.
class GpuEventGate {
public:
    void signal() {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            ++generation_;
        }
        cv_.notify_all();
    }

    uint64_t generation() {
        const std::lock_guard<std::mutex> lock(mutex_);
        return generation_;
    }

    // True when the wait ended on a newer generation (stored in `seen`), false on timeout or `abort()`.
    // `before_block` runs (unlocked) only when the call is about to block.
    template <typename Abort, typename BeforeBlock>
    bool wait(uint64_t &seen, const std::chrono::microseconds timeout, Abort abort, BeforeBlock before_block) {
        std::unique_lock<std::mutex> lock(mutex_);
        if (generation_ != seen) {
            seen = generation_;
            return true;
        }
        lock.unlock();
        before_block();
        lock.lock();
        const bool signalled = cv_.wait_for(lock, timeout, [&] { return generation_ != seen || abort(); });
        if (signalled && generation_ != seen) {
            seen = generation_;
            return true;
        }
        return false;
    }

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    uint64_t generation_ = 0;
};

// One gate for the process: the signalling sides (sync objects, notifications) have no access to the guest's emulator state.
inline GpuEventGate &gpu_event_gate() {
    static GpuEventGate gate;
    return gate;
}

} // namespace renderer
