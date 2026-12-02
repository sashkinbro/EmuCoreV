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

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>

// The guest's wall clocks (system time, timers). Normally the host clock; while a loaded state prepares its first frames the clock is
// frozen and stepped by the game's own frame period, so the game never sees the time spent on preparation (no catch-up afterwards).
// The process clock has the same freeze in ProcessClockPause (kernel).
namespace guest_clock {

inline std::atomic<bool> frozen{ false };
inline std::atomic<uint64_t> frozen_value{ 0 }; // guest microseconds while frozen
inline std::atomic<uint64_t> skew{ 0 };         // host microseconds hidden from the guest while running
inline std::mutex change_mutex;

inline uint64_t host_us() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::high_resolution_clock::now().time_since_epoch()).count());
}

inline uint64_t now_us() {
    if (frozen.load(std::memory_order_acquire))
        return frozen_value.load(std::memory_order_relaxed);
    return host_us() - skew.load(std::memory_order_relaxed);
}

inline void freeze() {
    const std::lock_guard lock(change_mutex);
    if (frozen.load(std::memory_order_relaxed))
        return;
    frozen_value.store(host_us() - skew.load(std::memory_order_relaxed), std::memory_order_relaxed);
    frozen.store(true, std::memory_order_release);
}

inline void advance(uint64_t us) {
    const std::lock_guard lock(change_mutex);
    if (frozen.load(std::memory_order_relaxed))
        frozen_value.fetch_add(us, std::memory_order_relaxed);
}

inline void thaw() {
    const std::lock_guard lock(change_mutex);
    if (!frozen.load(std::memory_order_relaxed))
        return;
    skew.store(host_us() - frozen_value.load(std::memory_order_relaxed), std::memory_order_relaxed);
    frozen.store(false, std::memory_order_release);
}

} // namespace guest_clock
