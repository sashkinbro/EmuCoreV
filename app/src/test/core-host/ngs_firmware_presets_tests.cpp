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

// Host tests for the firmware NGS module default parameters (ngs/src/firmware_presets.cpp): every
// block must be the module's own parameter struct (descriptor id and size), fit the parameter buffer
// the emulator allocates for that module, and keep the values recovered from ngs.skprx.
#include <ngs/firmware_presets.h>
#include <ngs/modules/atrac9.h>
#include <ngs/modules/compressor.h>
#include <ngs/modules/delay.h>
#include <ngs/modules/distortion.h>
#include <ngs/modules/envelope.h>
#include <ngs/modules/equalizer.h>
#include <ngs/modules/filter.h>
#include <ngs/modules/generator.h>
#include <ngs/modules/mixer.h>
#include <ngs/modules/pauser.h>
#include <ngs/modules/pitchshift.h>
#include <ngs/modules/player.h>
#include <ngs/modules/reverb.h>

#include <gtest/gtest.h>

#include <cstring>
#include <utility>

namespace {

struct ModuleCase {
    uint32_t module_id;
    uint32_t buffer_size;
};

const ModuleCase kModules[] = {
    { 0x5CE1, ngs::CompressorModule::get_max_parameter_size() },
    { 0x5CE2, ngs::DistortionModule::get_max_parameter_size() },
    { 0x5CE3, ngs::EnvelopeModule::get_max_parameter_size() },
    { 0x5CE4, ngs::FilterModule::get_max_parameter_size() },
    { 0x5CE5, ngs::PauserModule::get_max_parameter_size() },
    { 0x5CE6, ngs::PlayerModule::get_max_parameter_size() },
    { 0x5CE7, ngs::ReverbModule::get_max_parameter_size() },
    { 0x5CE8, ngs::GeneratorModule::get_max_parameter_size() },
    { 0x5CE9, ngs::MixerModule::get_max_parameter_size() },
    { 0x5CEA, ngs::PitchShiftModule::get_max_parameter_size() },
    { 0x5CEB, ngs::DelayModule::get_max_parameter_size() },
    { 0x5CEC, ngs::EqualizerModule::get_max_parameter_size() },
    { 0x5CAA, ngs::Atrac9Module::get_max_parameter_size() },
};

TEST(NgsFirmwarePresets, EveryBlockIsTheModuleParamStructAndFitsItsBuffer) {
    for (const auto &m : kModules) {
        SCOPED_TRACE(m.module_id);
        const ngs::FirmwarePreset *preset = ngs::firmware_default_module_preset(m.module_id);
        ASSERT_NE(preset, nullptr);
        EXPECT_EQ(preset->data[0], 0x01010000u | m.module_id); // SceNgsParamsDescriptor.id
        EXPECT_EQ(preset->data[1], preset->size); // SceNgsParamsDescriptor.size
        EXPECT_LE(preset->size, m.buffer_size);
    }
}

TEST(NgsFirmwarePresets, EveryListedPresetBelongsToItsModule) {
    // firmware preset counts per module (sceNgsModuleGetNumPresets)
    const std::pair<uint32_t, uint32_t> counts[] = { { 0x5CE0, 0 }, { 0x5CE1, 1 }, { 0x5CE2, 1 }, { 0x5CE3, 1 }, { 0x5CE4, 2 },
        { 0x5CE5, 1 }, { 0x5CE6, 1 }, { 0x5CE7, 30 }, { 0x5CE8, 1 }, { 0x5CE9, 1 }, { 0x5CEA, 1 }, { 0x5CEB, 6 }, { 0x5CEC, 2 },
        { 0x5CED, 0 }, { 0x5CAA, 1 } };
    for (const auto &[module_id, count] : counts) {
        SCOPED_TRACE(module_id);
        const ngs::FirmwareModulePresets *module = ngs::firmware_module_presets(module_id);
        ASSERT_NE(module, nullptr);
        ASSERT_EQ(module->count, count);
        for (uint32_t i = 0; i < module->count; i++) {
            const ngs::FirmwarePreset &preset = module->presets[i];
            EXPECT_NE(preset.name, nullptr);
            EXPECT_EQ(preset.data[0], 0x01010000u | module_id);
            EXPECT_EQ(preset.data[1], preset.size);
        }
    }
    EXPECT_STREQ(ngs::firmware_module_presets(0x5CE7)->presets[0].name, "default");
}

TEST(NgsFirmwarePresets, DefaultVoicePresetBypassesEffectsOfSourceVoices) {
    using ngs::BussType;
    for (const BussType six : { BussType::BUSS_SIMPLE, BussType::BUSS_SIMPLE_ATRAC9, BussType::BUSS_SCREAM, BussType::BUSS_SCREAM_ATRAC9 }) {
        const ngs::FirmwareVoicePreset *preset = ngs::firmware_default_voice_preset(six);
        ASSERT_NE(preset, nullptr);
        EXPECT_STREQ(preset->name, "Basic Playback");
        ASSERT_EQ(preset->bypassed_count, 5u); // every module but the source (0)
        for (uint32_t i = 0; i < preset->bypassed_count; i++)
            EXPECT_EQ(preset->bypassed_modules[i], i + 1);
    }
    for (const BussType ten : { BussType::BUSS_ATRAC9, BussType::BUSS_NORMAL_PLAYER }) {
        const ngs::FirmwareVoicePreset *preset = ngs::firmware_default_voice_preset(ten);
        ASSERT_NE(preset, nullptr);
        ASSERT_EQ(preset->bypassed_count, 8u); // the source (0) and the mixer (2) keep running
        for (uint32_t i = 0; i < preset->bypassed_count; i++) {
            EXPECT_NE(preset->bypassed_modules[i], 0u);
            EXPECT_NE(preset->bypassed_modules[i], 2u);
        }
    }
    EXPECT_EQ(ngs::firmware_default_voice_preset(BussType::BUSS_SAS_EMULATION), nullptr);
    EXPECT_EQ(ngs::firmware_default_voice_preset(BussType::BUSS_MASTER), nullptr);
    EXPECT_EQ(ngs::firmware_default_voice_preset(BussType::BUSS_REVERB), nullptr);
}

TEST(NgsFirmwarePresets, ModulesWithoutParametersHaveNoBlock) {
    EXPECT_EQ(ngs::firmware_default_module_preset(0x5CE0), nullptr); // input mixer
    EXPECT_EQ(ngs::firmware_default_module_preset(0x5CED), nullptr); // output
    EXPECT_EQ(ngs::firmware_default_module_preset(0x1234), nullptr);
    EXPECT_EQ(ngs::firmware_module_presets(0x1234), nullptr); // not a registered module
}

TEST(NgsFirmwarePresets, RecoveredValues) {
    SceNgsEnvelopeParams env{};
    const auto *e = ngs::firmware_default_module_preset(0x5CE3);
    std::memcpy(&env, e->data, e->size);
    EXPECT_EQ(env.uNumPoints, 1u); // "Basic Envelope": one point at full amplitude
    EXPECT_EQ(env.envelopePoints[0].fAmplitude, 1.0f);

    SceNgsPlayerParams player{};
    const auto *p = ngs::firmware_default_module_preset(0x5CE6);
    std::memcpy(&player, p->data, p->size);
    EXPECT_EQ(player.playback_frequency, -1.0f); // "None initialized state.": the game must set these
    EXPECT_EQ(player.playback_scalar, -1.0f);
    EXPECT_EQ(player.channels, -1);
    EXPECT_EQ(player.buffer_params[0].next_buffer_index, -1);
}

} // namespace
