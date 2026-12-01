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
#include <cstdint>
#include <thread>

// Monotonic host time and sleeping, independent of any platform library.
namespace host_clock {

constexpr uint64_t ns_per_us = 1000ULL;
constexpr uint64_t ns_per_second = 1000000000ULL;

inline uint64_t ticks_ns() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

inline uint64_t ticks_ms() {
    return ticks_ns() / 1000000ULL;
}

inline void delay_ns(uint64_t ns) {
    std::this_thread::sleep_for(std::chrono::nanoseconds(ns));
}

inline void delay_ms(uint32_t ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

} // namespace host_clock
