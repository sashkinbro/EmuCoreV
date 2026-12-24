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

#pragma once

// The constants of a draw.
//
// The Vita reads the guest's uniform buffers once per draw: the secondary program loads them into registers, and every vertex and pixel finds
// them there. A translated program that reads them through a device address reads them from memory for every vertex and every pixel, and no
// driver can do better: it does not know that the memory stays the same. What lies in a uniform block it does put into registers.
//
// So the renderer copies what a program reads at fixed places of its uniform buffers into the block it gives the program with every draw.
// draw_constants() says which bytes and where they go. It looks at the guest's program only, so the translator and the renderer agree without
// telling each other. make_draw_constants() then replaces the reads in the translated module. Reads at computed places (bone matrices)
// stay reads of memory.

#include <gxm/types.h>

#include <array>
#include <cstdint>
#include <vector>

namespace shader {

// Upper bound of DrawConstants::size
constexpr uint32_t MAX_DRAW_CONSTANTS = 2048;

struct DrawConstants {
    struct Part {
        uint32_t from = 0; // first byte in the uniform buffer, a multiple of 16
        uint32_t size = 0; // bytes, a multiple of 4; 0: nothing of this buffer is copied
        uint32_t offset = 0; // of `from` in the constants, a multiple of 16
    };
    std::array<Part, SCE_GXM_REAL_MAX_UNIFORM_BUFFER> parts; // by the renderer's buffer index (0: the default buffer)
    uint32_t size = 0; // of all parts, a multiple of 16
    // bit k: the program reads nothing of buffer k besides its part
    uint32_t whole = 0;
    // bit k: buffer k is read at computed places
    uint32_t computed = 0;
    // the program writes to guest memory (nothing is laid out then)
    bool stores = false;
};

DrawConstants draw_constants(const SceGxmProgram &program);

struct DrawConstantsBlock {
    uint32_t binding = 0; // of the render info block in descriptor set 0
    uint32_t addresses_offset = 0; // of its member buffer_addresses
    uint32_t constants_offset = 0; // of its member constants (vec4[])
};

// The program works out by itself which buffer it reads
constexpr uint32_t COMPUTED_BUFFER = 1u << 31;

// Reads the constants from the block instead of memory. still_read (optional): bit k: buffer k is read from memory, COMPUTED_BUFFER. false: the module is not one of the translator's; it is unchanged.
bool make_draw_constants(std::vector<uint32_t> &words, const DrawConstants &constants, const DrawConstantsBlock &block, uint32_t *still_read = nullptr);

} // namespace shader
