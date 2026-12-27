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
#include <array>
#include <cstddef>
#include <cstdint>

namespace renderer {

// Decides when a loaded state's first frames no longer wait for anything: the guest runs with its clocks held back and each presented
// frame is looked at. What the frames still have to prepare is counted per kind (util/prepared_work.h): pipelines compiled, textures
// uploaded, images (textures, surfaces) created, guest code translated. A running game keeps creating a few textures and images and
// translating a little code every frame, so "nothing at all" is never reached: a frame is quiet when no pipeline was compiled, nothing is
// being prepared right now, the GPU keeps up with the submits (the work of the previous frame is finished) and every other kind is down
// to the level the last frames settled at (and far below the burst of the first frames). The game is shown after consecutive quiet
// frames that include fresh guest frames. There is no time limit: readiness is "no pending work". A game that stood still when it was saved
// (a menu, a system dialog, a pause) may deliver no frame at all until somebody presses a button: the same picture shown often enough with
// nothing left to prepare is ready too.
class FirstFrameSettle {
public:
    static constexpr uint32_t quiet_frames_needed = 3;
    static constexpr uint64_t fresh_frames_needed = 2;
    static constexpr uint32_t still_frames_needed = 40; // about a second of the same picture (RepeatPace)
    static constexpr size_t kinds = 3;       // textures, images, guest code (pipelines are judged on their own)
    static constexpr size_t window = 6;      // frames the "settled level" is taken over
    static constexpr uint64_t burst_divisor = 20; // quiet is at most 1/20 of the largest burst seen
    static constexpr uint64_t small_work = 16;    // a handful of objects per frame is never a burst (provisional)

    struct Sample {
        uint64_t pipelines = 0;     // cumulative, per kind
        std::array<uint64_t, kinds> counts{}; // cumulative: textures, images, guest code
        uint32_t busy = 0;          // preparation steps in progress right now
        bool gpu_keeping_up = false; // the submits of the previous frame have finished
        uint64_t fresh_frames = 0;  // frames the guest delivered so far
    };

    void reset() { *this = FirstFrameSettle{}; }

    // Called for every presented frame; true when the game may be shown.
    bool frame(const Sample &s) {
        if (!started_) {
            started_ = true;
            last_ = s;
            streak_fresh_start_ = s.fresh_frames;
            return false;
        }
        const uint64_t pipelines = s.pipelines - last_.pipelines;
        std::array<uint64_t, kinds> delta{};
        for (size_t i = 0; i < kinds; ++i) {
            delta[i] = s.counts[i] - last_.counts[i];
            recent_[i][recent_pos_ % window] = delta[i];
            peak_[i] = std::max(peak_[i], delta[i]);
        }
        ++recent_pos_;
        last_ = s;

        const size_t seen = std::min<size_t>(recent_pos_, window);
        bool quiet = pipelines == 0 && s.busy == 0 && s.gpu_keeping_up;
        for (size_t i = 0; i < kinds && quiet; ++i) {
            uint64_t floor = ~0ull;
            for (size_t j = 0; j < seen; ++j)
                floor = std::min(floor, recent_[i][j]);
            const uint64_t allowed = std::max({ peak_[i] / burst_divisor, std::min(floor + floor / 2 + 1, peak_[i] / 4), small_work });
            quiet = delta[i] <= allowed;
        }
        if (!quiet) {
            quiet_streak_ = 0;
            streak_fresh_start_ = s.fresh_frames;
            return false;
        }
        ++quiet_streak_;
        return (quiet_streak_ >= quiet_frames_needed && s.fresh_frames - streak_fresh_start_ >= fresh_frames_needed) || quiet_streak_ >= still_frames_needed;
    }

    uint32_t quiet_streak() const { return quiet_streak_; }

private:
    bool started_ = false;
    Sample last_{};
    std::array<std::array<uint64_t, window>, kinds> recent_{};
    std::array<uint64_t, kinds> peak_{};
    size_t recent_pos_ = 0;
    uint32_t quiet_streak_ = 0;
    uint64_t streak_fresh_start_ = 0;
};

} // namespace renderer
