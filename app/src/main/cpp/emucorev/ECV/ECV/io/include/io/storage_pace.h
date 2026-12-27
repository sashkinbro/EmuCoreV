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

// How long a guest file read takes at the least.
//
// A phone serves guest reads from its page cache at gigabytes per second; the console's storage needs a noticeable
// time for a megabyte. Games contain start-up races that the console always wins: Plants vs. Zombies clears its
// "data loaded" flag after its sound start-up and lets the loading thread set it, so a loading thread that finishes
// 3 MB in 2 ms sets the flag before it is cleared and the game waits for it for ever.
//
// The pace is bounded: one burst of reading is held back by at most `burst_budget`, so a long load is not slowed down
// to the console's speed. Header-only, no clock inside: the host tests exercise the production code.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string_view>

namespace storage_pace {

using Clock = std::chrono::steady_clock;
using std::chrono::microseconds;

// measured on a console (ux0:): 32 KB pieces 13.0 MB/s, 64 KB 15.0, 1 MB 16.4; a piece costs about 0.4 ms by itself
constexpr int64_t bytes_per_us = 13;
// one burst of reading is held back by at most this much in total
constexpr microseconds burst_budget{ 250000 };
// a thread that has not read for this long starts a new burst
constexpr Clock::duration burst_gap = std::chrono::milliseconds(500);
// shorter debts are collected over consecutive reads; a small read once per frame never sleeps
constexpr microseconds min_sleep{ 500 };

struct Pace {
    int64_t bytes_per_us;
    microseconds burst_budget;
};

// Loading on the console is reading, decrypting and unpacking on a slow CPU. FIFA 13 depends on it: its licence screen is an animation of
// 315 pictures (5.25 s) which stops at the end and waits for the "loaded" message to go on to the film. The message is sent once, after
// 4 s at the earliest and when 26 MB are loaded; a phone has them in 2.4 s, the message comes while the animation still runs, is lost, and
// the game stands at the logos for ever. The time the console needs is therefore known only from the game: more than 5.25 s for 26 MB.
constexpr std::string_view starts_at_console_speed[] = {
    "PCSB00170", // FIFA 13 (Europe)
    "PCSE00093", // FIFA 13 (USA)
};
constexpr Pace console_start{ 4, std::chrono::seconds(30) };
constexpr uint64_t start_vblanks = 30 * 60;

// `vblanks` since the game was started
constexpr Pace pace_of(const std::string_view title_id, const uint64_t vblanks) {
    if (vblanks < start_vblanks) {
        for (const std::string_view title : starts_at_console_speed) {
            if (title == title_id)
                return console_start;
        }
    }
    return { bytes_per_us, burst_budget };
}

// One per guest thread.
class ReadPace {
public:
    // A read of `bytes` ran from `begin` to `end`; returns how long the thread still has to stay blocked.
    microseconds after_read(Clock::time_point begin, Clock::time_point end, int64_t bytes, int64_t rate = bytes_per_us, microseconds budget = burst_budget) {
        if (begin - last_end > burst_gap) {
            debt = {};
            spent = {};
        }
        // whatever the game did since its last read, the storage could have worked ahead meanwhile
        debt = std::max(microseconds{}, debt - std::chrono::duration_cast<microseconds>(begin - last_end));
        last_end = end;
        if (bytes <= 0)
            return {};
        const auto took = std::chrono::duration_cast<microseconds>(end - begin);
        debt = std::max(microseconds{}, debt + microseconds(bytes / rate) - took);
        const microseconds hold = std::min(debt, budget - spent);
        if (hold < min_sleep)
            return {};
        debt = {};
        spent += hold;
        last_end = end + hold;
        return hold;
    }

private:
    Clock::time_point last_end{};
    microseconds debt{};
    microseconds spent{};
};

} // namespace storage_pace
