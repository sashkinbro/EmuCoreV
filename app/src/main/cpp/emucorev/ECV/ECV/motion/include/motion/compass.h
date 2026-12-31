// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstdint>

/**
 * The compass as a game sees it, measured on the console (program twin66). While it is off, the matrix of the directions is the unit matrix. A
 * second after it was switched on the field counts as very stable, and goes on doing so when it is switched off again.
 *
 * The host's own compass is not read. North is where the rear camera looked when the orientation was last reset, and nothing disturbs that
 * field: a game that was always told of an unstable one asked for a calibration before every fight.
 */
class Compass {
public:
    static constexpr uint64_t kSettleUs = 1000000;
    using Matrix = std::array<float, 16>;

    bool is_on() const { return on_; }
    void switch_on(const uint64_t now_us) {
        if (!on_)
            on_since_ = now_us;
        on_ = true;
    }
    void switch_off(const uint64_t now_us) {
        stable_ = is_stable(now_us);
        on_ = false;
    }
    bool is_stable(const uint64_t now_us) const { return stable_ || (on_ && now_us >= on_since_ + kSettleUs); }

    /** North, east and down as the device sees them, out of its rotation: rows of four, upright and x to the right in the unit matrix. */
    Matrix north_east_down(const Matrix &rotation) const {
        Matrix out{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        if (!on_)
            return out;
        for (int axis = 0; axis < 3; ++axis) {
            const float *const row = &rotation[axis * 4];
            out[axis] = -row[2];
            out[4 + axis] = row[0];
            out[8 + axis] = -row[1];
        }
        return out;
    }

    // quick saves
    uint8_t saved(const uint64_t now_us) const { return static_cast<uint8_t>(on_ | is_stable(now_us) << 1); }
    static constexpr bool can_restore(const uint8_t saved) { return saved < 4; }
    void restore(const uint8_t saved, const uint64_t now_us) {
        on_ = saved & 1;
        stable_ = saved & 2;
        on_since_ = now_us;
    }

private:
    bool on_ = false;
    bool stable_ = false;
    uint64_t on_since_ = 0;
};
