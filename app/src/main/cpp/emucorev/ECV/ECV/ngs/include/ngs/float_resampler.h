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
// It does what libswresample does for packed stereo float with its default options (32-tap Kaiser(9) polyphase filter, 0.97 cutoff, a phase
// for every output of a ratio that is a short fraction, else linear interpolation between phases), with the same start-up reflection and
// the same output counts. What it avoids is the cost around that: a filter bank is built once and shared by every voice, the input is taken
// apart into two planes once, and a voice whose channels are the same is filtered once.
//
// Deliberate differences. Between phases there are 256 of them, not 1024: with the interpolation the error stays below that of 16 bit
// samples, and the bank fits the first level cache. A downsampling ratio that is not a short fraction (a pitch-shifted voice) gets its filter
// designed for the cutoff rounded to 1/64 (bank_design_factor in float_resampler.cpp), so a pitch that moves every update reuses a cached
// bank. Output counts, delay and timing stay those of libswresample.
//
// test/core-host/ngs_float_resampler_tests.cpp checks it on the host, test/core-api/ngs_parity_tests.cpp compares it with the real library
// on a device.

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
    void append(const float *in, int in_frames);
    bool mirror_beginning();
    int filter(float *dst, int n);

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

    // Buffered input, left and right: frames that are used already, then from in_buf_index_ on in_buf_count_ that are still needed, then zeros
    std::vector<float> planes_[2];
    int in_buf_index_ = 0;
    int in_buf_count_ = 0;
    // newest input frames whose two channels are the same; while that covers all needed input one channel is filtered for both
    static constexpr int all_frames = 1 << 28;
    int one_channel_frames_ = 0;
};

} // namespace ngs
