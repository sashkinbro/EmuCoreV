// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace emucorev::paf {

// A tile of the page background list: a flat colour under the wave mask (applauncher texture e3d268a9) in a second one.
// Order and colours are those of a real Vita (all 32 tiles measured, error under 2/255; the first one from waveparam.bin).
struct WaveTile { std::string_view effect; std::uint32_t top = 0, wave = 0; };

inline constexpr std::array<WaveTile, 32> kWaveTiles{{
    {"effects_original_01", 0xf7b042, 0xdb1700},
    {"effects_default_0512_01", 0x030dda, 0x3bc2fa},
    {"iboot", 0xd5def5, 0xdfe3fa},
    {"effects_0406_ruby", 0xfd4441, 0xfacb69},
    {"effects_0407_purple_01", 0xcd0f21, 0xf2123c},
    {"effects_0408_01_orange", 0x07729d, 0x00c7d5},
    {"effects_0411_purple_02", 0x370017, 0x9d0441},
    {"effects_0415_A5", 0x3458f4, 0xdbe7f7},
    {"effects_0518_gray_FLAT", 0x01365d, 0x084273},
    {"effects_0518_ruby", 0xfe2998, 0xfdd0e7},
    {"effects_A1", 0xf1cc00, 0xf7fa2e},
    {"effects_black", 0x000000, 0x000000},
    {"effects_blue_FLAT", 0x3112a2, 0x8174d9},
    {"effects_blueTB_0513_01", 0x051556, 0x0c1bf6},
    {"effects_bluewhite_05", 0xffe857, 0xff3838},
    {"effects_casis", 0xed796d, 0xffb4ab},
    {"effects_green_0512_01", 0x0dccb4, 0xbaece9},
    {"effects_koiao_0512_01", 0x00afe2, 0x00d3df},
    {"effects_maintosh", 0x180033, 0x7e09c8},
    {"effects_marrygold", 0xbfabac, 0xf5d3d5},
    {"effects_peach_0512_001", 0x564846, 0x796165},
    {"effects_purple_01", 0xab09cf, 0xf226d4},
    {"effects_purplered", 0xe30d67, 0xfa64bd},
    {"effects_redTB_0513_01", 0xc390db, 0xe8b0ed},
    {"effects_limegreen_0513_02", 0x299c00, 0xb4f41a},
    {"effects_turquoise_0513_01", 0x00b0d6, 0x25dde7},
    {"effects_yellow_0512_01", 0xe7e7e7, 0xd3d3d3},
    {"effects_0518_dalia", 0x86b3ed, 0xcbe8ff},
    {"effects_color_vari_2g_01", 0xafb91a, 0xfffff4},
    {"effects_color_vari_2g_02", 0x576a4e, 0xdcdcd0},
    {"effects_color_vari_2g_03", 0x6e9ea2, 0xcbe9ff},
    {"effects_color_vari_2g_04", 0x60687b, 0xe0e9e4},
}};

[[nodiscard]] constexpr int find_wave_tile(std::string_view effect) noexcept {
    for (std::size_t i = 0; i < kWaveTiles.size(); ++i)
        if (kWaveTiles[i].effect == effect) return static_cast<int>(i);
    return -1;
}

} // namespace emucorev::paf
