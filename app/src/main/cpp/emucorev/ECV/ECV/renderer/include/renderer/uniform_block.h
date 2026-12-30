// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <cstdint>

namespace renderer {

// The length the parser gives to a buffer whose length the program does not tell (SCE_GXM_MAX_UB_IN_FLOAT_UNIT)
constexpr uint32_t guessed_uniform_words = 2048;

// How many bytes of a uniform buffer go with a draw. `region_end`: the end of the GPU mapped memory it lies in, 0: not known.
// A program may declare far more than the game allocates (Ukiyo no Roushi: 128 KiB for the vertices of any of its characters), so
// a long one ends with its memory. A guessed length ends where the next buffer of the draw begins, too.
template <typename Buffers>
uint32_t uniform_block_bytes(const uint32_t words, const uint32_t address, const uint64_t region_end, const Buffers &buffers) {
    uint64_t bytes = uint64_t{ words } * 4;
    if (words >= guessed_uniform_words && region_end > address)
        bytes = std::min(bytes, region_end - address);
    if (words == guessed_uniform_words) {
        for (const auto &other : buffers) {
            if (other.address() > address)
                bytes = std::min<uint64_t>(bytes, other.address() - address);
        }
    }
    return static_cast<uint32_t>(std::min<uint64_t>(bytes, UINT32_MAX));
}

} // namespace renderer
