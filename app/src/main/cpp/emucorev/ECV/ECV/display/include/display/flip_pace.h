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

#include <algorithm>
#include <atomic>
#include <limits>

// How many vblanks per frame the game itself asks for: a 30 fps title waits two vblanks around every flip
// (sceDisplayWait...Multi, vcount 2). Measured frame times can not tell that apart from a 60 fps title that
// misses every second vblank, so only what the game asked counts, and only after it asked the same for a while.
class FlipPace {
public:
    static constexpr int kMaxVblanks = 4; // a longer wait is a pause, not a frame rate
    static constexpr int kSettleFlips = 30;

    // any guest thread
    void waits(int vcount) {
        if (vcount < 1 || vcount > kMaxVblanks)
            return;
        int asked = asked_.load(std::memory_order_relaxed);
        while (asked < vcount && !asked_.compare_exchange_weak(asked, vcount, std::memory_order_relaxed)) {
        }
    }

    // the thread that sets the frame buffer
    void flipped() {
        const int asked = std::max(1, asked_.exchange(0, std::memory_order_relaxed));
        if (asked < vblanks_.load(std::memory_order_relaxed))
            vblanks_.store(asked, std::memory_order_relaxed); // faster takes effect at once
        const int lowest = std::min(asked, lowest_.load(std::memory_order_relaxed));
        const int flips = flips_.load(std::memory_order_relaxed) + 1;
        if (flips < kSettleFlips) {
            lowest_.store(lowest, std::memory_order_relaxed);
            flips_.store(flips, std::memory_order_relaxed);
            return;
        }
        vblanks_.store(lowest, std::memory_order_relaxed);
        lowest_.store(std::numeric_limits<int>::max(), std::memory_order_relaxed);
        flips_.store(0, std::memory_order_relaxed);
    }

    int vblanks() const {
        return vblanks_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<int> asked_{ 0 };
    std::atomic<int> vblanks_{ 1 };
    std::atomic<int> lowest_{ std::numeric_limits<int>::max() };
    std::atomic<int> flips_{ 0 };
};
