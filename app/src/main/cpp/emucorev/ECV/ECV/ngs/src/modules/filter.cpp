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

#include <ngs/modules/filter.h>
#include <ngs/modules/send_stage.h>
#include <util/log.h>

namespace ngs {

static_assert(static_cast<uint32_t>(SCE_NGS_FILTER_LOWPASS_RESONANT) == static_cast<uint32_t>(dsp::FILTER_LOWPASS_RESONANT));
static_assert(static_cast<uint32_t>(SCE_NGS_FILTER_HIGHPASS_RESONANT) == static_cast<uint32_t>(dsp::FILTER_HIGHPASS_RESONANT));
static_assert(static_cast<uint32_t>(SCE_NGS_FILTER_BANDPASS_PEAK) == static_cast<uint32_t>(dsp::FILTER_BANDPASS_PEAK));
static_assert(static_cast<uint32_t>(SCE_NGS_FILTER_BANDPASS_ZERO) == static_cast<uint32_t>(dsp::FILTER_BANDPASS_ZERO));
static_assert(static_cast<uint32_t>(SCE_NGS_FILTER_NOTCH) == static_cast<uint32_t>(dsp::FILTER_NOTCH));
static_assert(static_cast<uint32_t>(SCE_NGS_FILTER_PEAK) == static_cast<uint32_t>(dsp::FILTER_PEAK));
static_assert(static_cast<uint32_t>(SCE_NGS_FILTER_HIGHSHELF) == static_cast<uint32_t>(dsp::FILTER_HIGHSHELF));
static_assert(static_cast<uint32_t>(SCE_NGS_FILTER_LOWSHELF) == static_cast<uint32_t>(dsp::FILTER_LOWSHELF));
static_assert(static_cast<uint32_t>(SCE_NGS_FILTER_LOWPASS_ONEPOLE) == static_cast<uint32_t>(dsp::FILTER_LOWPASS_ONEPOLE));
static_assert(static_cast<uint32_t>(SCE_NGS_FILTER_HIGHPASS_ONEPOLE) == static_cast<uint32_t>(dsp::FILTER_HIGHPASS_ONEPOLE));
static_assert(static_cast<uint32_t>(SCE_NGS_FILTER_ALLPASS) == static_cast<uint32_t>(dsp::FILTER_ALLPASS));
static_assert(static_cast<uint32_t>(SCE_NGS_FILTER_LOWPASS_RESONANT_NORMALIZED) == static_cast<uint32_t>(dsp::FILTER_LOWPASS_RESONANT_NORMALIZED));

std::unique_ptr<ModuleLogicalState> FilterModule::create_logical_state() const {
    return std::make_unique<BiquadLogicalState>();
}

#include <cstring>

static uint32_t float_bits(const float v) {
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    return bits;
}

void FilterModule::on_key_on(const MemState &mem, ModuleData &data) {
    if (auto *state = static_cast<BiquadLogicalState *>(data.logical_state.get())) {
        state->reset_stage(0);
        state->invalidate_coeff_cache();
    }
}

bool FilterModule::process(KernelState &kern, const MemState &mem, const SceUID thread_id, ModuleData &data, std::unique_lock<std::recursive_mutex> &scheduler_lock, std::unique_lock<std::mutex> &voice_lock) {
    Voice *voice = data.parent;

    // Definitions with filters have 2 outputs
    voice->products[1] = voice->products[0];

    BiquadLogicalState *state = data.get_logical_state<BiquadLogicalState>();

    const SceNgsParamsDescriptor *desc = !data.is_bypassed ? data.get_parameters<SceNgsParamsDescriptor>(mem) : nullptr;
    const uint32_t desc_id = desc ? desc->id : 0;
    const double sample_rate = voice->rack->system->sample_rate;
    uint32_t param_words[5] = {};
    if (desc_id == SCE_NGS_FILTER_PARAMS_STRUCT_ID) {
        const SceNgsFilterParams *params = data.get_parameters<SceNgsFilterParams>(mem);
        param_words[0] = static_cast<uint32_t>(params->params.eFilterMode);
        param_words[1] = float_bits(params->params.fFrequency);
        param_words[2] = float_bits(params->params.fResonance);
        param_words[3] = float_bits(params->params.fGain);
    } else if (desc_id == SCE_NGS_FILTER_PARAMS_COEFF_STRUCT_ID) {
        const SceNgsFilterParamsCoEff *params = data.get_parameters<SceNgsFilterParamsCoEff>(mem);
        param_words[0] = float_bits(params->params.fB0);
        param_words[1] = float_bits(params->params.fB1);
        param_words[2] = float_bits(params->params.fB2);
        param_words[3] = float_bits(params->params.fA1);
        param_words[4] = float_bits(params->params.fA2);
    }

    if (!state->coeff_cache_valid
        || state->cached_bypassed != data.is_bypassed
        || state->cached_desc_id != desc_id
        || state->cached_sample_rate != sample_rate
        || std::memcmp(state->cached_param_words[0], param_words, sizeof(param_words)) != 0) {
        dsp::BiquadCoeffs new_coeffs;
        if (desc_id == SCE_NGS_FILTER_PARAMS_STRUCT_ID) {
            const SceNgsFilterParams *params = data.get_parameters<SceNgsFilterParams>(mem);
            new_coeffs = dsp::make_biquad(params->params.eFilterMode, params->params.fFrequency, params->params.fResonance,
                params->params.fGain, sample_rate);
        } else if (desc_id == SCE_NGS_FILTER_PARAMS_COEFF_STRUCT_ID) {
            const SceNgsFilterParamsCoEff *params = data.get_parameters<SceNgsFilterParamsCoEff>(mem);
            new_coeffs = dsp::make_biquad_from_coeffs(params->params.fB0, params->params.fB1, params->params.fB2,
                params->params.fA1, params->params.fA2);
        }
        state->cached_bypassed = data.is_bypassed;
        state->cached_desc_id = desc_id;
        state->cached_sample_rate = sample_rate;
        std::memcpy(state->cached_param_words[0], param_words, sizeof(param_words));
        state->cached_coeffs[0] = new_coeffs;
        state->coeff_cache_valid = true;
    }

    const dsp::BiquadCoeffs &coeffs = state->cached_coeffs[0];
    // a stage that is switched off must not replay stale history when it is enabled again
    if (!coeffs.active)
        state->reset_stage(0);

    // PROVISIONAL topology: see run_send_stage. Each filter module is one send output.
    const ModuleOrdinal ordinal = module_ordinal(data, *state, module_id());
    const uint32_t channels = voice->rack->channels_per_voice == 1 ? 1 : 2;
    run_send_stage(data, module_id(), 0, ordinal.index, ordinal.count, !coeffs.active, [&](const float *in, float *out, const uint32_t frames) {
        dsp::biquad_process(coeffs, state->stage[0], channels, in, out, frames);
    });

    return false;
}
} // namespace ngs
