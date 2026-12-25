// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>

namespace gxm {

// How much memory a render target needs. A game takes a block of exactly this size, and the console gives no block of a size that is
// not whole pages: an answer made up here stops the game. Found from 4044 sizes measured on the console (lab program twin27), all right.
// samples: 0 one, 1 two, 2 four. The sides, scenes and samples have been checked by the caller.
constexpr uint32_t render_target_memory(const uint32_t width, const uint32_t height, const uint32_t scenes, const uint32_t samples) {
    // the screen is cut into blocks of 16 x 16 tiles, a tile has 32 x 32 pixels; more samples are more blocks
    const auto blocks = [](const uint32_t pixels) { return (pixels + 511) / 512; };
    const auto whole = [](const uint32_t pixels) { return (pixels + 31) / 32 % 16 == 0; };
    const uint32_t across = blocks(width) << (samples == 2 ? 1 : 0);
    const uint32_t down = blocks(height) << (samples != 0 ? 1 : 0);
    const uint32_t count = across * down;
    const uint32_t side = std::bit_ceil(std::max(across, down));

    const uint32_t left_over[] = { whole(width) && whole(height) ? 6u : 0u, 2, 2, 4 };
    constexpr int32_t rounding[] = { 0, 0, -1, 0, 0, 2, 2, 2, 2 };
    const uint32_t of_a_scene = 3 + 6 * count + left_over[count % 4];
    const uint32_t of_all = side == 1 ? 10 : 10 + 2 * side * side;
    return (of_all + of_a_scene * scenes + rounding[scenes]) * 4096;
}

} // namespace gxm
