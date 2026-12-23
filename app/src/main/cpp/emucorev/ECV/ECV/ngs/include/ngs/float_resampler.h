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

// Interleaved-stereo float sample-rate converter for the NGS voices.
//
// It reproduces, sample for sample, what the previous libswresample path produced for packed stereo float input and
// output with the default resampler options (32-tap Kaiser(9) polyphase filter, 0.97 cutoff, exact rational phase
// count up to 1024, linear interpolation between phases for ratios that are not exact): the same filter coefficients,
// the same start-up reflection, the same input buffering and output counts, and the same order of floating point
// operations (including the places where libswresample's build multiplies and adds unfused or fused). What it avoids
// is the cost around that: the filter bank is built once per (phases, length, factor) and shared by every voice.
//
// Two deliberate differences. Where phases are interpolated, the coefficients are blended and each channel is filtered once, instead of
// filtering twice and blending the results: the same up to rounding, for less than half of the work. And a downsampling ratio that is not an exact fraction (a pitch-shifted voice) gets its filter
// designed for the cutoff rounded to 1/64 (bank_design_factor in float_resampler.cpp), so a pitch that moves every
// update reuses a cached bank instead of building a new one each time. Its output counts, delay and timing stay those of
// libswresample; only the coefficients move by the rounding. Exact ratios and upsampling are unchanged.
//
// Filter design, sample flow and the arithmetic of the kernels follow libswresample (FFmpeg, LGPL 2.1+), which is
// what this code has to stay bit-identical to (apart from the two differences above). (On x86 libswresample holds a few more input frames back in resample();
// this follows its AArch64 behaviour, which is what the app ships.) test/core-host/ngs_float_resampler_tests.cpp checks
// the algorithm on the host and test/core-api/ngs_parity_tests.cpp compares it against the real library on a device.

#include <cstdint>
#include <memory>
#include <vector>

namespace ngs {

struct FloatFilterBank;

class StereoFloatResampler {
public:
    // Fails (nullptr) for rates <= 0 and for ratios whose filter would not fit in memory.
    static std::unique_ptr<StereoFloatResampler> create(int source_rate, int dest_rate);
    ~StereoFloatResampler();
    StereoFloatResampler(const StereoFloatResampler &) = delete;
    StereoFloatResampler &operator=(const StereoFloatResampler &) = delete;

    // Goes on with the same stream at another ratio: the buffered input and the position in it stay, so a voice whose pitch moves has
    // no gap and no new filter. False (nothing changed): a converter that has not started, passes through, or lacks the older input
    // that a longer filter needs.
    bool change_rates(int source_rate, int dest_rate);

    // Where a stream whose rates have changed stands; cannot be told from the count of its input any more.
    struct Position {
        int index = 0;
        int frac = 0;
        int buffered = 0; // newest input frames that are still needed
    };
    Position position() const { return { index_, frac_, in_buf_count_ }; }
    // The converter of such a stream again, from its newest `frames` input frames (interleaved stereo). nullptr: they do not fit together.
    static std::unique_ptr<StereoFloatResampler> continue_stream(int source_rate, int dest_rate, const Position &position, const float *history, int frames);

    int source_rate() const { return source_rate_; }
    int dest_rate() const { return dest_rate_; }

    // swr_get_out_samples(): an upper bound for the frames convert() can produce from `in_frames` more input.
    int get_out_samples(int in_frames) const;
    // swr_get_delay(): the delay in units of 1/base seconds.
    int64_t get_delay(int64_t base) const;
    // swr_convert() for interleaved stereo float: consumes all `in_frames`, writes at most `out_capacity` frames and
    // returns how many it wrote.
    int convert(float *out, int out_capacity, const float *in, int in_frames);

    // Tests only: run the portable scalar kernels even where NEON is available.
    static void set_scalar_kernels_only(bool scalar_only);
    // Tests and diagnostics: the shape of the converter's filter.
    int filter_length() const { return filter_length_; }
    int phase_count() const { return phase_count_; }
    bool interpolates() const { return dst_incr_mod_ != 0; } // between two phases

private:
    StereoFloatResampler() = default;

    bool set_ratio(int source_rate, int dest_rate, bool moving);
    int resample(float *out, int out_count, const float *in, int in_count);
    int invert_initial_buffer(const float *in, int in_count);
    int multiple_resample(float *dst, int dst_size, const float *src, int src_size, int *consumed);
    int resample_linear(float *dst, const float *src, int n);
    int resample_common(float *dst, const float *src, int n);
    void reserve_input(int frames);

    int source_rate_ = 0;
    int dest_rate_ = 0;
    bool passthrough_ = false;

    std::shared_ptr<const FloatFilterBank> bank_;
    int phase_count_ = 0;
    int filter_length_ = 0;
    int filter_alloc_ = 0;
    int src_incr_ = 0;
    int dst_incr_ = 0;
    int dst_incr_div_ = 0;
    int dst_incr_mod_ = 0;
    int index_ = 0;
    int frac_ = 0;

    // Buffered input, four floats per frame: left, left, right, right (what the vector kernels load).
    std::vector<float> in_buf_;
    int in_buf_index_ = 0;
    int in_buf_count_ = 0;
    bool in_constraint_ = false;
    std::vector<float> staging_;
    std::vector<float> planes_; // deinterleaved window for the vector kernel of the exact-ratio path
};

} // namespace ngs
