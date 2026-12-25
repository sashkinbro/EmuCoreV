// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

#pragma once

// How early the end of a large copy is read.
//
// Measured on a console (twin34): a copy that does not fit into its caches runs at 280..430 MB/s, so half a megabyte takes
// more than a millisecond; a phone is through in a few hundredths of one. Games copy data another thread is still busy with
// and are saved by that time only. Injustice waits for the packed block in which a piece starts and copies 622 KB, the last
// 98 KB of which belong to the next block: that one is being unpacked meanwhile. With the end of it read too early the
// table of the fight script stays empty and the game calls a function through it.
//
// Small copies are never touched. The time a thread is held back in one burst of copies is bounded, a game that copies much
// in every frame is not slowed down. Header-only, no clock inside: the host tests exercise the production code.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace copy_pace {

using Clock = std::chrono::steady_clock;
using std::chrono::microseconds;

constexpr uint32_t large = 256 * 1024;
constexpr uint32_t slice = 32 * 1024;
constexpr int64_t bytes_per_us = 400;
// a wait shorter than this is left out, the next slice makes up for it
constexpr microseconds min_sleep{ 100 };
// held back in one burst at most
constexpr microseconds burst_budget{ 100000 };
// a thread without a large copy for this long starts a new burst
constexpr Clock::duration burst_gap = std::chrono::milliseconds(500);

// One per guest thread.
class CopyPace {
public:
    void begin(Clock::time_point now) {
        if (now - last_ > burst_gap)
            spent_ = {};
        begin_ = now;
        last_ = now;
    }

    // How long to wait before the byte at `offset` is read
    microseconds before(size_t offset, Clock::time_point now) {
        last_ = now;
        const auto due = begin_ + microseconds(static_cast<int64_t>(offset) / bytes_per_us);
        if (due <= now)
            return {};
        const auto wait = std::min(std::chrono::duration_cast<microseconds>(due - now), burst_budget - spent_);
        if (wait < min_sleep)
            return {};
        spent_ += wait;
        return wait;
    }

private:
    Clock::time_point begin_{};
    Clock::time_point last_{};
    microseconds spent_{};
};

} // namespace copy_pace
