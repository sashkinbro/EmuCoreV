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
#include <chrono>

namespace renderer {

// When the picture of the game is shown once more because something on top of it changed (system dialog, overlay, pause).
// Every flip of the game is shown and carries the overlays with it, so a repeat is only needed when the game itself shows
// nothing: repeats in between fill the queue of the screen, the renderer waits for a free image there and the game, which
// has to wait for its flip before it can draw the next frame, misses vblanks.
// A repeat also takes time of the render thread and of the GPU away from the frame the game is drawing at that moment: on a weak GPU one took 34 ms,
// the next was due at once and the game got through one frame a second. So a game that does flip is given its usual time first,
// and between two repeats there is always more time for the game than the last one took.
class RepeatPace {
public:
    using Clock = std::chrono::steady_clock;
    // longer than a vblank at 60 Hz with some lateness, shorter than two
    static constexpr std::chrono::milliseconds quiet{ 25 };

    // any thread
    void request() { requested_.store(true, std::memory_order_release); }

    // render thread
    bool due(Clock::time_point now) const {
        return requested_.load(std::memory_order_acquire) && now - last_ >= wait(now);
    }
    // render thread, before the picture is put together: a request that comes later asks for another one
    void showing(Clock::time_point now, bool flip_of_the_game) {
        requested_.store(false, std::memory_order_release);
        last_ = now;
        repeat_ = !flip_of_the_game;
        cost_ = {};
        if (flip_of_the_game) {
            flip_gap_ = std::min<Clock::duration>(now - last_flip_, stands_still);
            last_flip_ = now;
        }
    }
    // render thread, after the picture was handed to the screen
    void shown(Clock::time_point now) {
        if (!repeat_)
            return;
        cost_ = std::min<Clock::duration>(now - last_, stands_still);
        last_ = now;
    }

private:
    // a game without a flip for this long shows nothing by itself
    static constexpr std::chrono::milliseconds stands_still{ 100 };

    Clock::duration wait(Clock::time_point now) const {
        Clock::duration time = std::max<Clock::duration>(quiet, cost_ * 2);
        if (now - last_flip_ < stands_still * 2)
            time = std::max(time, flip_gap_ + flip_gap_ / 2);
        return time;
    }

    std::atomic<bool> requested_{ false };
    Clock::time_point last_{};
    Clock::time_point last_flip_{};
    Clock::duration flip_gap_{};
    Clock::duration cost_{};
    bool repeat_ = false;
};

} // namespace renderer
