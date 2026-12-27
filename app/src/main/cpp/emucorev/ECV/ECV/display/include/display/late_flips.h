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
#include <bit>
#include <cstdint>

/**
 * Does the game miss the pace it asks for? Several late flips among the last ones switch it on, and it stays on for a while after the
 * last bad stretch, so that what is done about it is not taken back at once and the lateness does not return every second.
 */
class LateFlips {
public:
    static constexpr int kLateOfLast32 = 4;
    static constexpr int kHoldFlips = 240;
    static constexpr uint64_t kPause = 30; // vblanks: loading, not a late picture

    /** The thread that sets the frame buffer: now, and how many vblanks a picture of this game should last. */
    void flipped(const uint64_t vblank, const int asked_vblanks) {
        const uint64_t lasted = vblank - last_vblank_;
        last_vblank_ = vblank;
        if (lasted > kPause)
            return;
        history_ = (history_ << 1) | (lasted > static_cast<uint64_t>(asked_vblanks) ? 1u : 0u);
        if (std::popcount(history_) >= kLateOfLast32)
            hold_ = kHoldFlips;
        else if (hold_ > 0)
            --hold_;
        late_.store(hold_ > 0, std::memory_order_relaxed);
    }

    /** Any thread. */
    bool late() const { return late_.load(std::memory_order_relaxed); }

private:
    uint64_t last_vblank_ = 0;
    uint32_t history_ = 0;
    int hold_ = 0;
    std::atomic<bool> late_{ false };
};
