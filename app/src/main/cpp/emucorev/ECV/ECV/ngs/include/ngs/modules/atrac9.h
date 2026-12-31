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

#pragma once

#include <ngs/rate_converter.h>
#include <ngs/system.h>
#include <ngs/types.h>

#include <codec/state.h>

enum {
    SCE_NGS_AT9_END_OF_DATA = 0,
    SCE_NGS_AT9_SWAPPED_BUFFER = 1,
    SCE_NGS_AT9_HEADER_ERROR = 2,
    SCE_NGS_AT9_DECODE_ERROR = 3,
    SCE_NGS_AT9_LOOPED_BUFFER = 4
};

struct SceNgsAT9BufferParams {
    const Ptr<void> buffer;
    SceInt32 bytes_count;
    SceInt16 loop_count;
    SceInt16 next_buffer_index;
    SceInt16 samples_discard_start_off;
    SceInt16 samples_discard_end_off;
};

#define SCE_NGS_AT9_MAX_BUFFER_PARAMS 4
#define SCE_NGS_AT9_MAX_PCM_CHANNELS 2

struct SceNgsAT9Params {
    SceNgsParamsDescriptor descriptor;
    SceNgsAT9BufferParams buffer_params[SCE_NGS_AT9_MAX_BUFFER_PARAMS];
    SceFloat32 playback_frequency;
    SceFloat32 playback_scalar;
    SceInt32 lead_in_samples;
    SceInt32 limit_number_of_samples_played;
    SceInt8 channels;
    SceInt8 channel_map[SCE_NGS_AT9_MAX_PCM_CHANNELS];
    SceInt8 reserved;
    SceInt32 config_data;
};

struct SceNgsAT9States {
    SceInt32 current_byte_position_in_buffer = 0;
    SceInt32 current_buffer = 0;
    SceInt32 samples_generated_since_key_on = 0;
    SceInt32 bytes_consumed_since_key_on = 0;
    SceInt32 samples_generated_total = 0;
    SceInt32 total_bytes_consumed = 0;
};

namespace ngs {

struct Atrac9LogicalState : public ModuleLogicalState {
    PCMFrameQueue decoded_pcm;
    RateConverter rate_converter;
    std::vector<uint8_t> superframe_staging;
    // Reserved slots retain the historical save-state layout.
    uint32_t diag_superframes = 0;
    // Still used by silence recovery; keep its serialized name and position.
    uint32_t diag_silent_streak = 0;
    bool diag_reported_silent = false;
    bool diag_reported_onset = false;
    bool heal_done_this_episode = false;
    // last 16 superframe records
    struct DiagSf {
        uint32_t index;
        int32_t pos;
        int32_t buf;
        uint8_t staged;
        uint64_t head;
        float peak;
    };
    DiagSf diag_ring[16] = {};
    uint32_t diag_ring_next = 0;
    // INTERNAL
    int8_t current_loop_count = 0;
    // tracks which config the saved decoder history belongs to
    uint32_t decoder_config = 0;
    // preserve the decoder's MDCT history so the runtime decoder can be rebuilt
    Atrac9DecoderSavedState saved_state{};
    int8_t starved_ticks = 0;
    bool in_underrun_wait = false;
    // the game was told of the end of the chain; the voice ends once the frames that are left have been played
    bool chain_ended = false;
};

struct Atrac9RuntimeState : public ModuleRuntimeState {
    std::unique_ptr<Atrac9DecoderState> decoder;
    std::vector<uint8_t> decoded_superframe_samples;
    std::vector<uint8_t> temporary_bytes;
    bool decoder_synced = false;
    // the decoder has gone on since Atrac9LogicalState::saved_state: its history is taken when somebody saves
    bool decoder_ahead = false;
};

class Atrac9Module : public Module {
private:
    static SwrContext *swr_mono_to_stereo;
    static SwrContext *swr_stereo;

    enum class BufferEnd {
        GoesOn,
        LastOne,
        Aborted // the game released the voice in its callback: nothing of it may be touched any more
    };
    BufferEnd end_of_buffer(KernelState &kern, const MemState &mem, const SceUID thread_id, ModuleData &data, const SceNgsAT9Params *params, SceNgsAT9States *state, Atrac9LogicalState *logical, Atrac9RuntimeState *runtime, std::unique_lock<std::recursive_mutex> &scheduler_lock, std::unique_lock<std::mutex> &voice_lock);

    // decodes the next frame (a whole superframe if it lies in two buffers)
    // return false if data could not be decoded (error or no more data available)
    bool decode_more_data(KernelState &kern, const MemState &mem, const SceUID thread_id, ModuleData &data, const SceNgsAT9Params *params, SceNgsAT9States *state, Atrac9LogicalState *logical, Atrac9RuntimeState *runtime, bool &callback_requested_update_abort, std::unique_lock<std::recursive_mutex> &scheduler_lock, std::unique_lock<std::mutex> &voice_lock);

public:
    bool process(KernelState &kern, const MemState &mem, const SceUID thread_id, ModuleData &data, std::unique_lock<std::recursive_mutex> &scheduler_lock, std::unique_lock<std::mutex> &voice_lock) override;
    uint32_t module_id() const override { return 0x5CAA; }
    uint32_t get_guest_state_size() const override { return sizeof(SceNgsAT9States); }
    std::unique_ptr<ModuleLogicalState> create_logical_state() const override;
    std::unique_ptr<ModuleRuntimeState> create_runtime_state() const override;
    void on_state_change(const MemState &mem, ModuleData &v, const VoiceState previous) override;
    void cleanup_voice_state(ModuleData &data) override;
    void capture_logical_state(const ModuleData &data, std::vector<uint8_t> &out) const override;
    bool restore_logical_state(ModuleData &data, const std::vector<uint8_t> &in) const override;
    static void free_swr_contexts();

    static constexpr uint32_t get_max_parameter_size() {
        return sizeof(SceNgsAT9Params);
    }
    uint32_t get_buffer_parameter_size() const override {
        return get_max_parameter_size();
    }
};

} // namespace ngs
