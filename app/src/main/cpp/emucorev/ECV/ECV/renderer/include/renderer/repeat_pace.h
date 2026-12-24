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

namespace renderer {

// When the picture of the game is shown once more because something on top of it changed (system dialog, overlay, pause).
// Every flip of the game is shown and carries the overlays with it, so a repeat is only needed when the game itself shows
// nothing: repeats in between fill the queue of the screen, the renderer waits for a free image there and the game, which
// has to wait for its flip before it can draw the next frame, misses vblanks.
class RepeatPace {
public:
    using Clock = std::chrono::steady_clock;
    // longer than a vblank at 60 Hz with some lateness, shorter than two
    static constexpr std::chrono::milliseconds quiet{ 25 };

    // any thread
    void request() { requested_.store(true, std::memory_order_release); }

    // render thread
    bool due(Clock::time_point now) const {
        return requested_.load(std::memory_order_acquire) && now - last_ >= quiet;
    }
    // render thread, before the picture is put together: a request that comes later asks for another one
    void showing(Clock::time_point now) {
        requested_.store(false, std::memory_order_release);
        last_ = now;
    }

private:
    std::atomic<bool> requested_{ false };
    Clock::time_point last_{};
};

} // namespace renderer
