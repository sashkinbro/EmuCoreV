// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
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

#include <ngs/rate_resampler.h>
#include <util/log.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <numeric>

namespace ngs {
namespace {
constexpr uint32_t stereo_channels = 2;
constexpr uint32_t history_safety_margin_frames = 128;
constexpr uint32_t history_compact_threshold_frames = 1024;

bool create_stereo_rate_resampler(StereoRateResamplerRuntimeState &runtime, const int source_rate,
    const int dest_rate) {
    runtime.context = StereoFloatResampler::create(source_rate, dest_rate);
    if (!runtime.context) {
        LOG_ERROR("Failed to create the stereo rate resampler for {} -> {} Hz.", source_rate, dest_rate);
        return false;
    }

    runtime.source_rate = source_rate;
    runtime.dest_rate = dest_rate;
    return true;
}

void compact_history_if_needed(StereoRateResamplerLogicalState &logical) {
    if (logical.input_history.read_offset_frames == 0) {
        return;
    }

    const uint32_t total_frames = logical.input_history.total_frames();
    if (logical.input_history.read_offset_frames >= history_compact_threshold_frames
        || logical.input_history.read_offset_frames >= (total_frames / 2)) {
        logical.input_history.compact();
    }
}

void trim_history(StereoRateResamplerRuntimeState &runtime, StereoRateResamplerLogicalState &logical) {
    if (!runtime.context) {
        logical.input_history.clear();
        return;
    }

    const int64_t delay = runtime.context->get_delay(runtime.source_rate);
    // Delay includes the buffered right half of the FIR. Retain its left half
    // too; delay+128 alone is insufficient for substantial downsampling and
    // can replay as an unprimed filter with a different output count.
    const uint64_t keep_frames = static_cast<uint64_t>(std::max<int64_t>(delay, 0)) * 2 + history_safety_margin_frames;
    const uint32_t available_frames = logical.input_history.available_frames();

    if (available_frames > keep_frames) {
        logical.input_history.consume_frames(static_cast<uint32_t>(available_frames - keep_frames));
        compact_history_if_needed(logical);
    }
}

bool replay_history(StereoRateResamplerRuntimeState &runtime, StereoRateResamplerLogicalState &logical) {
    if (!logical.is_replayable())
        return false;
    logical.input_history.compact();

    const uint32_t history_frames = logical.input_history.available_frames();
    if (history_frames == 0) {
        return true;
    }

    if (logical.total_input_frames < history_frames)
        return false;
    // Dropping an integral source-rate/gcd period leaves the rational phase
    // unchanged. Replay only the remainder as zeros, followed by the retained
    // real FIR history. All replay output is discarded; the restored decoded
    // PCM queue already contains the samples made available to the voice.
    const uint64_t period = runtime.source_rate / std::gcd(runtime.source_rate, runtime.dest_rate);
    uint64_t prefix_frames = (logical.total_input_frames - history_frames) % period;
    std::array<float, 1024 * stereo_channels> zeros{};
    while (prefix_frames) {
        const int count = static_cast<int>(std::min<uint64_t>(prefix_frames, zeros.size() / stereo_channels));
        const int output_capacity = runtime.context->get_out_samples(count);
        if (output_capacity < 0 || static_cast<uint64_t>(output_capacity) > max_rate_replay_output_frames)
            return false;
        runtime.scratch_buffer.resize(static_cast<size_t>(output_capacity) * sizeof(float) * stereo_channels);
        float *discard = reinterpret_cast<float *>(runtime.scratch_buffer.data());
        if (runtime.context->convert(discard, output_capacity, zeros.data(), count) < 0)
            return false;
        prefix_frames -= count;
    }

    const int out_samples = runtime.context->get_out_samples(static_cast<int>(history_frames));
    if (out_samples < 0 || static_cast<uint64_t>(out_samples) > max_rate_replay_output_frames) {
        LOG_ERROR("Failed to query stereo rate resampler replay output size for {} history frames (error {}).",
            history_frames, out_samples);
        return false;
    }

    runtime.scratch_buffer.resize(static_cast<size_t>(out_samples) * sizeof(float) * stereo_channels);

    float *discard_output = reinterpret_cast<float *>(runtime.scratch_buffer.data());
    const float *history_input = reinterpret_cast<const float *>(logical.input_history.read_bytes());
    const int result = runtime.context->convert(discard_output, out_samples, history_input,
        static_cast<int>(history_frames));
    if (result < 0) {
        LOG_ERROR("Failed to replay {} history frames into stereo rate resampler (error {}).",
            history_frames, result);
        return false;
    }
    return true;
}
} // namespace

void destroy_stereo_rate_resampler(StereoRateResamplerRuntimeState &runtime) {
    runtime.context.reset();

    runtime.source_rate = 0;
    runtime.dest_rate = 0;
    runtime.scratch_buffer.clear();
}

bool ensure_stereo_rate_resampler(StereoRateResamplerRuntimeState &runtime, StereoRateResamplerLogicalState &logical,
    const int source_rate, const int dest_rate) {
    if (source_rate <= 0 || dest_rate <= 0) {
        LOG_ERROR("Invalid stereo rate resampler configuration {} -> {} Hz.", source_rate, dest_rate);
        return false;
    }

    const bool needs_recreate = logical.needs_reset || !runtime.context || runtime.source_rate != source_rate
        || runtime.dest_rate != dest_rate;

    if (!needs_recreate) {
        return true;
    }

    if (!logical.needs_reset && !runtime.context && logical.moved) {
        // a restored state
        logical.input_history.compact();
        runtime.context = StereoFloatResampler::continue_stream(logical.source_rate, logical.dest_rate, logical.position,
            reinterpret_cast<const float *>(logical.input_history.read_bytes()), static_cast<int>(logical.input_history.available_frames()));
        if (runtime.context) {
            runtime.source_rate = logical.source_rate;
            runtime.dest_rate = logical.dest_rate;
            if (source_rate == runtime.source_rate && dest_rate == runtime.dest_rate)
                return true;
        }
    }

    if (!logical.needs_reset && runtime.context && runtime.context->change_rates(source_rate, dest_rate)) {
        runtime.source_rate = source_rate;
        runtime.dest_rate = dest_rate;
        logical.moved = true;
        logical.position = runtime.context->position();
        logical.total_input_frames = logical.input_history.available_frames();
        logical.source_rate = source_rate;
        logical.dest_rate = dest_rate;
        return true;
    }

    destroy_stereo_rate_resampler(runtime);
    if (logical.moved) {
        logical.moved = false;
        logical.position = {};
        logical.total_input_frames = logical.input_history.available_frames();
    }
    if (!create_stereo_rate_resampler(runtime, source_rate, dest_rate)) {
        return false;
    }

    if (logical.source_rate != source_rate || logical.dest_rate != dest_rate) {
        // A rate change starts a new filter/timebase, preserving the existing
        // behavior of warming the new filter from recent input. Its absolute
        // position starts with precisely that replay, not the previous rate.
        logical.total_input_frames = logical.input_history.available_frames();
        logical.source_rate = source_rate;
        logical.dest_rate = dest_rate;
    }

    if (!replay_history(runtime, logical)) {
        destroy_stereo_rate_resampler(runtime);
        return false;
    }

    logical.needs_reset = false;
    return true;
}

uint32_t process_stereo_rate_resampler(StereoRateResamplerRuntimeState &runtime, StereoRateResamplerLogicalState &logical,
    const uint8_t *input, const uint32_t input_frames, PCMFrameQueue &output) {
    if (!input || input_frames == 0 || !runtime.context) {
        return 0;
    }

    const int out_samples = runtime.context->get_out_samples(static_cast<int>(input_frames));
    if (out_samples < 0) {
        LOG_ERROR("Failed to query stereo rate resampler output size for {} input frames (error {}).",
            input_frames, out_samples);
        return 0;
    }

    const size_t old_samples = output.samples.size();
    output.samples.resize(old_samples + static_cast<size_t>(out_samples) * stereo_channels);

    const int produced_samples = runtime.context->convert(output.samples.data() + old_samples, out_samples,
        reinterpret_cast<const float *>(input), static_cast<int>(input_frames));

    if (produced_samples < 0) {
        LOG_ERROR("Stereo rate resampler failed while converting {} input frames (error {}).",
            input_frames, produced_samples);
        output.samples.resize(old_samples);
        return 0;
    }

    output.samples.resize(old_samples + static_cast<size_t>(produced_samples) * stereo_channels);

    logical.input_history.append_bytes(input, input_frames);
    logical.total_input_frames += input_frames;
    if (logical.moved)
        logical.position = runtime.context->position();
    trim_history(runtime, logical);

    return static_cast<uint32_t>(produced_samples);
}

} // namespace ngs
