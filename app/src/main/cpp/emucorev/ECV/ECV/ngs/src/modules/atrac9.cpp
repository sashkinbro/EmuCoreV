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
#include <ngs/modules/logical_state_io.h>
#include <util/log.h>

extern "C" {
#include <libswresample/swresample.h>
}

#include <cassert>
#include <cmath>
#include <cstring>

namespace ngs {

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
        logical->rate_resampler.reset();
        logical->superframe_staging.clear();
        logical->starved_ticks = 0;
        logical->in_underrun_wait = false;
        std::memset(&logical->saved_state, 0, sizeof(logical->saved_state));
    } else if (data.parent->is_keyed_off && data.parent->state == VOICE_STATE_AVAILABLE) {
        state->current_byte_position_in_buffer = 0;
        logical->current_loop_count = 0;
        state->current_buffer = 0;
        logical->rate_resampler.reset();
    }
}

void Atrac9Module::on_param_change(const MemState &mem, ModuleData &data) {
    Atrac9LogicalState *logical = data.get_logical_state<Atrac9LogicalState>();
    const SceNgsAT9Params *old_params = reinterpret_cast<SceNgsAT9Params *>(data.last_info.data());
    const SceNgsAT9Params *new_params = static_cast<SceNgsAT9Params *>(data.info.data.get(mem));

    if (old_params->playback_frequency != new_params->playback_frequency || old_params->playback_scalar != new_params->playback_scalar) {
        logical->rate_resampler.reset();
    }
}

bool Atrac9Module::decode_more_data(KernelState &kern, const MemState &mem, const SceUID thread_id, ModuleData &data, const SceNgsAT9Params *params, SceNgsAT9States *state, Atrac9LogicalState *logical, Atrac9RuntimeState *runtime, bool &callback_requested_update_abort, std::unique_lock<std::recursive_mutex> &scheduler_lock, std::unique_lock<std::mutex> &voice_lock) {
    const SceNgsAT9BufferParams &bufparam = params->buffer_params[state->current_buffer];

    const bool config_changed = (params->config_data != logical->decoder_config);

    // re-create the decoder if necessary
    if (!runtime->decoder || config_changed) {
        runtime->decoder = std::make_unique<Atrac9DecoderState>(params->config_data);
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

    // re-apply the logical decoder state before we resume decoding
    runtime->decoder->load_state(&logical->saved_state);

    if (state->current_byte_position_in_buffer >= bufparam.bytes_count) {
        const int32_t prev_index = state->current_buffer;

        voice_lock.unlock();
        scheduler_lock.unlock();

        logical->current_loop_count++;
        state->current_byte_position_in_buffer = 0;

        if ((bufparam.loop_count != -1) && (logical->current_loop_count > bufparam.loop_count)) {
            logical->current_loop_count = 0;

            // the chain index comes from guest memory: anything outside the buffer table ends the stream
            const int32_t next_index = at9_valid_buffer_index(bufparam.next_buffer_index, SCE_NGS_AT9_MAX_BUFFER_PARAMS);

            if (next_index == -1) {
                // End of the chain. The reported state keeps naming the last buffer, fully consumed:
                // streamers (Wwise in Batman: Arkham Origins Blackgate) read current_buffer back with
                // sceNgsVoiceGetStateData and walk their buffer ring until they reach it, so an index
                // outside the ring (-1) makes that walk spin forever.
                state->current_byte_position_in_buffer = bufparam.bytes_count;
                callback_requested_update_abort = data.invoke_callback(kern, mem, thread_id, SCE_NGS_AT9_END_OF_DATA, 0, 0);
                if (callback_requested_update_abort)
                    return false;

                // we are done
                scheduler_lock.lock();
                voice_lock.lock();
                return false;
            }

            state->current_buffer = next_index;
            if (!params->buffer_params[state->current_buffer].buffer
                || (params->buffer_params[state->current_buffer].bytes_count == 0)) {
                // Chain continues but the next buffer is empty: prod the streamer and wait.
                callback_requested_update_abort = data.invoke_callback(kern, mem, thread_id, SCE_NGS_AT9_SWAPPED_BUFFER, prev_index,
                    params->buffer_params[state->current_buffer].buffer.address());
                if (callback_requested_update_abort)
                    return false;
                scheduler_lock.lock();
                voice_lock.lock();
                logical->in_underrun_wait = true;
                return false;
            } else {
                callback_requested_update_abort = data.invoke_callback(kern, mem, thread_id, SCE_NGS_AT9_SWAPPED_BUFFER, prev_index,
                    params->buffer_params[state->current_buffer].buffer.address());
                if (callback_requested_update_abort)
                    return false;
            }
        } else {
            if (!logical->superframe_staging.empty()) {
                LOG_DEBUG("Discarding {} partial ATRAC9 bytes at loop wrap", logical->superframe_staging.size());
                logical->superframe_staging.clear();
                std::memset(&logical->saved_state, 0, sizeof(logical->saved_state));
                runtime->decoder = std::make_unique<Atrac9DecoderState>(params->config_data);
            }
            callback_requested_update_abort = data.invoke_callback(kern, mem, thread_id, SCE_NGS_AT9_LOOPED_BUFFER, logical->current_loop_count,
                params->buffer_params[state->current_buffer].buffer.address());
            if (callback_requested_update_abort)
                return false;
        }

        scheduler_lock.lock();
        voice_lock.lock();

        // re-call this function
        return true;
    }

    // now we are sure we have a buffer with some data in it
    uint8_t *input = bufparam.buffer.cast<uint8_t>().get(mem) + state->current_byte_position_in_buffer;

    const uint32_t superframe_size = runtime->decoder->get(DecoderQuery::AT9_SUPERFRAME_SIZE);
    uint32_t frame_bytes_gotten = bufparam.bytes_count - state->current_byte_position_in_buffer;
    if (frame_bytes_gotten < superframe_size || !logical->superframe_staging.empty()) {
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
    // we need to account for sampled skipped at the beginning or the end of the buffer
    uint32_t decoded_size = samples_per_superframe;
    uint32_t decoded_start_offset = 0;

    // some games (like Muramasa) send the atrac9 files with the header, we need to skip it
    if (const int64_t payload_offset = at9_riff_data_offset(input, input_avail); payload_offset >= 0) {
        state->current_byte_position_in_buffer += static_cast<int32_t>(payload_offset);
        return true;
    }
    if (input_avail >= 12 && std::memcmp(input, "RIFF", 4) == 0 && std::memcmp(input + 8, "WAVE", 4) == 0) {
        LOG_WARN_ONCE("NGS AT9: malformed RIFF header, buffer skipped");
        state->current_byte_position_in_buffer = bufparam.bytes_count;
        return true;
    }

    // if the superframe is across two buffers, I don't know how to interpret the skipped samples (which are in the middle of the frame)...
    if (logical->superframe_staging.empty()) {
        // remove skipped samples at the beginning and the end of the buffer
        // in case you have more than a superframe of samples skipped (I don't know if this can happen)
        const uint32_t sample_index = (state->current_byte_position_in_buffer / superframe_size) * samples_per_superframe;
        if (bufparam.samples_discard_start_off > sample_index) {
            // first chunk
            const uint32_t skipped_samples = std::min(samples_per_superframe, static_cast<uint32_t>(bufparam.samples_discard_start_off - sample_index));
            decoded_start_offset += skipped_samples;
            decoded_size -= skipped_samples;
        }

        const uint32_t samples_left_after = (frame_bytes_gotten / superframe_size - 1) * samples_per_superframe;
        if (bufparam.samples_discard_end_off > samples_left_after) {
            // last chunk
            decoded_size -= std::min(decoded_size, static_cast<uint32_t>(bufparam.samples_discard_end_off - samples_left_after));
        }
    }

    runtime->decoded_superframe_samples.resize(static_cast<size_t>(runtime->decoder->get(DecoderQuery::AT9_SAMPLE_PER_SUPERFRAME)) * sizeof(float) * 2);
    uint32_t decoded_superframe_pos = 0;
    bool got_decode_error = false;
    const int32_t pos_after_this_superframe = state->current_byte_position_in_buffer + static_cast<int32_t>(superframe_size);
    // decode a whole superframe at a time
    for (uint32_t frame = 0; frame < runtime->decoder->get(DecoderQuery::AT9_FRAMES_IN_SUPERFRAME); frame++) {
        if (!runtime->decoder->send(input, 0)) {
            got_decode_error = true;
            break;
        }

        // convert from int16 to float
        const uint32_t channel_count = runtime->decoder->get(DecoderQuery::CHANNELS);
        runtime->temporary_bytes.resize(static_cast<size_t>(samples_per_frame) * sizeof(int16_t) * channel_count);
        DecoderSize decoder_size;
        runtime->decoder->receive(runtime->temporary_bytes.data(), &decoder_size);

        SwrContext *swr;
        if (channel_count == 1) {
            if (!swr_mono_to_stereo) {
                AVChannelLayout layout_mono = AV_CHANNEL_LAYOUT_MONO;
                AVChannelLayout layout_stereo = AV_CHANNEL_LAYOUT_STEREO;

                int ret = swr_alloc_set_opts2(&swr_mono_to_stereo,
                    &layout_stereo, AV_SAMPLE_FMT_FLT, 480000,
                    &layout_mono, AV_SAMPLE_FMT_S16, 480000,
                    0, nullptr);
                assert(ret == 0);
                ret = swr_init(swr_mono_to_stereo);
                assert(ret == 0);
            }

            swr = swr_mono_to_stereo;
        } else {
            if (!swr_stereo) {
                AVChannelLayout layout_stereo = AV_CHANNEL_LAYOUT_STEREO;
                int ret = swr_alloc_set_opts2(&swr_stereo,
                    &layout_stereo, AV_SAMPLE_FMT_FLT, 480000,
                    &layout_stereo, AV_SAMPLE_FMT_S16, 480000,
                    0, nullptr);
                assert(ret == 0);
                ret = swr_init(swr_stereo);
                assert(ret == 0);
            }

            swr = swr_stereo;
        }

        const uint8_t *swr_data_in = runtime->temporary_bytes.data();
        uint8_t *swr_data_out = runtime->decoded_superframe_samples.data() + decoded_superframe_pos;
        swr_convert(swr, &swr_data_out, decoder_size.samples, &swr_data_in, decoder_size.samples);

        decoded_superframe_pos += decoder_size.samples * sizeof(float) * 2;
        input += runtime->decoder->get_es_size();
        state->current_byte_position_in_buffer += runtime->decoder->get_es_size();
    }

    {
        float sf_peak = 0.0f;
        const float *sf = reinterpret_cast<const float *>(runtime->decoded_superframe_samples.data());
        for (uint32_t k = 0; k < decoded_superframe_pos / sizeof(float); k++)
            sf_peak = std::max(sf_peak, std::abs(sf[k]));
        if (sf_peak <= 0.0001f)
            logical->diag_silent_streak++;
        else
            logical->diag_silent_streak = 0;
        if (logical->diag_silent_streak >= 12 && (logical->diag_silent_streak % 96) == 12) {
            LOG_DEBUG("Recreating ATRAC9 decoder after {} silent superframes", logical->diag_silent_streak);
            std::memset(&logical->saved_state, 0, sizeof(logical->saved_state));
            logical->superframe_staging.clear();
            runtime->decoder = std::make_unique<Atrac9DecoderState>(params->config_data);
        }
    }

    const int32_t sample_rate = data.parent->rack->system->sample_rate;
    if (params->playback_scalar != 1 || static_cast<int>(std::round(params->playback_frequency)) != sample_rate) {
        LOG_INFO_ONCE("The currently running game requests playback rate scaling when decoding audio. Audio might crackle.");
        double src_sample_rate = params->playback_frequency;
        if (params->playback_scalar != 1.0f) {
            src_sample_rate *= params->playback_scalar;
        }

        ensure_stereo_rate_resampler(runtime->rate_resampler, logical->rate_resampler,
            static_cast<int>(src_sample_rate), sample_rate);
        // sssume skipped samples happen before playback-rate scaling
        decoded_size = process_stereo_rate_resampler(runtime->rate_resampler, logical->rate_resampler,
            runtime->decoded_superframe_samples.data() + decoded_start_offset * sizeof(float) * 2, decoded_size,
            logical->decoded_pcm);

    } else {
        logical->decoded_pcm.append_bytes(runtime->decoded_superframe_samples.data() + decoded_start_offset * sizeof(float) * 2, decoded_size);
    }

    if (got_decode_error) {
        LOG_WARN_ONCE("ATRAC9 decode failed; resynchronizing at the next superframe boundary");
        state->current_byte_position_in_buffer = pos_after_this_superframe;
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
        std::memset(&logical->saved_state, 0, sizeof(logical->saved_state));
    }

    logical->superframe_staging.clear();

    state->samples_generated_since_key_on += decoded_size * SCE_NGS_MAX_SYSTEM_CHANNELS;
    state->samples_generated_total += decoded_size * SCE_NGS_MAX_SYSTEM_CHANNELS;
    state->bytes_consumed_since_key_on += superframe_size;
    state->total_bytes_consumed += superframe_size;
    runtime->decoder->export_state(&logical->saved_state);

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
    if (!params->buffer_params[state->current_buffer].buffer
        || params->buffer_params[state->current_buffer].bytes_count == 0) {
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
    logical->starved_ticks = 0;

    logical->decoded_pcm.compact();

    bool is_finished = false;
    // call decode more data until we either have an error or reached end of data
    while (static_cast<int32_t>(logical->decoded_pcm.available_frames()) < data.parent->rack->system->granularity) {
        bool callback_requested_update_abort = false;
        if (!decode_more_data(kern, mem, thread_id, data, params, state, logical, runtime, callback_requested_update_abort, scheduler_lock, voice_lock)) {
            if (callback_requested_update_abort)
                return false;
            is_finished = !logical->in_underrun_wait;
            logical->in_underrun_wait = false;
            break;
        }
    }

    const uint32_t granularity = static_cast<uint32_t>(data.parent->rack->system->granularity);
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

    // Assume a live unpaused stream decoding just silence for ~15s is an abandoned stream
    constexpr bool NGS_FINISH_DEAD_STREAMS = true;
    constexpr uint32_t DEAD_STREAM_SILENT_SUPERFRAMES = 700;
    if (NGS_FINISH_DEAD_STREAMS && !is_finished && logical->diag_silent_streak >= DEAD_STREAM_SILENT_SUPERFRAMES) {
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
    logical_state_io::capture_atrac9_snapshot(logical, runtime ? runtime->decoder.get() : nullptr, out);
}

bool Atrac9Module::restore_logical_state(ModuleData &data, const std::vector<uint8_t> &in) const {
    std::unique_ptr<Atrac9LogicalState> restored;
    if (!logical_state_io::restore_atrac9(in, restored))
        return false;
    if (auto *runtime = static_cast<Atrac9RuntimeState *>(data.runtime_state.get()))
        destroy_stereo_rate_resampler(runtime->rate_resampler);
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
    if (auto *runtime = static_cast<Atrac9RuntimeState *>(data.runtime_state.get())) {
        destroy_stereo_rate_resampler(runtime->rate_resampler);
    }
    data.runtime_state.reset();
}

} // namespace ngs
