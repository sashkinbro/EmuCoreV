// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// The sample rate converter of the player voices, as the console's sound processor does it. Measured on a real PS Vita (firmware 3.65)
// through the output of a master buss: 48 cases, every one within 2.6 of 32768 of this model (the console rounds down inside).
//
//  * Every output frame is made of four input frames, the one before its place and three from there on, with weights that are polynomials
//    of the second degree in the fraction of the place: "Optimal 2x (4-point, 2nd-order)" of O. Niemitalo, whatever the two rates are.
//  * The step from one output to the next is playback_frequency * playback_scalar / 48000 rounded down to 1/32768, at most 4, and may be 0.
//  * The place is kept when the pitch changes and across buffers and loops; output starts at the first frame, without a delay.
//  * At a step of exactly 1 frames are passed on as they are. After the last frame come zeros, so the end of a sound is not cut off.

#include <cstdint>
#include <vector>

namespace ngs {

// Interleaved stereo frames of one voice between its decoder and its queue. Everything it holds is part of a save state.
struct RateConverter {
    static constexpr uint32_t fraction_bits = 15;
    static constexpr uint32_t step_one = 1u << fraction_bits;
    static constexpr uint32_t step_max = 4 * step_one;
    static constexpr uint32_t tail_frames = 3;

    bool running = false; // false: frames have gone past it so far
    uint32_t position = 0; // of the next output frame, from the second frame of `pending` on
    std::vector<float> pending = { 0.0f, 0.0f }; // the frame before `position`, then the frames that are still needed

    static uint32_t step_of(float frequency, float scalar, int32_t system_rate);

    void reset();
    bool converts(uint32_t step) const { return running || step != step_one; }
    // Frames were played without this converter; `last` is the newest one.
    void passed_by(const float *last);
    void feed(const float *frames, uint32_t count);
    // How many more input frames `count` output frames need.
    uint32_t input_for(uint32_t count, uint32_t step) const;
    // Appends up to `count` frames to `out`, returns how many.
    uint32_t take(uint32_t count, uint32_t step, std::vector<float> &out);
    // The last frames of a sound, once nothing follows.
    uint32_t finish(uint32_t count, uint32_t step, std::vector<float> &out);

    bool is_valid() const;
};

} // namespace ngs
