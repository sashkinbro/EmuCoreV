// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

#include "emucorev/paf/wave_preset.h"
#include "emucorev/paf/wave_simulation.h"
#include "emucorev/paf/wave_tiles.h"

#include <cmath>

#include <bit>
#include <cstdint>
#include <cstdio>

namespace {

std::uint32_t bits_of(float v) noexcept {
    return std::bit_cast<std::uint32_t>(v);
}

bool check_bits(const char* name, float actual, std::uint32_t expected) {
    const std::uint32_t got = bits_of(actual);
    if (got != expected) {
        std::fprintf(stderr, "FAIL %s: got 0x%08x expected 0x%08x\n", name, got, expected);
        return false;
    }
    return true;
}

} // namespace

int main() {
    using namespace emucorev::paf;

    const auto presets = wave_theme_presets();
    if (presets.size() != 32) {
        std::fprintf(stderr, "FAIL count=%zu expected 32\n", presets.size());
        return 1;
    }

    const auto& def = default_wave_theme_preset();
    if (def.name != "effects_default_0512_01") {
        std::fprintf(stderr, "FAIL default name\n");
        return 1;
    }

    bool ok = true;
    const auto& sky_ref = effects_default_0512_01_sky_preset();
    ok &= (&def.sky == &sky_ref);
    ok &= check_bits("sky.theta", sky_ref.theta_phi[0], 0x401c2e8c);
    ok &= check_bits("sky.zenith.z", sky_ref.zenith_color[2], 0x3eedb6a2);
    ok &= check_bits("sim.gravity", def.sim.gravity, 0x411b5f16);
    ok &= check_bits("sim.logA", def.sim.logA, 0xc1a00000);
    ok &= check_bits("sim.wind_dir", def.sim.wind_dir, 0xc0490fd8);
    ok &= check_bits("sim.time_step", def.sim.time_step, 0x3b700ef1);
    ok &= check_bits("fog0.d_offset", def.fog0.d_offset, 0x401a5a36);
    ok &= check_bits("fog1.d_offset", def.fog1.d_offset, 0x405a9bd0);

    const auto& master = wave_master_preset();
    ok &= check_bits("master.curve", master.uv_rotate_distort_curve, 0x428b4925);
    ok &= check_bits("master.chase", master.uv_rotate_distort_control_chase, 0x3dcccccd);
    ok &= check_bits("master.ctrl", master.uv_rotate_distort_control, 0x3f800000);

    const auto* ruby = find_wave_theme_preset("effects_0406_ruby");
    ok &= (ruby != nullptr);
    if (ruby != nullptr) {
        ok &= check_bits("ruby.mat.color[0]", ruby->material.color[0], 0x3f400000);
        ok &= check_bits("ruby.mat.specular_power", ruby->material.specular_power, 0x42898000);
    }

    const auto& fallback = wave_theme_preset_or_default("nonexistent_theme");
    ok &= (fallback.name == "effects_default_0512_01");

    // The page background list has every theme once.
    for (const auto& preset : presets) {
        const int tile = find_wave_tile(preset.name);
        int seen = 0;
        for (const auto& t : kWaveTiles) seen += t.effect == preset.name;
        if (tile < 0 || seen != 1) {
            std::fprintf(stderr, "FAIL tile of %.*s (%d)\n", int(preset.name.size()), preset.name.data(), seen);
            ok = false;
        }
    }
    ok &= find_wave_tile("nonexistent_theme") == -1;

    // A change of theme starts and ends in the exact presets and keeps the rotation a unit quaternion.
    if (ruby != nullptr) {
        const auto start = blend_wave_themes(def, *ruby, 0.0f), end = blend_wave_themes(def, *ruby, 1.0f);
        const auto mid = blend_wave_themes(def, *ruby, 0.5f);
        const auto close = [](float a, float b) { return std::abs(a - b) < 1e-4f * (1.0f + std::abs(b)); };
        ok &= mid.name == ruby->name && close(start.sky.zenith_color[2], def.sky.zenith_color[2])
            && close(end.camera.camera_chase, ruby->camera.camera_chase) && close(end.material.color[0], ruby->material.color[0])
            && close(mid.fog0.color[1], (def.fog0.color[1] + ruby->fog0.color[1]) * 0.5f);
        float length = 0.0f;
        for (const float q : mid.wave.rotation) length += q * q;
        ok &= close(length, 1.0f);
        if (!ok) std::fprintf(stderr, "FAIL theme change\n");
    }
    // Heights (binary16): 1, -2, 2^-24, 0 against 3, 2, 0, 0.5.
    const std::array<std::uint16_t, 4> low{0x3c00, 0xc000, 0x0001, 0x0000}, high{0x4200, 0x4000, 0x0000, 0x3800};
    std::array<std::uint16_t, 4> out{};
    wave_blend_heights(low, high, 0.0f, out);
    ok &= out == low;
    wave_blend_heights(low, high, 1.0f, out);
    ok &= out == high;
    wave_blend_heights(low, high, 0.5f, out);
    ok &= out[0] == 0x4000 && out[1] == 0x0000 && out[3] == 0x3400;
    if (!ok) std::fprintf(stderr, "FAIL (see above)\n");

    if (!ok) {
        return 1;
    }
    std::printf("PASS wave_preset_test (%zu themes)\n", presets.size());
    return 0;
}
