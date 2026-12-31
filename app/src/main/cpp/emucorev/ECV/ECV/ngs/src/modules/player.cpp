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

#include <ngs/modules/buffer_chain.h>
#include <ngs/modules/player.h>
#include <ngs/modules/logical_state_io.h>
#include <util/log.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ngs {

// The number of a buffer comes from the guest; anything but one of the four means "none", like -1.
static int32_t existing_buffer(const int32_t index) {
    return index >= 0 && index < SCE_NGS_PLAYER_MAX_BUFFERS ? index : -1;
}

std::unique_ptr<ModuleLogicalState> PlayerModule::create_logical_state() const {
    return std::make_unique<PlayerLogicalState>();
}

std::unique_ptr<ModuleRuntimeState> PlayerModule::create_runtime_state() const {
    return std::make_unique<PlayerRuntimeState>();
}

void PlayerModule::on_state_change(const MemState &mem, ModuleData &data, const VoiceState previous) {
    SceNgsPlayerStates *state = data.get_state<SceNgsPlayerStates>();
    PlayerLogicalState *logical = data.get_logical_state<PlayerLogicalState>();
    SceNgsPlayerParams *params = data.get_parameters<SceNgsPlayerParams>(mem);

    if (data.parent->state == VOICE_STATE_ACTIVE && previous == VOICE_STATE_AVAILABLE) {
        state->samples_generated_since_key_on = 0;
        state->bytes_consumed_since_key_on = 0;
        state->current_buffer = existing_buffer(params->start_buffer);
        state->current_byte_position_in_buffer = params->start_bytes;
        logical->current_loop_count = 0;
        logical->decoded_pcm.clear();
        logical->rate_converter.reset();
        logical->adpcm_buffer.clear();
        logical->requested_initial_buffer = false;
        logical->starved_ticks = 0;

        std::memset(&logical->adpcm_history, 0, sizeof(logical->adpcm_history));
    } else if (data.parent->is_keyed_off && data.parent->state == VOICE_STATE_AVAILABLE) {
        state->current_buffer = existing_buffer(params->start_buffer);
        state->current_byte_position_in_buffer = params->start_bytes;
        logical->current_loop_count = 0;
        logical->rate_converter.reset();
    }
}

void PlayerModule::on_param_change(const MemState &mem, ModuleData &data) {
    const SceNgsPlayerParams *old_params = reinterpret_cast<SceNgsPlayerParams *>(data.last_info.data());
    SceNgsPlayerParams *new_params = static_cast<SceNgsPlayerParams *>(data.info.data.get(mem));

    // check for invalid playback values
    const auto is_invalid_playback_value = [](const float playback_value, const float max_value) {
        return std::isnan(playback_value) || (playback_value < 0.f) || (playback_value > max_value);
    };

    if (is_invalid_playback_value(new_params->playback_scalar, 10.f)) {
        new_params->playback_scalar = old_params->playback_scalar;
        LOG_ERROR_ONCE("Invalid playback rate scaling.");
        if (is_invalid_playback_value(new_params->playback_scalar, 10.f)) {
            new_params->playback_scalar = 1.0;
        }
    }

    if (is_invalid_playback_value(new_params->playback_frequency, 192000.f)) {
        new_params->playback_frequency = old_params->playback_frequency;
        LOG_ERROR_ONCE("Invalid playback frequency.");
        if (is_invalid_playback_value(new_params->playback_frequency, 192000.f)) {
            new_params->playback_frequency = 48000.f;
        }
    }

    // Another pitch is only another step for the frames that follow (RateConverter): neither the decoder nor the converter starts anew.
}

void PlayerModule::set_default_preset(const MemState &mem, ModuleData &data) {
    SceNgsPlayerStates *state = data.get_state<SceNgsPlayerStates>();
    PlayerLogicalState *logical = data.get_logical_state<PlayerLogicalState>();

    LOG_WARN_ONCE("Player reset state");
    *state = {};
    *logical = {};
}

bool PlayerModule::process(KernelState &kern, const MemState &mem, const SceUID thread_id, ModuleData &data, std::unique_lock<std::recursive_mutex> &scheduler_lock, std::unique_lock<std::mutex> &voice_lock) {
    SceNgsPlayerParams *params = data.get_parameters<SceNgsPlayerParams>(mem);
    SceNgsPlayerStates *state = data.get_state<SceNgsPlayerStates>();
    PlayerLogicalState *logical = data.get_logical_state<PlayerLogicalState>();
    PlayerRuntimeState *runtime = data.get_runtime_state<PlayerRuntimeState>();
    bool finished = false;
    bool callback_requested_update_abort = false;

    const int32_t sample_rate = data.parent->rack->system->sample_rate;
    const int32_t granularity = data.parent->rack->system->granularity;

    // The firmware default player parameters ("None initialized state.") leave channels at -1 until the
    // game sets them; keep decoding a voice that never did as stereo instead of with a negative count.
    // More than two channels do not exist either (the decoder keeps a history of two).
    if (params->channels <= 0 || params->channels > 2) {
        params->channels = 2;
    }

    // If decoder hasn't been initialized
    if (!runtime->decoder) {
        // Create decoder specifying the desired destination sample rate
        runtime->decoder = std::make_unique<PCMDecoderState>(static_cast<float>(sample_rate));
    }

    logical->decoded_pcm.compact();

    const auto prefer_live_params_before_first_consume = [&]() {
        if (!(data.flags & ModuleData::PARAMS_LOCK) || state->bytes_consumed_since_key_on != 0)
            return;
        SceNgsPlayerParams *live = data.info.data.cast<SceNgsPlayerParams>().get(mem);
        if (!live)
            return;
        const int buf = state->current_buffer;
        if (buf < 0 || buf >= SCE_NGS_PLAYER_MAX_BUFFERS)
            return;
        const auto &snapshot = params->buffer_params[buf];
        const auto &live_buf = live->buffer_params[buf];
        if ((!snapshot.buffer || snapshot.bytes_count <= 0) && live_buf.buffer && live_buf.bytes_count > 0)
            params = live;
    };

    const auto request_initial_buffer = [&]() {
        if (state->bytes_consumed_since_key_on != 0 || logical->requested_initial_buffer)
            return false;
        logical->requested_initial_buffer = true;
        const int buf = state->current_buffer;
        const uint32_t buf_addr = (buf >= 0 && buf < SCE_NGS_PLAYER_MAX_BUFFERS)
            ? params->buffer_params[buf].buffer.address()
            : 0;

        if (!data.callback || !buf_addr)
            return false;
        voice_lock.unlock();
        scheduler_lock.unlock();
        callback_requested_update_abort = data.invoke_callback(kern, mem, thread_id, SCE_NGS_PLAYER_SWAPPED_BUFFER, buf, buf_addr);
        if (callback_requested_update_abort)
            return false;
        scheduler_lock.lock();
        voice_lock.lock();
        params = data.get_parameters<SceNgsPlayerParams>(mem);
        prefer_live_params_before_first_consume();
        return true;
    };

    prefer_live_params_before_first_consume();

    constexpr int8_t max_starved_ticks = 16;

    RateConverter &converter = logical->rate_converter;
    // the parameters may be others after every callback
    const auto current_step = [&]() { return RateConverter::step_of(params->playback_frequency, params->playback_scalar, sample_rate); };

    enum class BufferEnd {
        GoesOn,
        LastOne,
        Aborted // the game released the voice in its callback: nothing of it may be touched any more
    };
    // A buffer has been read to its end: it is repeated, the next one follows, or that was the end of the chain. The game is told.
    const auto end_of_buffer = [&]() {
        const int32_t prev_index = state->current_buffer;
        const auto &ended = params->buffer_params[prev_index];
        state->current_byte_position_in_buffer = 0;
        logical->current_loop_count++;

        voice_lock.unlock();
        scheduler_lock.unlock();

        BufferEnd then = BufferEnd::GoesOn;
        bool aborted = false;
        if (ended.loop_count != -1 && logical->current_loop_count > ended.loop_count) {
            const int32_t next_index = ended.next_buffer_index;
            logical->current_loop_count = 0;

            if (next_index < 0 || next_index >= SCE_NGS_PLAYER_MAX_BUFFERS) {
                // End of the chain. The reported state keeps naming the last buffer: streamers (Wwise in
                // Batman: Arkham Origins Blackgate) read current_buffer back with sceNgsVoiceGetStateData and
                // walk their buffer ring until they reach it, so an index outside the ring (-1) makes that
                // walk spin forever.
                then = BufferEnd::LastOne;
                aborted = data.invoke_callback(kern, mem, thread_id, SCE_NGS_PLAYER_END_OF_DATA, 0, 0);
            } else {
                state->current_buffer = next_index;
                aborted = data.invoke_callback(kern, mem, thread_id, SCE_NGS_PLAYER_SWAPPED_BUFFER, prev_index,
                    params->buffer_params[next_index].buffer.address());
            }
        } else {
            aborted = data.invoke_callback(kern, mem, thread_id, SCE_NGS_PLAYER_LOOPED_BUFFER, logical->current_loop_count, ended.buffer.address());
        }
        if (aborted)
            return BufferEnd::Aborted;

        scheduler_lock.lock();
        voice_lock.lock();
        params = data.get_parameters<SceNgsPlayerParams>(mem);
        // the callback may have given a new block of parameters whose channel count was never set
        if (params->channels <= 0 || params->channels > 2)
            params->channels = 2;
        return then;
    };

    while (static_cast<int>(logical->decoded_pcm.available_frames()) < granularity) {
        const uint32_t missing_frames = granularity - logical->decoded_pcm.available_frames();
        const uint32_t step = current_step();
        const bool converts = converter.converts(step);
        if (converts && converter.take(missing_frames, step, logical->decoded_pcm.samples) != 0)
            continue;

        if (state->bytes_consumed_since_key_on == 0) {
            const int32_t begin = begin_behind_empty_buffer(params->buffer_params, SCE_NGS_PLAYER_MAX_BUFFERS, state->current_buffer);
            if (begin != -1) {
                const int32_t empty = state->current_buffer;
                state->current_buffer = begin;
                state->current_byte_position_in_buffer = 0;
                logical->current_loop_count = 0;
                voice_lock.unlock();
                scheduler_lock.unlock();
                if (data.invoke_callback(kern, mem, thread_id, SCE_NGS_PLAYER_SWAPPED_BUFFER, empty, params->buffer_params[begin].buffer.address()))
                    return false;
                scheduler_lock.lock();
                voice_lock.lock();
                params = data.get_parameters<SceNgsPlayerParams>(mem);
                if (params->channels <= 0 || params->channels > 2)
                    params->channels = 2;
                continue;
            }
        }

        if ((state->current_buffer == -1)
            || !params->buffer_params[state->current_buffer].buffer
            || (params->buffer_params[state->current_buffer].bytes_count == 0)) {
            if (state->bytes_consumed_since_key_on == 0) {
                const bool initial_buffer_requested = request_initial_buffer();
                if (callback_requested_update_abort)
                    return false;
                if (initial_buffer_requested && state->current_buffer != -1
                    && params->buffer_params[state->current_buffer].buffer
                    && params->buffer_params[state->current_buffer].bytes_count > 0)
                    continue;
                break; // wait for the next tick — do NOT finish/key off
            }
            if (state->current_buffer != -1 && logical->starved_ticks < max_starved_ticks) {
                logical->starved_ticks++;
                LOG_WARN_ONCE("NGS player: stream underrun mid-voice, waiting for the game to publish the next buffer (was previously treated as end-of-stream)");
                break;
            }
            if (state->current_buffer != -1) {
                voice_lock.unlock();
                scheduler_lock.unlock();
                if (data.invoke_callback(kern, mem, thread_id, SCE_NGS_PLAYER_END_OF_DATA, 0, 0))
                    return false;
                scheduler_lock.lock();
                voice_lock.lock();
            }
            finished = true;
            break;
        } else if (state->current_byte_position_in_buffer >= params->buffer_params[state->current_buffer].bytes_count) {
            const BufferEnd then = end_of_buffer();
            if (then == BufferEnd::Aborted)
                return false;
            if (then == BufferEnd::LastOne) {
                finished = true;
                break;
            }
            continue;
        }

        logical->starved_ticks = 0;

        runtime->decoder->source_channels = params->channels;
        runtime->decoder->channel_map = channel_map_of(params->channel_map[0], params->channel_map[1], params->channels);
        runtime->decoder->source_frequency = params->playback_frequency;
        // Enable ADPCM mode on the decoder if needed, and restore state
        runtime->decoder->he_adpcm = (params->type == ParameterAudioTypeADPCM); // the firmware default type is -1 (not set): PCM
        if (runtime->decoder->he_adpcm) {
            std::copy_n(logical->adpcm_history, runtime->decoder->source_channels, runtime->decoder->adpcm_history);
        }

        auto *input = params->buffer_params[state->current_buffer].buffer.cast<uint8_t>().get(mem);

        DecoderSize samples_count;
        // we need to know how many samples (not bytes!) we need to send (just enough for the system granularity)
        const uint32_t samples_needed = converts ? converter.input_for(missing_frames, step) : missing_frames;

        // Convert samples count to actual bytes count that we need
        uint32_t bytes_to_send;
        if (runtime->decoder->he_adpcm) {
            bytes_to_send = (samples_needed + 27) / 28 * params->channels * 16;
        } else {
            bytes_to_send = samples_needed * params->channels * sizeof(int16_t);
        }

        // makes the value 4 bits aligned so we have no issue with decoding, adpcm or not and whether the sound is mono or stereo
        bytes_to_send = std::min<uint32_t>(bytes_to_send, params->buffer_params[state->current_buffer].bytes_count - state->current_byte_position_in_buffer);

        const uint8_t *chunk = input + state->current_byte_position_in_buffer;
        bool decoded_new_audio = true;
        uint32_t consumed_bytes = bytes_to_send;

        // Playback rate scaling goes through the rate converter; without it the decoded frames go straight to the queue
        const auto decode = [&](const uint8_t *bytes, const uint32_t byte_count) {
            if (converts)
                runtime->decoder->send(bytes, byte_count);
            else
                runtime->decoder->send_append(bytes, byte_count, logical->decoded_pcm.samples);
        };

        if (runtime->decoder->he_adpcm) {
            const uint32_t carried_bytes = static_cast<uint32_t>(logical->adpcm_buffer.size());
            const auto init_bytes_to_send = bytes_to_send;
            const uint32_t frame_size = 0x10 * params->channels;
            // We may have a partial HE-ADPCM frame carried over from the previous chunk,
            // so combine staged bytes with the current input before deciding how much is decodable.
            const auto combined_bytes = carried_bytes + bytes_to_send;
            const uint32_t full_frames = combined_bytes / frame_size;
            const uint32_t bytes_to_send_adpcm = full_frames * frame_size;
            const uint32_t chunk_bytes_needed = (bytes_to_send_adpcm > carried_bytes) ? (bytes_to_send_adpcm - carried_bytes) : 0;

            // HE-ADPCM requires full frames (0x10 bytes per channel).
            // We accumulate leftover bytes from previous chunks until we have enough to form one or more complete frames, then send them in a single block.
            decoded_new_audio = (bytes_to_send_adpcm != 0);
            if (carried_bytes == 0) {
                // Case 1: No leftover -> frames can be sent directly from the input chunk
                if (decoded_new_audio) {
                    decode(chunk, bytes_to_send_adpcm);
                }
            } else {
                // Case 2: We have leftover -> complete the partial frame first
                const size_t old_size = logical->adpcm_buffer.size();
                logical->adpcm_buffer.resize(old_size + init_bytes_to_send);
                std::memcpy(logical->adpcm_buffer.data() + old_size, chunk, init_bytes_to_send);

                if (decoded_new_audio) {
                    decode(logical->adpcm_buffer.data(), bytes_to_send_adpcm);
                }
            }

            // Compute leftover bytes that do not form a complete frame (typically end-of-buffer)
            const uint32_t leftover_bytes = combined_bytes - bytes_to_send_adpcm;
            logical->adpcm_buffer.resize(combined_bytes);
            if (leftover_bytes > 0) {
                if (carried_bytes == 0) {
                    std::memcpy(logical->adpcm_buffer.data(), chunk + chunk_bytes_needed, leftover_bytes);
                } else if (bytes_to_send_adpcm > 0) {
                    // Keep only the undecoded tail so the next iteration can complete the frame
                    std::memmove(logical->adpcm_buffer.data(), logical->adpcm_buffer.data() + bytes_to_send_adpcm, leftover_bytes);
                }
            }
            logical->adpcm_buffer.resize(leftover_bytes);

            consumed_bytes = init_bytes_to_send;
        } else {
            decode(chunk, bytes_to_send);
        }

        state->current_byte_position_in_buffer += consumed_bytes;
        state->bytes_consumed_since_key_on += consumed_bytes;
        state->total_bytes_consumed += consumed_bytes;
        // save he_adpcm state
        if (runtime->decoder->he_adpcm && decoded_new_audio) {
            std::copy_n(runtime->decoder->adpcm_history, runtime->decoder->source_channels, logical->adpcm_history);
        }

        if (!decoded_new_audio) {
            continue;
        }

        if (converts) {
            runtime->decoder->receive(nullptr, &samples_count);
            runtime->decoded_chunk.resize(static_cast<size_t>(samples_count.samples) * sizeof(float) * 2);
            runtime->decoder->receive(runtime->decoded_chunk.data(), nullptr);

            converter.feed(reinterpret_cast<const float *>(runtime->decoded_chunk.data()), samples_count.samples);
        } else if (!logical->decoded_pcm.samples.empty()) {
            converter.passed_by(logical->decoded_pcm.samples.data() + logical->decoded_pcm.samples.size() - 2);
        }
    }

    if (finished && static_cast<int>(logical->decoded_pcm.available_frames()) < granularity)
        converter.finish(granularity - logical->decoded_pcm.available_frames(), current_step(), logical->decoded_pcm.samples);

    const uint32_t available_samples = logical->decoded_pcm.available_frames();
    const uint32_t samples_to_be_passed = std::min<uint32_t>(available_samples, granularity);

    if (available_samples >= static_cast<uint32_t>(granularity)) {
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
    // The console counts what it has played by the channels of the voice, not by those of the sound (twin61, twin63): a game that
    // follows its music by this number would see a sound of one channel go at half its speed. The last update counts as a whole one.
    const uint32_t samples_counted = (finished && samples_to_be_passed != 0 ? granularity : samples_to_be_passed)
        * (data.parent->rack->channels_per_voice == 1 ? 1 : 2);
    state->samples_generated_since_key_on += samples_counted;
    state->samples_generated_total += samples_counted;

    // The console tells of the end of a buffer in the update that plays its last sample, not in the next one (twin57, twin61),
    // which leaves the game one update more to fill what follows. The rate converter reads ahead and has told of it already.
    if (!finished && available_samples == static_cast<uint32_t>(granularity) && !converter.converts(current_step())
        && state->current_buffer >= 0 && state->current_buffer < SCE_NGS_PLAYER_MAX_BUFFERS) {
        const auto &played = params->buffer_params[state->current_buffer];
        if (played.buffer && played.bytes_count > 0 && state->current_byte_position_in_buffer >= played.bytes_count) {
            const BufferEnd then = end_of_buffer();
            if (then == BufferEnd::Aborted)
                return false;
            finished = then == BufferEnd::LastOne;
        }
    }

    return finished;
}

void PlayerModule::cleanup_voice_state(ModuleData &data) {
    data.runtime_state.reset();
}

void PlayerModule::capture_logical_state(const ModuleData &data, std::vector<uint8_t> &out) const {
    logical_state_io::capture_player(static_cast<const PlayerLogicalState *>(data.logical_state.get()), out);
}

bool PlayerModule::restore_logical_state(ModuleData &data, const std::vector<uint8_t> &in) const {
    std::unique_ptr<PlayerLogicalState> restored;
    if (!logical_state_io::restore_player(in, restored))
        return false;
    data.runtime_state.reset();
    data.logical_state = std::move(restored);
    return true;
}

} // namespace ngs
