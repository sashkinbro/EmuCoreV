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

#include <ngs/modules/atrac9.h>
#include <ngs/modules/atrac9_input.h>
#include <ngs/modules/buffer_chain.h>
#include <ngs/modules/logical_state_io.h>
#include <util/log.h>

extern "C" {
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>

namespace ngs {

static uint32_t playback_step(const SceNgsAT9Params &params, const ModuleData &data) {
    return RateConverter::step_of(params.playback_frequency, params.playback_scalar, data.parent->rack->system->sample_rate);
}

SwrContext *Atrac9Module::swr_mono_to_stereo = nullptr;
SwrContext *Atrac9Module::swr_stereo = nullptr;

std::unique_ptr<ModuleLogicalState> Atrac9Module::create_logical_state() const {
    return std::make_unique<Atrac9LogicalState>();
}

std::unique_ptr<ModuleRuntimeState> Atrac9Module::create_runtime_state() const {
    return std::make_unique<Atrac9RuntimeState>();
}

void Atrac9Module::on_state_change(const MemState &mem, ModuleData &data, const VoiceState previous) {
    SceNgsAT9States *state = data.get_state<SceNgsAT9States>();
    Atrac9LogicalState *logical = data.get_logical_state<Atrac9LogicalState>();

    if (data.parent->state == VOICE_STATE_ACTIVE && previous == VOICE_STATE_AVAILABLE) {
        state->samples_generated_since_key_on = 0;
        state->bytes_consumed_since_key_on = 0;
        state->current_byte_position_in_buffer = 0;
        logical->current_loop_count = 0;
        state->current_buffer = 0;
        logical->decoded_pcm.clear();
        logical->rate_converter.reset();
        logical->superframe_staging.clear();
        logical->starved_ticks = 0;
        logical->in_underrun_wait = false;
        std::memset(&logical->saved_state, 0, sizeof(logical->saved_state));
        logical->chain_ended = false;
        if (auto *runtime = static_cast<Atrac9RuntimeState *>(data.runtime_state.get())) {
            if (runtime->decoder) // the sound before may have been stopped within a superframe
                runtime->decoder->begin_superframe();
            runtime->decoder_synced = false;
            runtime->decoder_ahead = false;
        }
    } else if (data.parent->is_keyed_off && data.parent->state == VOICE_STATE_AVAILABLE) {
        state->current_byte_position_in_buffer = 0;
        logical->current_loop_count = 0;
        state->current_buffer = 0;
        logical->rate_converter.reset();
        logical->chain_ended = false;
        if (auto *runtime = static_cast<Atrac9RuntimeState *>(data.runtime_state.get()); runtime && runtime->decoder)
            runtime->decoder->begin_superframe();
    }
}

// The buffer has been read to its end: it is repeated, the next one follows, or that was the end of the chain. The game is told.
Atrac9Module::BufferEnd Atrac9Module::end_of_buffer(KernelState &kern, const MemState &mem, const SceUID thread_id, ModuleData &data, const SceNgsAT9Params *params, SceNgsAT9States *state, Atrac9LogicalState *logical, Atrac9RuntimeState *runtime, std::unique_lock<std::recursive_mutex> &scheduler_lock, std::unique_lock<std::mutex> &voice_lock) {
    const int32_t prev_index = state->current_buffer;
    const SceNgsAT9BufferParams &ended = params->buffer_params[prev_index];
    BufferEnd then = BufferEnd::GoesOn;

    logical->current_loop_count++;
    state->current_byte_position_in_buffer = 0;

    uint32_t reason = SCE_NGS_AT9_LOOPED_BUFFER, reason2 = 0;
    Address reason_ptr = 0;
    if (ended.loop_count != -1 && logical->current_loop_count > ended.loop_count) {
        logical->current_loop_count = 0;
        // the chain index comes from guest memory: anything outside the buffer table ends the stream
        const int32_t next_index = at9_valid_buffer_index(ended.next_buffer_index, SCE_NGS_AT9_MAX_BUFFER_PARAMS);
        if (next_index == -1) {
            // End of the chain. The reported state keeps naming the last buffer: streamers (Wwise in
            // Batman: Arkham Origins Blackgate) read current_buffer back with sceNgsVoiceGetStateData and
            // walk their buffer ring until they reach it, so an index outside the ring (-1) makes that walk
            // spin forever.
            reason = SCE_NGS_AT9_END_OF_DATA;
            logical->chain_ended = true;
            then = BufferEnd::LastOne;
        } else {
            reason = SCE_NGS_AT9_SWAPPED_BUFFER;
            reason2 = prev_index;
            reason_ptr = params->buffer_params[next_index].buffer.address();
            state->current_buffer = next_index;
        }
    } else {
        if (!logical->superframe_staging.empty()) {
            LOG_DEBUG("Discarding {} partial ATRAC9 bytes at loop wrap", logical->superframe_staging.size());
            logical->superframe_staging.clear();
            std::memset(&logical->saved_state, 0, sizeof(logical->saved_state));
            runtime->decoder = std::make_unique<Atrac9DecoderState>(params->config_data);
            runtime->decoder_synced = false;
            runtime->decoder_ahead = false;
        }
        reason2 = logical->current_loop_count;
        reason_ptr = ended.buffer.address();
    }

    voice_lock.unlock();
    scheduler_lock.unlock();
    if (data.invoke_callback(kern, mem, thread_id, reason, reason2, reason_ptr))
        return BufferEnd::Aborted;
    scheduler_lock.lock();
    voice_lock.lock();
    return then;
}

bool Atrac9Module::decode_more_data(KernelState &kern, const MemState &mem, const SceUID thread_id, ModuleData &data, const SceNgsAT9Params *params, SceNgsAT9States *state, Atrac9LogicalState *logical, Atrac9RuntimeState *runtime, bool &callback_requested_update_abort, std::unique_lock<std::recursive_mutex> &scheduler_lock, std::unique_lock<std::mutex> &voice_lock) {
    if (logical->chain_ended)
        return false;

    const SceNgsAT9BufferParams &bufparam = params->buffer_params[state->current_buffer];
    if (!bufparam.buffer || bufparam.bytes_count == 0) {
        // the chain goes on but the game has not filled this buffer yet
        logical->in_underrun_wait = true;
        return false;
    }

    const bool config_changed = (params->config_data != logical->decoder_config);

    // re-create the decoder if necessary
    if (!runtime->decoder || config_changed) {
        runtime->decoder = std::make_unique<Atrac9DecoderState>(params->config_data);
        runtime->decoder_synced = false;
        runtime->decoder_ahead = false;
        if (config_changed) {
            logical->decoder_config = params->config_data;
            std::memset(&logical->saved_state, 0, sizeof(logical->saved_state));
            logical->superframe_staging.clear();
        }
    }

    // A voice whose config word the decoder rejects (bad header, unknown channel layout) produces no
    // audio and ends, as on hardware; it must never reach the bit-stream decoder.
    if (!runtime->decoder->valid || runtime->decoder->get(DecoderQuery::AT9_SUPERFRAME_SIZE) == 0) {
        LOG_WARN_ONCE("NGS AT9: the voice has an invalid ATRAC9 config word ({:#010x}), no audio is produced", static_cast<uint32_t>(params->config_data));
        return false;
    }

    // re-apply the logical decoder state before we resume decoding (once per runtime decoder lifecycle)
    if (!runtime->decoder_synced) {
        runtime->decoder->load_state(&logical->saved_state);
        runtime->decoder_synced = true;
    }

    // Tells the game of the end of the buffer; false if the voice is gone.
    const auto buffer_ended = [&]() {
        callback_requested_update_abort = end_of_buffer(kern, mem, thread_id, data, params, state, logical, runtime, scheduler_lock, voice_lock) == BufferEnd::Aborted;
        return !callback_requested_update_abort;
    };
    if (state->current_byte_position_in_buffer >= bufparam.bytes_count)
        return buffer_ended(); // re-call this function

    // now we are sure we have a buffer with some data in it
    uint8_t *input = bufparam.buffer.cast<uint8_t>().get(mem) + state->current_byte_position_in_buffer;

    const uint32_t superframe_size = runtime->decoder->get(DecoderQuery::AT9_SUPERFRAME_SIZE);
    const uint32_t frames_in_superframe = runtime->decoder->get(DecoderQuery::AT9_FRAMES_IN_SUPERFRAME);
    const uint32_t first_frame = runtime->decoder->superframe_frame_idx;
    if (first_frame != 0 && bufparam.bytes_count - state->current_byte_position_in_buffer < runtime->decoder->superframe_data_left) {
        // the game has put another, shorter buffer in the place of the one that is being read
        runtime->decoder->flush();
        state->current_byte_position_in_buffer = bufparam.bytes_count;
        return true;
    }
    // where the superframe of the next frame begins
    const int32_t superframe_start = state->current_byte_position_in_buffer - static_cast<int32_t>(superframe_size - runtime->decoder->superframe_data_left);
    const uint32_t frame_bytes_gotten = bufparam.bytes_count - superframe_start;
    if (first_frame == 0 && (frame_bytes_gotten < superframe_size || !logical->superframe_staging.empty())) {
        // the superframe overlaps two buffers...
        uint32_t bytes_transferred = std::min<uint32_t>(frame_bytes_gotten, superframe_size - static_cast<uint32_t>(logical->superframe_staging.size()));
        uint32_t old_size = static_cast<uint32_t>(logical->superframe_staging.size());
        logical->superframe_staging.resize(old_size + bytes_transferred);
        std::memcpy(logical->superframe_staging.data() + old_size, input, bytes_transferred);

        if (logical->superframe_staging.size() < superframe_size) {
            // continue getting data
            state->current_byte_position_in_buffer = bufparam.bytes_count;
            return true;
        }

        // make the byte position negative, will be positive at the end
        state->current_byte_position_in_buffer = -(int32_t)old_size;
        input = logical->superframe_staging.data();
    }

    // number of valid bytes behind `input`
    const uint32_t input_avail = logical->superframe_staging.empty() ? frame_bytes_gotten : static_cast<uint32_t>(logical->superframe_staging.size());

    const uint32_t samples_per_frame = runtime->decoder->get(DecoderQuery::AT9_SAMPLE_PER_FRAME);
    const uint32_t samples_per_superframe = runtime->decoder->get(DecoderQuery::AT9_SAMPLE_PER_SUPERFRAME);
    // some games (like Muramasa) send the atrac9 files with the header, we need to skip it
    if (first_frame == 0) {
        if (const int64_t payload_offset = at9_riff_data_offset(input, input_avail); payload_offset >= 0) {
            state->current_byte_position_in_buffer += static_cast<int32_t>(payload_offset);
            return true;
        }
        if (input_avail >= 12 && std::memcmp(input, "RIFF", 4) == 0 && std::memcmp(input + 8, "WAVE", 4) == 0) {
            LOG_WARN_ONCE("NGS AT9: malformed RIFF header, buffer skipped");
            state->current_byte_position_in_buffer = bufparam.bytes_count;
            return true;
        }
    }

    // One frame at a time, as on the console: the work is spread over the updates, and the position the game reads and the end of a
    // buffer it is told of are those of the sound that is really needed.
    const bool in_two_buffers = !logical->superframe_staging.empty();
    uint32_t frame_count = in_two_buffers ? frames_in_superframe : 1;

    runtime->decoded_superframe_samples.resize(static_cast<size_t>(samples_per_superframe) * sizeof(float) * 2);
    uint32_t decoded_superframe_pos = 0;
    float peak = 0.0f;
    bool got_decode_error = false;
    const int32_t position_before = in_two_buffers ? 0 : state->current_byte_position_in_buffer;
    const int32_t pos_after_this_superframe = (in_two_buffers ? state->current_byte_position_in_buffer : superframe_start) + static_cast<int32_t>(superframe_size);
    for (uint32_t frame = 0; frame < frame_count; frame++) {
        if (!runtime->decoder->send(input, 0)) {
            got_decode_error = true;
            break;
        }

        // convert from int16 to stereo float and compute peak in a single pass
        const uint32_t channel_count = runtime->decoder->get(DecoderQuery::CHANNELS);
        runtime->temporary_bytes.resize(static_cast<size_t>(samples_per_frame) * sizeof(int16_t) * channel_count);
        DecoderSize decoder_size;
        runtime->decoder->receive(runtime->temporary_bytes.data(), &decoder_size);

        const float frame_peak = spread_s16_to_stereo(
            reinterpret_cast<const int16_t *>(runtime->temporary_bytes.data()),
            reinterpret_cast<float *>(runtime->decoded_superframe_samples.data() + decoded_superframe_pos),
            decoder_size.samples, channel_count, channel_map_of(params->channel_map[0], params->channel_map[1], channel_count));
        peak = std::max(peak, frame_peak);

        decoded_superframe_pos += decoder_size.samples * sizeof(float) * 2;
        input += runtime->decoder->get_es_size();
        state->current_byte_position_in_buffer += runtime->decoder->get_es_size();
    }
    // a bad frame takes the rest of its superframe with it: silence, not the samples of the superframe before
    if (got_decode_error)
        frame_count = frames_in_superframe - first_frame;
    std::fill(runtime->decoded_superframe_samples.begin() + decoded_superframe_pos, runtime->decoded_superframe_samples.end(), uint8_t{ 0 });

    // we need to account for samples skipped at the beginning or the end of the buffer
    uint32_t decoded_size = frame_count * samples_per_frame;
    uint32_t decoded_start_offset = 0;
    // if the superframe is across two buffers, I don't know how to interpret the skipped samples (which are in the middle of the frame)...
    if (!in_two_buffers) {
        const uint32_t sample_index = (superframe_start / superframe_size) * samples_per_superframe + first_frame * samples_per_frame;
        if (bufparam.samples_discard_start_off > sample_index) {
            decoded_start_offset = std::min(decoded_size, static_cast<uint32_t>(bufparam.samples_discard_start_off - sample_index));
            decoded_size -= decoded_start_offset;
        }

        const uint32_t samples_left_after = (frame_bytes_gotten / superframe_size - 1) * samples_per_superframe
            + (frames_in_superframe - first_frame - frame_count) * samples_per_frame;
        if (bufparam.samples_discard_end_off > samples_left_after)
            decoded_size -= std::min(decoded_size, static_cast<uint32_t>(bufparam.samples_discard_end_off - samples_left_after));
    }

    // counted in superframes
    if (peak > 0.0001f) {
        logical->diag_silent_streak = 0;
    } else if (first_frame + frame_count == frames_in_superframe) {
        logical->diag_silent_streak++;
        if (logical->diag_silent_streak >= 12 && (logical->diag_silent_streak % 96) == 12) {
            LOG_DEBUG("Recreating ATRAC9 decoder after {} silent superframes", logical->diag_silent_streak);
            logical->superframe_staging.clear();
            runtime->decoder = std::make_unique<Atrac9DecoderState>(params->config_data);
        }
    }

    // assume skipped samples happen before playback-rate scaling
    const auto *const decoded = reinterpret_cast<const float *>(runtime->decoded_superframe_samples.data()) + static_cast<size_t>(decoded_start_offset) * 2;
    if (logical->rate_converter.converts(playback_step(*params, data))) {
        logical->rate_converter.feed(decoded, decoded_size);
    } else if (decoded_size != 0) {
        logical->decoded_pcm.append_bytes(reinterpret_cast<const uint8_t *>(decoded), decoded_size);
        logical->rate_converter.passed_by(decoded + (static_cast<size_t>(decoded_size) - 1) * 2);
    }

    if (got_decode_error)
        state->current_byte_position_in_buffer = pos_after_this_superframe;
    const int32_t consumed = in_two_buffers ? static_cast<int32_t>(superframe_size) : state->current_byte_position_in_buffer - position_before;

    if (got_decode_error) {
        LOG_WARN_ONCE("ATRAC9 decode failed; resynchronizing at the next superframe boundary");
        voice_lock.unlock();
        scheduler_lock.unlock();

        callback_requested_update_abort = data.invoke_callback(kern, mem, thread_id, SCE_NGS_AT9_DECODE_ERROR, state->current_byte_position_in_buffer,
            params->buffer_params[state->current_buffer].buffer.address());
        if (callback_requested_update_abort)
            return false;

        scheduler_lock.lock();
        voice_lock.lock();

        // flush or we'll get an error next time we want to decode
        runtime->decoder->flush();
    }

    logical->superframe_staging.clear();

    state->bytes_consumed_since_key_on += consumed;
    state->total_bytes_consumed += consumed;
    runtime->decoder_ahead = true;

    // told at once, while the last frame still has to be played: the game has that long to fill what follows
    if (state->current_byte_position_in_buffer >= bufparam.bytes_count)
        return buffer_ended();
    return true;
}

bool Atrac9Module::process(KernelState &kern, const MemState &mem, const SceUID thread_id, ModuleData &data, std::unique_lock<std::recursive_mutex> &scheduler_lock, std::unique_lock<std::mutex> &voice_lock) {
    // Restored voices are not decoded until the game re-arms them.
    if (data.needs_reinit)
        return true;

    const SceNgsAT9Params *params = data.get_parameters<SceNgsAT9Params>(mem);
    SceNgsAT9States *state = data.get_state<SceNgsAT9States>();
    Atrac9LogicalState *logical = data.get_logical_state<Atrac9LogicalState>();
    Atrac9RuntimeState *runtime = data.get_runtime_state<Atrac9RuntimeState>();
    assert(state);

    if (at9_valid_buffer_index(state->current_buffer, SCE_NGS_AT9_MAX_BUFFER_PARAMS) == -1) {
        return true;
    }
    if (state->bytes_consumed_since_key_on == 0) {
        const int32_t begin = begin_behind_empty_buffer(params->buffer_params, SCE_NGS_AT9_MAX_BUFFER_PARAMS, state->current_buffer);
        if (begin != -1) {
            const int32_t empty = state->current_buffer;
            state->current_buffer = begin;
            state->current_byte_position_in_buffer = 0;
            logical->current_loop_count = 0;
            voice_lock.unlock();
            scheduler_lock.unlock();
            if (data.invoke_callback(kern, mem, thread_id, SCE_NGS_AT9_SWAPPED_BUFFER, empty, params->buffer_params[begin].buffer.address()))
                return false;
            scheduler_lock.lock();
            voice_lock.lock();
            params = data.get_parameters<SceNgsAT9Params>(mem);
        }
    }
    logical->decoded_pcm.compact();

    bool is_finished = false;
    // call decode more data until we either have an error or reached end of data
    RateConverter &converter = logical->rate_converter;
    const uint32_t granularity = static_cast<uint32_t>(data.parent->rack->system->granularity);
    const bool ended_before = logical->chain_ended;
    logical->in_underrun_wait = false;
    while (true) {
        const uint32_t available = logical->decoded_pcm.available_frames();
        const uint32_t step = playback_step(*params, data);
        // the console always has a few frames in hand (twin62), so it knows of the end of a buffer before it needs what follows
        constexpr uint32_t frames_in_hand = RateConverter::tail_frames;
        if (available >= granularity + (converter.converts(step) ? 0 : frames_in_hand))
            break;
        const uint32_t missing_frames = granularity - std::min(available, granularity);
        if (converter.converts(step) && converter.take(missing_frames, step, logical->decoded_pcm.samples) != 0)
            continue;
        bool callback_requested_update_abort = false;
        if (!decode_more_data(kern, mem, thread_id, data, params, state, logical, runtime, callback_requested_update_abort, scheduler_lock, voice_lock)) {
            if (callback_requested_update_abort)
                return false;
            // the voice ends in the update after the one that told of the end, or later if there is still enough to play
            is_finished = !logical->in_underrun_wait && (ended_before || !logical->chain_ended);
            break;
        }
        params = data.get_parameters<SceNgsAT9Params>(mem); // a callback may have given others
    }

    if (logical->in_underrun_wait && logical->decoded_pcm.empty()) {
        // Keyed on before the first buffer, or a mid-stream underrun: stay alive, do not finish.
        constexpr int8_t max_starved_ticks = 16; // ~170ms at the default granularity
        if (logical->starved_ticks < max_starved_ticks) {
            logical->starved_ticks++;
            LOG_WARN_ONCE("NGS AT9: waiting for the game to publish buffer data (was previously an instant voice kill)");
            return false;
        }
        // never recovered: deliver the end the stream never reached, then finish
        voice_lock.unlock();
        scheduler_lock.unlock();
        if (data.invoke_callback(kern, mem, thread_id, SCE_NGS_AT9_END_OF_DATA, 0, 0))
            return false;
        scheduler_lock.lock();
        voice_lock.lock();
        return true;
    }
    if (!logical->in_underrun_wait)
        logical->starved_ticks = 0;

    if ((is_finished || logical->chain_ended) && logical->decoded_pcm.available_frames() < granularity)
        converter.finish(granularity - logical->decoded_pcm.available_frames(), playback_step(*params, data), logical->decoded_pcm.samples);
    const uint32_t available_samples = logical->decoded_pcm.available_frames();
    const uint32_t samples_to_be_passed = std::min<uint32_t>(available_samples, granularity);

    if (available_samples >= granularity) {
        data.parent->products[0].data = logical->decoded_pcm.read_bytes();
    } else {
        data.ensure_scratch_size(static_cast<size_t>(granularity) * sizeof(float) * 2);
        std::fill(data.scratch_data.begin(), data.scratch_data.end(), 0);
        if (available_samples > 0) {
            std::memcpy(data.scratch_data.data(), logical->decoded_pcm.read_bytes(), static_cast<size_t>(available_samples) * sizeof(float) * 2);
        }
        data.parent->products[0].data = data.scratch_data.data();
    }

    logical->decoded_pcm.consume_frames(samples_to_be_passed);
    // the console counts what it has played, in whole updates and by the channels of the voice (twin58, twin62)
    if (samples_to_be_passed != 0) {
        const uint32_t samples = granularity * (data.parent->rack->channels_per_voice == 1 ? 1 : 2);
        state->samples_generated_since_key_on += samples;
        state->samples_generated_total += samples;
    }

    // Assume a live unpaused stream decoding just silence for ~15s is an abandoned stream
    constexpr bool NGS_FINISH_DEAD_STREAMS = true;
    constexpr uint32_t DEAD_STREAM_SILENT_SUPERFRAMES = 700;
    // not a buffer the game loops without end: there the silence is meant
    const bool endless = state->current_buffer >= 0 && state->current_buffer < static_cast<int32_t>(std::size(params->buffer_params))
        && params->buffer_params[state->current_buffer].loop_count == -1;
    if (NGS_FINISH_DEAD_STREAMS && !endless && !is_finished && logical->diag_silent_streak >= DEAD_STREAM_SILENT_SUPERFRAMES) {
        LOG_DEBUG("Finishing ATRAC9 stream after {} silent superframes", logical->diag_silent_streak);
        voice_lock.unlock();
        scheduler_lock.unlock();
        if (data.invoke_callback(kern, mem, thread_id, SCE_NGS_AT9_END_OF_DATA, 0, 0))
            return false;
        scheduler_lock.lock();
        voice_lock.lock();
        return true;
    }

    return is_finished;
}

void Atrac9Module::capture_logical_state(const ModuleData &data, std::vector<uint8_t> &out) const {
    const auto *logical = static_cast<const Atrac9LogicalState *>(data.logical_state.get());
    const auto *runtime = static_cast<const Atrac9RuntimeState *>(data.runtime_state.get());
    logical_state_io::capture_atrac9_snapshot(logical, runtime ? runtime->decoder.get() : nullptr, runtime && runtime->decoder_ahead, out);
}

bool Atrac9Module::restore_logical_state(ModuleData &data, const std::vector<uint8_t> &in) const {
    std::unique_ptr<Atrac9LogicalState> restored;
    if (!logical_state_io::restore_atrac9(in, restored))
        return false;
    data.runtime_state.reset();
    data.logical_state = std::move(restored);
    return true;
}

void Atrac9Module::free_swr_contexts() {
    if (swr_mono_to_stereo) {
        swr_free(&swr_mono_to_stereo);
        swr_mono_to_stereo = nullptr;
    }
    if (swr_stereo) {
        swr_free(&swr_stereo);
        swr_stereo = nullptr;
    }
}

void Atrac9Module::cleanup_voice_state(ModuleData &data) {
    data.runtime_state.reset();
}

} // namespace ngs
