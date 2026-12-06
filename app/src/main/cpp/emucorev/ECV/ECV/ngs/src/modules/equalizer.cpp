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

#include <ngs/modules/equalizer.h>
#include <ngs/modules/send_stage.h>
#include <util/log.h>

namespace ngs {

static_assert(SCE_NGS_MAX_EQ_FILTERS == max_biquad_stages);

std::unique_ptr<ModuleLogicalState> EqualizerModule::create_logical_state() const {
    return std::make_unique<BiquadLogicalState>();
}

#include <cstring>

static uint32_t float_bits(const float v) {
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    return bits;
}

void EqualizerModule::on_key_on(const MemState &mem, ModuleData &data) {
    if (auto *state = static_cast<BiquadLogicalState *>(data.logical_state.get())) {
        for (uint32_t i = 0; i < max_biquad_stages; i++)
            state->reset_stage(i);
        state->invalidate_coeff_cache();
    }
}

bool EqualizerModule::process(KernelState &kern, const MemState &mem, const SceUID thread_id, ModuleData &data, std::unique_lock<std::recursive_mutex> &scheduler_lock, std::unique_lock<std::mutex> &voice_lock) {
    Voice *voice = data.parent;
    BiquadLogicalState *state = data.get_logical_state<BiquadLogicalState>();

    const SceNgsParamsDescriptor *desc = !data.is_bypassed ? data.get_parameters<SceNgsParamsDescriptor>(mem) : nullptr;
    const uint32_t desc_id = desc ? desc->id : 0;
    const double sample_rate = voice->rack->system->sample_rate;
    uint32_t param_words[max_biquad_stages][5] = {};
    if (desc_id == SCE_NGS_PARAM_EQ_STRUCT_ID) {
        const SceNgsParamEqParams *params = data.get_parameters<SceNgsParamEqParams>(mem);
        for (uint32_t i = 0; i < max_biquad_stages; i++) {
            const SceNgsParamFilter &f = params->filter[i];
            param_words[i][0] = static_cast<uint32_t>(f.eFilterMode);
            param_words[i][1] = float_bits(f.fFrequency);
            param_words[i][2] = float_bits(f.fResonance);
            param_words[i][3] = float_bits(f.fGain);
        }
    } else if (desc_id == SCE_NGS_PARAM_EQ_COEFF_STRUCT_ID) {
        const SceNgsParamEqParamsCoEff *params = data.get_parameters<SceNgsParamEqParamsCoEff>(mem);
        for (uint32_t i = 0; i < max_biquad_stages; i++) {
            const SceNgsParamCoEff &c = params->filterCoEff[i];
            param_words[i][0] = float_bits(c.fB0);
            param_words[i][1] = float_bits(c.fB1);
            param_words[i][2] = float_bits(c.fB2);
            param_words[i][3] = float_bits(c.fA1);
            param_words[i][4] = float_bits(c.fA2);
        }
    }

    if (!state->coeff_cache_valid
        || state->cached_bypassed != data.is_bypassed
        || state->cached_desc_id != desc_id
        || state->cached_sample_rate != sample_rate
        || std::memcmp(state->cached_param_words, param_words, sizeof(param_words)) != 0) {
        bool any_active = false;
        for (uint32_t i = 0; i < max_biquad_stages; i++) {
            dsp::BiquadCoeffs new_coeff;
            if (desc_id == SCE_NGS_PARAM_EQ_STRUCT_ID) {
                const SceNgsParamEqParams *params = data.get_parameters<SceNgsParamEqParams>(mem);
                const SceNgsParamFilter &f = params->filter[i];
                new_coeff = dsp::make_biquad(f.eFilterMode, f.fFrequency, f.fResonance, f.fGain, sample_rate);
            } else if (desc_id == SCE_NGS_PARAM_EQ_COEFF_STRUCT_ID) {
                const SceNgsParamEqParamsCoEff *params = data.get_parameters<SceNgsParamEqParamsCoEff>(mem);
                const SceNgsParamCoEff &c = params->filterCoEff[i];
                new_coeff = dsp::make_biquad_from_coeffs(c.fB0, c.fB1, c.fB2, c.fA1, c.fA2);
            }
            state->cached_coeffs[i] = new_coeff;
            if (new_coeff.active)
                any_active = true;
        }
        state->cached_bypassed = data.is_bypassed;
        state->cached_desc_id = desc_id;
        state->cached_sample_rate = sample_rate;
        std::memcpy(state->cached_param_words, param_words, sizeof(param_words));
        state->cached_any_stage_active = any_active;
        state->coeff_cache_valid = true;
    }

    const dsp::BiquadCoeffs (&coeffs)[max_biquad_stages] = state->cached_coeffs;
    const bool any_stage_active = state->cached_any_stage_active;
    for (uint32_t i = 0; i < max_biquad_stages; i++) {
        if (!coeffs[i].active)
            state->reset_stage(i);
    }

    const uint32_t channels = voice->rack->channels_per_voice == 1 ? 1 : 2;
    const ModuleOrdinal ordinal = module_ordinal(data, *state, module_id());

    // PROVISIONAL topology: with several equalizers in a voice the first one is an
    // insert on the main signal and the following ones are one send output each
    // (normal-player / ATRAC9 voices: 1 insert + 4 sends). A lone equalizer is an insert.
    if (ordinal.count >= 2 && ordinal.index >= 1) {
        run_send_stage(data, module_id(), 1, ordinal.index - 1, ordinal.count - 1, !any_stage_active, [&](const float *in, float *out, const uint32_t frames) {
            dsp::biquad_process_stages(coeffs, state->stage, max_biquad_stages, channels, in, out, frames);
        });
        return false;
    }

    float *signal = reinterpret_cast<float *>(voice->products[0].data);
    if (signal && any_stage_active) {
        const uint32_t frames = static_cast<uint32_t>(voice->rack->system->granularity);
        dsp::biquad_process_stages(coeffs, state->stage, max_biquad_stages, channels, signal, signal, frames);
    }

    // Definitions with equalizers can have up to 4 outputs; the send stages replace these
    voice->products[1] = voice->products[0];
    voice->products[2] = voice->products[0];
    voice->products[3] = voice->products[0];

    return false;
}
} // namespace ngs
